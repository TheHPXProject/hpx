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

Use this skill whenever changes to HPX's CMake configuration, core modules,
configured `.in` headers, `cmake/standard_headers.inc`, release version, or
external dependencies require updating the Bazel build.

## Architecture Overview

- `MODULE.bazel`: Bazel >= 9 Bzlmod dependencies (`asio`, `stdexec`, `boost.*`,
  `rules_cc`, `platforms`, `bazel_skylib`) and the hermetic `hwloc` module
  extension (`bazel/third_party/hwloc.bzl`). Also the single source of truth for
  Bazel's `HPX_VERSION_{MAJOR,MINOR,SUBMINOR}` via `module_version()`.
- `BUILD.bazel`: Core targets (`//:hpx_core_headers`, `//:hpx_core`,
  `//:hpx_core_module`), full distributed targets (`//:hpx_full_headers`,
  `//:hpx_full`, `//:hpx_init`, `//:hpx_full_module`), and flags
  (`//:std_module`, `//:hwloc`, `//:with_distributed_runtime`).
- `bazel/codegen.bzl`: Pure-Starlark rules (`hpx_generated_files`,
  `hpx_full_generated_files`) expanding HPX's existing `.in` templates via
  `ctx.actions.expand_template` and writing per-module `config/defines.hpp`
  files via `ctx.actions.write`. Mirrors CMake's `configure_file(... @ONLY)`
  steps.
- `bazel/core_modules.bzl`, `bazel/full_modules.bzl`,
  `bazel/standard_headers.bzl`, & `bazel/default_defines.bzl`: Declarative
  metadata generated from `CMakeLists.txt`, `libs/{core,full}/*/CMakeLists.txt`,
  and `cmake/standard_headers.inc` by `tools/sync_bazel.py`.

## What Does NOT Need Manual Edits

- Adding, removing, or renaming `.cpp` sources in `libs/core/<mod>/src/`
  (unless gated on an optional SDK/compression library).
- Adding, removing, or renaming headers in `libs/core/<mod>/include/` (detail
  headers are automatically skipped; `hpx/<mod>/macros.hpp` is auto-detected).
- Editing `.in` templates without adding new `@VAR@` placeholders.

## Step-by-Step Update Procedures

### 1. Sync CMake Module & Standard-Header Metadata

Whenever a `libs/core/*/CMakeLists.txt` changes (`ADD_TO_GLOBAL_HEADER`,
`EXCLUDE_FROM_GLOBAL_HEADER`, `MACRO_HEADERS`, `GLOBAL_HEADER_GEN`,
`GLOBAL_HEADER_MODULE_GEN`, new/removed core modules) or
`cmake/standard_headers.inc` changes:

```bash
python3 tools/sync_bazel.py
```

Verify no drift remains:

```bash
python3 tools/sync_bazel.py --check
```

If a new optional-SDK module was added under `libs/core/` (e.g. a new GPU or
parcelport backend), add its directory name to `OPTIONAL_SDK_MODULES` in
`tools/sync_bazel.py` before running the sync.

### 2. Update Default Defines or Excluded Sources (`tools/sync_bazel.py` & `BUILD.bazel`)

- **New CMake BOOL option / `HPX_HAVE_*` macro**: Add it to
  `_TRACKED_ROOT_CORE_OPTIONS` or `_TRACKED_ROOT_DISTRIBUTED_OPTIONS` (or
  `_STATIC_CORE_DEFINES`) in `tools/sync_bazel.py` and re-run
  `python3 tools/sync_bazel.py`.
- **New optional `.cpp` source** (e.g. requiring zlib/bzip2/optional SDK): Add
  its path to `exclude` in `_CORE_SRCS` or `_FULL_SRCS` in `BUILD.bazel`.

### 3. Update Configured Header Templates (`bazel/codegen.bzl`)

Only needed when HPX adds a new `.in` template, adds a new `@VAR@` placeholder
to an existing `.in` template, or changes release date/tag:

- Add any new `.in` file as an `attr.label(allow_single_file = True)` on
  `hpx_generated_files` and expand it with `_expand(...)`.
- Add any new `@VAR@` key to the corresponding `substitutions` dict.
- For release bumps, update `version` in `MODULE.bazel` (automatically picked
  up via `module_version()`) and `_VERSION_DATE` / `_VERSION_TAG` in
  `bazel/codegen.bzl`.

### 4. Update External Dependencies (`MODULE.bazel` & `BUILD.bazel`)

- Prefer Bazel Central Registry (BCR) modules (`bazel_dep(...)` in
  `MODULE.bazel`, add target to `_BOOST_DEPS` or `deps` in `BUILD.bazel`).
- For non-BCR dependencies (like `hwloc`), add or update a repository rule /
  module extension under `bazel/third_party/`.

## Verification

Always run all applicable checks after updating Bazel files:

1. **Metadata sync check**:

   ```bash
   python3 tools/sync_bazel.py --check
   ```

1. **Header builds & runtime tests**:

   ```bash
   bazel test --test_output=errors \
       //tests/bazel:header_local_runtime_test \
       //tests/bazel:header_full_runtime_test
   ```

1. **C++20 module (`HPX.Core` & `HPX.Full`) builds & tests (Clang 22+)**:

   ```bash
   CC=clang bazel test --config=cxx_modules --test_output=errors \
       //tests/bazel:module_local_runtime_test \
       //tests/bazel:module_full_runtime_test
   ```

1. **C++23 `import std;` mode (when testing with a `std` module target)**:

   ```bash
   CC=clang bazel test --config=cxx_modules --config=cxx23 \
       --@hpx//:std_module=<std_module_target> \
       //tests/bazel:module_local_runtime_test \
       //tests/bazel:module_full_runtime_test
   ```

## Conventions

- Every new file must include the BSL-1.0 SPDX license header required by
  `REUSE.toml`.
- Keep `//:hpx_core_module` tagged `manual` so plain `bazel build //...` works
  without `--experimental_cpp_modules`.
- Do not reference external/downstream repositories in comments or code.
