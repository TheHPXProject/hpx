# Copyright (c) 2026 The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

"""Template expansion for HPX config headers, umbrella headers, and HPX.Core.

Corresponds to CMake's `configure_file(... @ONLY)` configuration steps in
`cmake/HPX_AddModule.cmake`, `cmake/HPX_CollectStdHeaders.cmake`,
`libs/CMakeLists.txt`, and `CMakeLists.txt`.

In normal development this file only needs to be touched when adding or
modifying configured headers (`.in` templates or `@VAR@` placeholders) or
updating release date/tag metadata. Adding regular `.cpp`/`.hpp` files is
picked up automatically via `glob`, `cmake/standard_headers.inc` is read
directly via `@hpx_std_headers`, and CMake module/define metadata in
`bazel/{core_modules,full_modules,default_defines}.bzl` can be synced with
`python3 tools/sync_bazel.py`.
"""

load(
    "//bazel:core_modules.bzl",
    "ADD_TO_GLOBAL_HEADER",
    "EXCLUDE_FROM_GLOBAL_HEADER",
    "EXTRA_MACRO_HEADERS",
    "NO_CONFIG_HEADER",
    "NO_CXX_MODULE",
    "NO_GLOBAL_HEADER",
)
load(
    "//bazel:full_modules.bzl",
    "FULL_ADD_TO_GLOBAL_HEADER",
    "FULL_EXCLUDE_FROM_GLOBAL_HEADER",
    "FULL_EXTRA_MACRO_HEADERS",
    "FULL_NO_CONFIG_HEADER",
    "FULL_NO_CXX_MODULE",
    "FULL_NO_GLOBAL_HEADER",
)
load("//bazel:default_defines.bzl", "MODULE_DEFAULT_DEFINES")
load("@hpx_std_headers//:defs.bzl", "STANDARD_HEADERS")

_COPYRIGHT_YEAR = "2026"
_VERSION_DATE = "20261031"
_VERSION_TAG = "-trunk"

def _parse_version(version):
    parts = version.split("-", 1)[0].split(".")
    if len(parts) < 3:
        fail("Expected HPX module version of the form MAJOR.MINOR.PATCH, got: " + version)
    return parts[0], parts[1], parts[2]

_EMPTY_DEFINES_HEADER = """\
//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once
"""

def _render_module_defines_header(defines):
    if not defines:
        return _EMPTY_DEFINES_HEADER
    lines = [_EMPTY_DEFINES_HEADER.rstrip(), ""]
    for d in defines:
        if "=" in d:
            k, v = d.split("=", 1)
            lines.append("#if !defined({k})\n#define {k} {v}\n#endif".format(k = k, v = v))
        else:
            lines.append("#if !defined({d})\n#define {d}\n#endif".format(d = d))
    return "\n".join(lines) + "\n"

def _is_detail_header(rel_path):
    return "/detail/" in rel_path or rel_path.startswith("detail/")

def _is_excluded(rel_path, patterns):
    for pat in patterns:
        if pat.endswith("/"):
            if rel_path.startswith(pat):
                return True
        elif rel_path == pat:
            return True
    return False

def _group_module_headers(hdr_files, lib_prefix = "libs/core/"):
    """Group header Files into {module_name: sorted list of include-relative paths}."""
    by_mod = {}
    inc_marker = "/include/"
    for f in hdr_files:
        p = f.short_path
        if not (p.endswith(".hpp") or p.endswith(".h")):
            continue
        idx = p.find(lib_prefix)
        if idx < 0:
            continue
        rest = p[idx + len(lib_prefix):]
        inc_idx = rest.find(inc_marker)
        if inc_idx < 0:
            continue
        mod = rest[:inc_idx]
        rel = rest[inc_idx + len(inc_marker):]
        by_mod.setdefault(mod, []).append(rel)
    return {m: sorted(paths) for m, paths in by_mod.items()}

def _expand(ctx, template, out_rel, substitutions):
    out = ctx.actions.declare_file(ctx.attr.out_dir + "/" + out_rel)
    ctx.actions.expand_template(
        template = template,
        output = out,
        substitutions = substitutions,
    )
    return out

