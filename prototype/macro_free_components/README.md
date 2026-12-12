<!-- Copyright (c) 2026 Adhithya Ragavan                                         -->
<!--                                                                              -->
<!-- SPDX-License-Identifier: BSL-1.0                                             -->
<!-- Distributed under the Boost Software License, Version 1.0. (See accompanying -->
<!-- file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)        -->

# Prototype: components without `HPX_REGISTER_COMPONENT`

A component that needs no registration macro and no action macros:

```cpp
struct counter : macro_free::component_base<counter>
{
    std::int64_t add(std::int64_t n) { return value += n; }
    std::int64_t value = 0;
};

hpx::id_type c = hpx::new_<counter>(locality).get();
hpx::async<&counter::add>(c, 22).get();
```

`macro_free_component.hpp` lives outside of HPX and changes nothing in it. It
uses customization points that HPX already has, and the same runtime
registration calls the macro ends up making. The header explains how each
part of `HPX_REGISTER_COMPONENT` is replaced.

## Baseline: plain HPX without the macro

`baseline.cpp` checks what HPX master does with a component that isn't
registered. Actions need no macro anymore (`hpx::async<&T::f>` with
`HPX_WITH_AUTOMATIC_SERIALIZATION_REGISTRATION=ON`), but components do:

- With no macro at all it doesn't link: `component_heap_helper` and
  `component_type_database::get` have no definitions.
- With only `HPX_REGISTER_COMPONENT_HEAP` and `HPX_DEFINE_GET_COMPONENT_TYPE`
  it links, but `hpx::new_` throws "the component is disabled for this
  locality (component_invalid[-1])" on 1 and 2 localities. Nothing registers
  the component factory and registry with the runtime.

The second part is what `macro_free::component_base` adds.

## Results

All runs use 2 localities over TCP (`hpxrun.py -l 2 -t 2`), against HPX
master as of 2026-12-11 (aaed77d609).

| Test | macOS, Apple Clang | Linux, GCC 13, hidden visibility |
|------|--------------------|----------------------------------|
| Two components in the executable | pass | pass |
| Component in a shared library, used from library and executable, default visibility | pass | pass |
| Same, built with `-fvisibility=hidden` | not a supported setup (1) | pass (2) |
| Control: `HPX_REGISTER_COMPONENT`, default visibility | pass | pass |
| Control: `HPX_REGISTER_COMPONENT`, hidden visibility | not a supported setup (1) | pass |

Negative control: without the registrar, `hpx::new_` throws "the component is
disabled for this locality (component_invalid[-1])".

(1) HPX defaults to `HPX_WITH_HIDDEN_VISIBILITY=OFF` on macOS. Building a
hidden library against such an HPX breaks the macro version too: it doesn't
link, because `HPX_ALWAYS_EXPORT` expands to nothing.

(2) Needs two things, and each alone fails (checked by removing one at a
time):

- the shared state (type id, heap, registrar) lives in static data members of
  class templates marked `HPX_ALWAYS_EXPORT`, not in static locals of inline
  functions, which `-fvisibility-inlines-hidden` still duplicates, and
- the component class is exported, as HPX's own components already are
  (`HPX_COMPONENT_EXPORT`). GCC gives a template instantiation for a hidden
  type hidden visibility, whatever the template says.

Without them, the library and the executable each get their own type id: the
executable sees -1 and fails.

## Known limitations

- Component names come from the mangled type name, so every locality has to
  run the same executable (the same assumption as `hpx::async<&f>`).
- Windows is untested. `dllexport` doesn't merge template instantiations
  across DLLs, so a component used from more than one DLL probably needs a
  declaration in one of them. This is the main open design question.
- Only `component_base`. Managed, fixed and derived components are not
  covered yet.
- `get_component_name<T>()` has no definition for these components, so
  `binpacking_distribution_policy` can't be used with them. Upstream, the name
  functions would need default definitions, as reflection builds already
  have.
- The heap is not reinitialized when the runtime restarts (the macro uses
  `reinitializable_static`).
- Clients are still written by hand.

## Building

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DHPX_DIR=<hpx-build>/lib/cmake/HPX
cmake --build build
<hpx-build>/bin/hpxrun.py -l 2 -t 2 build/macro_free_component_test
```
