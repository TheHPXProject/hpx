---
name: update-bazel-build
description: >-
  Update and verify HPX's Bazel 9+ build files (`BUILD.bazel`, `MODULE.bazel`,
  `bazel/*.bzl`, `tests/bazel/`) after CMake, module, header, template, or
  dependency changes.
---

<!-- Copyright (c) 2026 The STE||AR Group                                       -->
<!--                                                                              -->
<!-- SPDX-License-Identifier: BSL-1.0                                             -->
<!-- Distributed under the Boost Software License, Version 1.0. (See accompanying -->
<!-- file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)        -->

# Updating HPX's Bazel Build

Use this skill whenever changes to HPX's CMake configuration, core or full
modules, configured `.in` headers, `cmake/standard_headers.inc`, release
version, or external dependencies require updating the Bazel build.

Read and follow the **Maintaining the Bazel build files** section of
`docs/sphinx/manual/building_with_bazel.rst` for the architecture overview,
step-by-step update procedures, verification commands, and conventions.