def _hpx_generated_files_impl(ctx):
    out_dir = ctx.attr.out_dir
    modules = ctx.attr.modules
    header_outs = []

    # 1. hpx/config/defines.hpp & hpx/config/config_strings.hpp
    defines_list = list(ctx.attr.defines)
    if ctx.attr.with_cxx_modules and "HPX_HAVE_CXX_MODULES" not in defines_list:
        defines_list.append("HPX_HAVE_CXX_MODULES")

    datapar = ctx.attr.datapar_backend
    if datapar == "std_experimental_simd":
        for d in [
            "HPX_HAVE_DATAPAR",
            "HPX_HAVE_DATAPAR_EXPERIMENTAL_SIMD",
            "HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD",
            "HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD",
        ]:
            if d not in defines_list:
                defines_list.append(d)
    elif datapar == "emulate":
        for d in [
            "HPX_HAVE_DATAPAR",
            "HPX_HAVE_DATAPAR_EXPERIMENTAL_SIMD",
            "HPX_HAVE_DATAPAR_EMULATION",
            "HPX_HAVE_DATAPAR_DEFAULT_EMULATION",
        ]:
            if d not in defines_list:
                defines_list.append(d)

    define_lines = []
    config_strings_lines = []
    for d in defines_list:
        if "=" in d:
            k, v = d.split("=", 1)
            define_lines.append("#if !defined({k})\n#define {k} {v}\n#endif".format(k = k, v = v))
            esc_v = v.replace("\\", "\\\\").replace('"', '\\"')
            config_strings_lines.append('    "{k}={v}",'.format(k = k, v = esc_v))
        else:
            define_lines.append("#if !defined({d})\n#define {d}\n#endif".format(d = d))
            config_strings_lines.append('    "{d}",'.format(d = d))

    # Detect std::execution policy support from <version> so libstdc++/MSVC
    # get both C++17 and C++20 policies while libc++ (which omits them unless
    # experimental library support is enabled) continues to compile cleanly.
    define_lines.append("""\
#include <version>
#if defined(__cpp_lib_execution)
#if __cpp_lib_execution >= 201603L && !defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
#define HPX_HAVE_CXX17_STD_EXECUTION_POLICES
#endif
#if __cpp_lib_execution >= 201902L && !defined(HPX_HAVE_CXX20_STD_EXECUTION_POLICES)
#define HPX_HAVE_CXX20_STD_EXECUTION_POLICES
#endif
#endif""")

    if datapar == "auto":
        # Match CMake's default: enable STD_EXPERIMENTAL_SIMD on libstdc++
        # whenever <experimental/simd> is available (excluding RISC-V, where
        # libstdc++ native packs have only 1 lane, and Clang + libstdc++ 12 +
        # AVX-512, where where() assigns the wrong lanes). Other standard
        # libraries (such as libc++, whose <experimental/simd> lacks operations
        # HPX needs) fall back to NONE.
        define_lines.append("""\
#if defined(__has_include) && defined(_GLIBCXX_RELEASE) && !defined(__riscv) && \\
    !(defined(__clang__) && defined(__AVX512F__) && _GLIBCXX_RELEASE == 12)
#if __has_include(<experimental/simd>) && !defined(HPX_HAVE_DATAPAR)
#define HPX_HAVE_DATAPAR
#define HPX_HAVE_DATAPAR_EXPERIMENTAL_SIMD
#define HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD
#define HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD
#endif
#endif""")

    header_outs.append(_expand(
        ctx,
        ctx.file.config_defines_tpl,
        "hpx/config/defines.hpp",
        {
            "@HPX_DEFINES_PREFIX@": "",
            "@hpx_config_defines@": "\n".join(define_lines) + "\n",
        },
    ))

    header_outs.append(_expand(
        ctx,
        ctx.file.config_strings_tpl,
        "hpx/config/config_strings.hpp",
        {
            "@HPX_COPYRIGHT_YEAR@": _COPYRIGHT_YEAR,
            "@hpx_config_information@": "\n" + "\n".join(config_strings_lines) + "\n",
        },
    ))

    # 2. hpx/config/version.hpp
    version_major, version_minor, version_subminor = _parse_version(ctx.attr.version)
    header_outs.append(_expand(
        ctx,
        ctx.file.config_version_tpl,
        "hpx/config/version.hpp",
        {
            "@HPX_VERSION_MAJOR@": version_major,
            "@HPX_VERSION_MINOR@": version_minor,
            "@HPX_VERSION_SUBMINOR@": version_subminor,
            "@HPX_VERSION_DATE@": _VERSION_DATE,
            "@HPX_VERSION_TAG@": _VERSION_TAG,
        },
    ))

    # 3. hpx/config/cache_line_size.hpp
    header_outs.append(_expand(
        ctx,
        ctx.file.cache_line_size_tpl,
        "hpx/config/cache_line_size.hpp",
        {
            "@HPX_INTERNAL_CACHE_LINE_SIZE_DETECT@": "64",
            "@HPX_INTERNAL_DESTRUCTIVE_INTERFERENCE_SIZE@": "0",
        },
    ))

    # 4. hpx/config/modules_enabled.hpp
    all_enabled_modules = sorted(list(modules) + list(ctx.attr.extra_enabled_modules))
    enabled_defines = "\n".join(["#define HPX_HAVE_MODULE_" + m.upper() for m in all_enabled_modules]) + "\n"
    header_outs.append(_expand(
        ctx,
        ctx.file.modules_enabled_tpl,
        "hpx/config/modules_enabled.hpp",
        {
            "@HPX_COPYRIGHT_YEAR@": _COPYRIGHT_YEAR,
            "@MODULE_ENABLED_MODULE_DEFINES@": enabled_defines,
        },
    ))

    # 5. hpx/config/std_headers.hpp & hpx/config/third_party_headers.hpp
    std_inc_lines = ["#include <version>"]
    macro_std_lines = []
    for hdr, guard, is_macro in STANDARD_HEADERS:
        if is_macro:
            macro_std_lines.append("#include <" + hdr + ">")
        if hdr == "version":
            continue
        if guard:
            std_inc_lines.append("#if {g}\n# include <{h}>\n#endif".format(g = guard, h = hdr))
        else:
            std_inc_lines.append("#include <" + hdr + ">")

    header_outs.append(_expand(
        ctx,
        ctx.file.std_headers_tpl,
        "hpx/config/std_headers.hpp",
        {
            "@HPX_COPYRIGHT_YEAR@": _COPYRIGHT_YEAR,
            "@cxx_standard_headers@": "\n".join(std_inc_lines) + "\n",
        },
    ))

    header_outs.append(_expand(
        ctx,
        ctx.file.third_party_headers_tpl,
        "hpx/config/third_party_headers.hpp",
        {
            "@cxx_macro_standard_headers@": "\n".join(macro_std_lines) + "\n",
            "@module_third_party_headers@": (
                "#if defined(__linux__)\n" +
                "#include <sys/mman.h>\n" +
                "#endif\n"
            ),
        },
    ))

    # 6. Top-level include_local headers (hpx/init.hpp, hpx/future.hpp, ...)
    inc_local_marker = "libs/core/include_local/include/"
    for tpl in ctx.files.include_local_tpls:
        p = tpl.short_path
        idx = p.find(inc_local_marker)
        rel_in = p[idx + len(inc_local_marker):] if idx >= 0 else tpl.basename
        rel_out = rel_in[:-len(".in")] if rel_in.endswith(".in") else rel_in
        header_outs.append(_expand(ctx, tpl, rel_out, {}))

    # 7. Per-module hpx/<mod>/config/defines.hpp and umbrella hpx/modules/<mod>.hpp
    hdrs_by_mod = _group_module_headers(ctx.files.module_hdrs)
    cxx_module_names = []

    for m in modules:
        # Every module gets a config/defines.hpp stub (matches HPX_AddModule.cmake).
        mod_def_out = ctx.actions.declare_file(out_dir + "/hpx/" + m + "/config/defines.hpp")
        ctx.actions.write(
            output = mod_def_out,
            content = _render_module_defines_header(MODULE_DEFAULT_DEFINES.get(m, [])),
        )
        header_outs.append(mod_def_out)

        if m in NO_GLOBAL_HEADER:
            continue

        mod_hdrs = hdrs_by_mod.get(m, [])
        mod_hdr_set = {h: True for h in mod_hdrs}
        excl_patterns = EXCLUDE_FROM_GLOBAL_HEADER.get(m, [])
        add_list = ADD_TO_GLOBAL_HEADER.get(m, [])
        no_cfg = m in NO_CONFIG_HEADER
        gen_mod = m not in NO_CXX_MODULE

        include_list = []
        seen = {}
        for h in mod_hdrs:
            if _is_detail_header(h) or _is_excluded(h, excl_patterns) or h in seen:
                continue
            seen[h] = True
            include_list.append(h)
        for h in add_list:
            if h in mod_hdr_set and not _is_excluded(h, excl_patterns) and h not in seen:
                seen[h] = True
                include_list.append(h)

        mod_headers_block = "\n".join(["#include <" + h + ">" for h in include_list])
        if not no_cfg:
            mod_headers_block = "#include <hpx/config.hpp>\n\n" + mod_headers_block

        macro_hdrs = ["hpx/" + m + "/config/defines.hpp"]
        default_macro = "hpx/" + m + "/macros.hpp"
        if default_macro in mod_hdr_set:
            macro_hdrs.append(default_macro)
        for extra in EXTRA_MACRO_HEADERS.get(m, []):
            if extra in mod_hdr_set and extra not in macro_hdrs:
                macro_hdrs.append(extra)

        if ctx.attr.with_cxx_modules and gen_mod:
            cxx_module_names.append(m)
            header_outs.append(_expand(
                ctx,
                ctx.file.global_header_modules_tpl,
                "hpx/modules/" + m + ".hpp",
                {
                    "@HPX_COPYRIGHT_YEAR@": _COPYRIGHT_YEAR,
                    "@libname@": "core",
                    "@libname_upper@": "CORE",
                    "@libname_cap@": "Core",
                    "@module_headers@": mod_headers_block,
                    "@module_config_header@": "" if no_cfg else "#include <hpx/config.hpp>",
                    "@module_macro_headers@": "\n".join(["#include <" + h + ">" for h in macro_hdrs]),
                },
            ))
        else:
            header_outs.append(_expand(
                ctx,
                ctx.file.global_header_tpl,
                "hpx/modules/" + m + ".hpp",
                {
                    "@HPX_COPYRIGHT_YEAR@": _COPYRIGHT_YEAR,
                    "@module_headers@": mod_headers_block,
                },
            ))

    # 8. hpx_core.cppm
    cxx_mod_includes = "\n".join(["#include <hpx/modules/" + m + ".hpp>" for m in sorted(cxx_module_names)]) + "\n"
    cppm_out = _expand(
        ctx,
        ctx.file.hpx_ixx_tpl,
        "hpx_core.cppm",
        {
            "@HPX_COPYRIGHT_YEAR@": _COPYRIGHT_YEAR,
            "@uppercase_lib@": "CORE",
            "@cap_libname@": "Core",
            "@cxx_module_headers@": cxx_mod_includes,
        },
    )

    return [
        DefaultInfo(files = depset(header_outs)),
        OutputGroupInfo(
            headers = depset(header_outs),
            cppm = depset([cppm_out]),
        ),
    ]

