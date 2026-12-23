# Copyright (c) 2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

"""Hermetic source-built hwloc repository rule and module extension."""

_HWLOC_VERSION = "2.10"
_HWLOC_RELEASE = "2.10.0"
_HWLOC_URL = "https://download.open-mpi.org/release/hwloc/v{}/hwloc-{}.tar.gz".format(
    _HWLOC_VERSION,
    _HWLOC_RELEASE,
)
_HWLOC_SHA256 = "c7fd8a1404a9719c76aadc642864b9f77aed1dc1fc8882d6af861a9260ba240d"

_HWLOC_BUILD_CONTENT = """\
load("@rules_cc//cc:cc_import.bzl", "cc_import")
load("@rules_cc//cc:cc_library.bzl", "cc_library")

package(default_visibility = ["//visibility:public"])

cc_import(
    name = "hwloc_archive",
    hdrs = glob(["install/include/**/*.h"]),
    static_library = "install/lib/libhwloc.a",
)

cc_library(
    name = "hwloc",
    hdrs = glob(["install/include/**/*.h"]),
    includes = ["install/include"],
    linkopts = select({
        "@platforms//os:linux": ["-lm", "-ldl", "-lpthread"],
        "@platforms//os:macos": ["-framework", "CoreFoundation", "-framework", "IOKit"],
        "//conditions:default": ["-lm"],
    }),
    deps = [":hwloc_archive"],
)
"""

def _hwloc_repo_impl(repo_context):
    repo_context.download_and_extract(
        url = _HWLOC_URL,
        sha256 = _HWLOC_SHA256,
        output = "src",
        stripPrefix = "hwloc-" + _HWLOC_RELEASE,
    )

    install_dir = str(repo_context.path("install"))
    src_dir = str(repo_context.path("src"))

    # Use all available cores when building hwloc.
    nproc_result = repo_context.execute(["nproc"])
    jobs = nproc_result.stdout.strip() if nproc_result.return_code == 0 and nproc_result.stdout.strip() else "4"

    configure_cmd = [
        "sh",
        "-c",
        (
            "cd '{src}' && " +
            "./configure " +
            "--prefix='{prefix}' " +
            "--disable-shared " +
            "--enable-static " +
            "--disable-cairo " +
            "--disable-libxml2 " +
            "--disable-pci " +
            "--disable-opencl " +
            "--disable-cuda " +
            "--disable-nvml " +
            "--disable-rsmi " +
            "--disable-levelzero " +
            "--disable-libudev " +
            "--disable-plugin-dlopen " +
            "--disable-gl " +
            "CFLAGS='-O2 -fPIC' " +
            "CXXFLAGS='-O2 -fPIC' && " +
            "make -j{jobs} && " +
            "make install"
        ).format(src = src_dir, prefix = install_dir, jobs = jobs),
    ]

    result = repo_context.execute(configure_cmd)
    if result.return_code != 0:
        fail("Failed to build hwloc (exit {}):\nstdout:\n{}\nstderr:\n{}".format(
            result.return_code,
            result.stdout,
            result.stderr,
        ))

    repo_context.file("BUILD.bazel", content = _HWLOC_BUILD_CONTENT, executable = False)

hwloc_repo = repository_rule(
    implementation = _hwloc_repo_impl,
)

def _hwloc_ext_impl(_module_ctx):
    hwloc_repo(name = "hwloc")

hwloc = module_extension(
    implementation = _hwloc_ext_impl,
)