hpx_generated_files = rule(
    implementation = _hpx_generated_files_impl,
    attrs = {
        "out_dir": attr.string(mandatory = True),
        "version": attr.string(mandatory = True),
        "modules": attr.string_list(mandatory = True),
        "extra_enabled_modules": attr.string_list(default = []),
        "defines": attr.string_list(default = []),
        "datapar_backend": attr.string(default = "auto"),
        "with_cxx_modules": attr.bool(default = False),
        "module_hdrs": attr.label_list(allow_files = True, mandatory = True),
        "include_local_tpls": attr.label_list(allow_files = [".in"], default = []),
        "config_defines_tpl": attr.label(
            default = Label("//:libs/core/config/cmake/templates/config_defines.hpp.in"),
            allow_single_file = True,
        ),
        "config_strings_tpl": attr.label(
            default = Label("//:cmake/templates/config_defines_strings.hpp.in"),
            allow_single_file = True,
        ),
        "config_version_tpl": attr.label(
            default = Label("//:libs/core/config/cmake/templates/config_version.hpp.in"),
            allow_single_file = True,
        ),
        "cache_line_size_tpl": attr.label(
            default = Label("//:libs/core/config/cmake/templates/cache_line_size.hpp.in"),
            allow_single_file = True,
        ),
        "modules_enabled_tpl": attr.label(
            default = Label("//:cmake/templates/modules_enabled.hpp.in"),
            allow_single_file = True,
        ),
        "std_headers_tpl": attr.label(
            default = Label("//:cmake/templates/std_headers.hpp.in"),
            allow_single_file = True,
        ),
        "third_party_headers_tpl": attr.label(
            default = Label("//:cmake/templates/third_party_headers.hpp.in"),
            allow_single_file = True,
        ),
        "global_header_tpl": attr.label(
            default = Label("//:cmake/templates/global_module_header.hpp.in"),
            allow_single_file = True,
        ),
        "global_header_modules_tpl": attr.label(
            default = Label("//:cmake/templates/global_module_header_modules.hpp.in"),
            allow_single_file = True,
        ),
        "hpx_ixx_tpl": attr.label(
            default = Label("//:cmake/templates/hpx.ixx.in"),
            allow_single_file = True,
        ),
    },
)

def _hpx_full_generated_files_impl(ctx):
    out_dir = ctx.attr.out_dir
    modules = ctx.attr.modules
    header_outs = []

    # 1. hpx/parcelports/static_parcelports.hpp
    pp_export_decls = ""
    pp_init_defs = ""
    for pp in ctx.attr.static_parcelports:
        pp_export_decls += (
            "HPX_EXPORT hpx::plugins::parcelport_factory_base *\n" +
            "    " + pp + "_factory_init(\n" +
            "        std::vector<hpx::plugins::parcelport_factory_base *>& factories);\n"
        )
        pp_init_defs += "        " + pp + "_factory_init(factories);\n"

    header_outs.append(_expand(
        ctx,
        ctx.file.static_parcelports_tpl,
        "hpx/parcelports/static_parcelports.hpp",
        {
            "@parcelport_export_declarations@": pp_export_decls,
            "@parcelport_init_definitions@": pp_init_defs,
            "@device_conduit_export_declarations@": "",
            "@device_conduit_init_definitions@": "",
        },
    ))

    # 2. Per-module hpx/<mod>/config/defines.hpp and umbrella hpx/modules/<mod>.hpp
    hdrs_by_mod = _group_module_headers(ctx.files.module_hdrs, lib_prefix = "libs/full/")
    cxx_module_names = []

    for m in modules:
        mod_def_out = ctx.actions.declare_file(out_dir + "/hpx/" + m + "/config/defines.hpp")
        ctx.actions.write(
            output = mod_def_out,
            content = _render_module_defines_header(MODULE_DEFAULT_DEFINES.get(m, [])),
        )
        header_outs.append(mod_def_out)

        if m in FULL_NO_GLOBAL_HEADER:
            continue

        mod_hdrs = hdrs_by_mod.get(m, [])
        mod_hdr_set = {h: True for h in mod_hdrs}
        excl_patterns = FULL_EXCLUDE_FROM_GLOBAL_HEADER.get(m, [])
        add_list = FULL_ADD_TO_GLOBAL_HEADER.get(m, [])
        no_cfg = m in FULL_NO_CONFIG_HEADER
        gen_mod = m not in FULL_NO_CXX_MODULE

        include_list = []
        seen = {}
        for h in mod_hdrs:
            if _is_detail_header(h) or _is_excluded(h, excl_patterns) or h in seen:
                continue
            seen[h] = True
            include_list.append(h)
        for h in add_list:
            if h in mod_hdr_set and not _is_excluded(h, excl_patterns) and h not in seen:
                seen[h] = True
                include_list.append(h)

        mod_headers_block = "\n".join(["#include <" + h + ">" for h in include_list])
        if not no_cfg:
            mod_headers_block = "#include <hpx/config.hpp>\n\n" + mod_headers_block

        macro_hdrs = ["hpx/" + m + "/config/defines.hpp"]
        default_macro = "hpx/" + m + "/macros.hpp"
        if default_macro in mod_hdr_set:
            macro_hdrs.append(default_macro)
        for extra in FULL_EXTRA_MACRO_HEADERS.get(m, []):
            if extra in mod_hdr_set and extra not in macro_hdrs:
                macro_hdrs.append(extra)

        if ctx.attr.with_cxx_modules and gen_mod:
            cxx_module_names.append(m)
            header_outs.append(_expand(
                ctx,
                ctx.file.global_header_modules_tpl,
                "hpx/modules/" + m + ".hpp",
                {
                    "@HPX_COPYRIGHT_YEAR@": _COPYRIGHT_YEAR,
                    "@libname@": "full",
                    "@libname_upper@": "FULL",
                    "@libname_cap@": "Full",
                    "@module_headers@": mod_headers_block,
                    "@module_config_header@": "" if no_cfg else "#include <hpx/config.hpp>",
                    "@module_macro_headers@": "\n".join(["#include <" + h + ">" for h in macro_hdrs]),
                },
            ))
        else:
            header_outs.append(_expand(
                ctx,
                ctx.file.global_header_tpl,
                "hpx/modules/" + m + ".hpp",
                {
                    "@HPX_COPYRIGHT_YEAR@": _COPYRIGHT_YEAR,
                    "@module_headers@": mod_headers_block,
                },
            ))

    # 3. hpx_full.cppm
    cxx_mod_includes = "\n".join(["#include <hpx/modules/" + m + ".hpp>" for m in sorted(cxx_module_names)]) + "\n"
    cppm_out = _expand(
        ctx,
        ctx.file.hpx_ixx_tpl,
        "hpx_full.cppm",
        {
            "@HPX_COPYRIGHT_YEAR@": _COPYRIGHT_YEAR,
            "@uppercase_lib@": "FULL",
            "@cap_libname@": "Full",
            "@cxx_module_headers@": cxx_mod_includes,
        },
    )

    return [
        DefaultInfo(files = depset(header_outs)),
        OutputGroupInfo(
            headers = depset(header_outs),
            cppm = depset([cppm_out]),
        ),
    ]

hpx_full_generated_files = rule(
    implementation = _hpx_full_generated_files_impl,
    attrs = {
        "out_dir": attr.string(mandatory = True),
        "modules": attr.string_list(mandatory = True),
        "static_parcelports": attr.string_list(default = ["parcelport_tcp"]),
        "with_cxx_modules": attr.bool(default = False),
        "module_hdrs": attr.label_list(allow_files = True, mandatory = True),
        "static_parcelports_tpl": attr.label(
            default = Label("//:libs/full/parcelports/cmake/templates/static_parcelports.hpp.in"),
            allow_single_file = True,
        ),
        "global_header_tpl": attr.label(
            default = Label("//:cmake/templates/global_module_header.hpp.in"),
            allow_single_file = True,
        ),
        "global_header_modules_tpl": attr.label(
            default = Label("//:cmake/templates/global_module_header_modules.hpp.in"),
            allow_single_file = True,
        ),
        "hpx_ixx_tpl": attr.label(
            default = Label("//:cmake/templates/hpx.ixx.in"),
            allow_single_file = True,
        ),
    },
)

def _hpx_check_generated_templates_test_impl(ctx):
    files = []
    for dep in ctx.attr.deps:
        if OutputGroupInfo in dep:
            og = dep[OutputGroupInfo]
            if hasattr(og, "headers"):
                files.append(og.headers)
            if hasattr(og, "cppm"):
                files.append(og.cppm)
        else:
            files.append(dep[DefaultInfo].files)

    all_files = depset(transitive = files)
    manifest = ctx.actions.declare_file(ctx.label.name + ".files.txt")
    ctx.actions.write(
        output = manifest,
        content = "\n".join([f.short_path for f in all_files.to_list()]) + "\n",
    )

    script = ctx.actions.declare_file(ctx.label.name + ".sh")
    ctx.actions.write(
        output = script,
        is_executable = True,
        content = """\
#!/usr/bin/env sh
set -eu
manifest="{manifest}"
failed=0
while IFS= read -r f; do
    [ -n "$f" ] || continue
    if grep -nE '@[A-Za-z_][A-Za-z0-9_]*@|^[[:space:]]*#cmakedefine' "$f"; then
        echo "ERROR: Unexpanded template placeholder in $f" >&2
        failed=1
    fi
done < "$manifest"
exit "$failed"
""".format(manifest = manifest.short_path),
    )

    return [
        DefaultInfo(
            executable = script,
            runfiles = ctx.runfiles(
                files = [manifest],
                transitive_files = all_files,
            ),
        ),
    ]

hpx_check_generated_templates_test = rule(
    implementation = _hpx_check_generated_templates_test_impl,
    test = True,
    attrs = {
        "deps": attr.label_list(mandatory = True),
    },
)
