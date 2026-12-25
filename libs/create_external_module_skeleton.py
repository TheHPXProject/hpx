#!/usr/bin/env python3
'''
Copyright (c) 2026 TheHPXProject

SPDX-License-Identifier: BSL-1.0
Distributed under the Boost Software License, Version 1.0. (See accompanying
file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

create_external_module_skeleton.py - A tool to generate the skeleton of a module
in a repository outside of HPX (see the CMake option HPX_WITH_EXTERNAL_MODULES).
It creates the repository's hpx_external_modules.cmake, or adds the module to it.
For a new repository, it also creates a CMakeLists.txt that fetches HPX and builds
it with the modules, and a GitHub workflow that runs their tests.
'''

import argparse
import datetime
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import textwrap

hpx_libs = pathlib.Path(__file__).resolve().parent
keywords = ['MINIMUM_HPX_VERSION', 'CORE', 'FULL', 'PACKAGE_INCLUDES']


def parse_arguments():
    parser = argparse.ArgumentParser(
        description='Generates the skeleton of a module in a repository '
        'outside of HPX')
    parser.add_argument('repository', type=pathlib.Path,
                        help='directory of the repository, created if needed')
    parser.add_argument('lib_name', choices=['core', 'full'],
                        help='the HPX library that the module belongs to')
    parser.add_argument('module_name')
    parser.add_argument('--copyright', default='TheHPXProject',
                        help='copyright holder (default: %(default)s)')
    return parser.parse_args()


def get_hpx_version():
    text = (hpx_libs.parent / 'CMakeLists.txt').read_text(
        encoding='utf-8')
    return '.'.join(
        re.search(rf'^set\(HPX_VERSION_{part} (\d+)\)', text, re.M).group(1)
        for part in ['MAJOR', 'MINOR', 'SUBMINOR'])


# Returns the commit of this HPX, or master if GitHub may not have the commit.
def get_hpx_commit():
    def git(*arguments):
        result = subprocess.run(['git', '-C', hpx_libs, *arguments],
                                capture_output=True, text=True)
        return result.stdout.strip() if result.returncode == 0 else ''

    if git('branch', '--remotes', '--contains', 'HEAD'):
        return git('rev-parse', 'HEAD')
    return 'master'


def license_header(holder, prefix):
    year = datetime.date.today().year
    lines = [
        f'Copyright (c) {year} {holder}', '', 'SPDX-License-Identifier: BSL-1.0',
        'Distributed under the Boost Software License, Version 1.0. (See '
        'accompanying',
        'file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)'
    ]
    return ''.join((prefix + line).rstrip() + '\n' for line in lines)


def readme(holder, title, text):
    line = '=' * len(title)
    return ('..\n' + license_header(holder, '    ') +
            f'\n{line}\n{title}\n{line}\n\n{text}')


cmakelists = r'''
# Builds HPX with the modules of this repository, to develop and to test them.
# To use the modules, build HPX with HPX_WITH_EXTERNAL_MODULES instead.

cmake_minimum_required(VERSION 3.18)
project(@name@ CXX)

# The version of HPX to use, -DHPX_REPOSITORY=... and -DHPX_COMMIT=... change
# it. To use an existing directory instead, set FETCHCONTENT_SOURCE_DIR_HPX.
if(NOT HPX_REPOSITORY)
  set(HPX_REPOSITORY "https://github.com/TheHPXProject/hpx.git")
endif()

if(NOT HPX_COMMIT)
  set(HPX_COMMIT "@commit@")
endif()

enable_testing()

include(FetchContent)
fetchcontent_declare(
  hpx
  GIT_REPOSITORY "${HPX_REPOSITORY}"
  GIT_TAG "${HPX_COMMIT}"
)

# The options of HPX, set them here as cache variables. This repository is one
# of HPX's external modules.
if(NOT CMAKE_CURRENT_SOURCE_DIR IN_LIST HPX_WITH_EXTERNAL_MODULES)
  set(HPX_WITH_EXTERNAL_MODULES
      "${CMAKE_CURRENT_SOURCE_DIR}" ${HPX_WITH_EXTERNAL_MODULES}
      CACHE STRING "List of repositories with additional modules" FORCE
  )
endif()

fetchcontent_makeavailable(hpx)

# The target 'check' builds and runs the tests of the modules in this repository
file(
  GLOB module_lists
  RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/libs"
  CONFIGURE_DEPENDS "libs/*/*/CMakeLists.txt"
)

set(modules)
set(test_targets)
foreach(module_list ${module_lists})
  get_filename_component(module "${module_list}" DIRECTORY)
  get_filename_component(module "${module}" NAME)
  list(APPEND modules ${module})
  foreach(kind unit regressions performance examples headers)
    if(TARGET tests.${kind}.modules.${module})
      list(APPEND test_targets tests.${kind}.modules.${module})
    endif()
  endforeach()
endforeach()

if(test_targets)
  string(REPLACE ";" "|" modules "${modules}")
  add_custom_target(
    check
    COMMAND
      "${CMAKE_CTEST_COMMAND}" --build-config $<CONFIG> --output-on-failure
      --no-tests=error --tests-regex "[.]modules[.](${modules})[.]"
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
    USES_TERMINAL VERBATIM
  )

  add_dependencies(check ${test_targets})
endif()
'''

workflow = r'''
# Builds HPX with the modules of this repository, and runs their tests. Changes are
# tested with the commit of HPX that is set in CMakeLists.txt. The nightly run uses
# the master branch of HPX, to find changes there that break the modules.

name: Tests

on:
  pull_request:
  push:
    branches: [main, master]
  schedule:
    - cron: '0 5 * * *'
  workflow_dispatch:

concurrency:
  group: ${{ github.workflow }}-${{ github.ref }}-${{ github.event_name }}
  cancel-in-progress: true

jobs:
  test:
    runs-on: ubuntu-latest
    container: stellargroup/build_env:17

    steps:
    - uses: actions/checkout@v7
    - name: Configure
      shell: bash
      run: |
          cmake \
              -S . \
              -B build \
              -GNinja \
              ${{ github.event_name == 'schedule' && '-DHPX_COMMIT=master' || '' }} \
              -DCMAKE_BUILD_TYPE=Release \
              -DHPX_WITH_MALLOC=system \
              -DHPX_WITH_FETCH_ASIO=ON \
              -DHPX_WITH_EXAMPLES=ON \
              -DHPX_WITH_TESTS=ON \
              -DHPX_WITH_TESTS_HEADERS=ON \
              -DHPX_WITH_COMPILER_WARNINGS=ON \
              -DHPX_WITH_COMPILER_WARNINGS_AS_ERRORS=ON \
              -DHPX_WITH_CHECK_MODULE_DEPENDENCIES=ON
    - name: Build and test
      shell: bash
      run: |
          cmake --build build --target check
'''


# Creates the files of a new repository that aren't there yet
def create_repository_files(repository, name, holder):
    def create(filename, text):
        file = repository / filename
        if not file.exists():
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_text(text, encoding='utf-8')

    create('CMakeLists.txt', license_header(holder, '# ') +
           cmakelists.replace('@name@', name)
                     .replace('@commit@', get_hpx_commit()))
    create('.github/workflows/tests.yml',
           license_header(holder, '# ') + workflow)
    if not any(repository.glob('README*')):
        create('README.rst', readme(holder, repository.name, '''Modules for HPX. To build them as a part of HPX, configure HPX with:

.. code-block:: shell-session

    $ cmake -DHPX_WITH_EXTERNAL_MODULES=<path to this directory> ...

To develop and to test the modules, this directory can be built as well. It
fetches HPX and builds it with the modules:

.. code-block:: shell-session

    $ cmake -S . -B build -DHPX_WITH_TESTS=ON -DHPX_WITH_TESTS_HEADERS=ON ...
    $ cmake --build build --target check
'''))


# Creates the module with the script for HPX's own modules. That script also
# rewrites the files that list all modules, so it runs in a temporary directory.
def create_module(module_dir, lib_name, module_name, holder):
    with tempfile.TemporaryDirectory() as tmp:
        (pathlib.Path(tmp) / lib_name).mkdir()
        subprocess.run(
            [sys.executable, hpx_libs / 'create_module_skeleton.py', lib_name,
             module_name], cwd=tmp, check=True)

        created = pathlib.Path(tmp) / lib_name / module_name
        year = datetime.date.today().year
        for file in created.rglob('*'):
            if file.is_file():
                text = re.sub(r'Copyright \(c\) \d+ TheHPXProject',
                              lambda _: f'Copyright (c) {year} {holder}',
                              file.read_text(encoding='utf-8'))
                file.write_text(text, encoding='utf-8')
        (created / 'README.rst').write_text(
            readme(holder, module_name,
                   'TODO: High-level description of the module.\n'),
            encoding='utf-8')

        module_dir.parent.mkdir(parents=True, exist_ok=True)
        shutil.move(created, module_dir)


# Returns the text of hpx_external_modules.cmake with the module added to the
# call of hpx_add_external_modules, or None if the call is too unusual.
def add_to_call(text, lib_name, module_name):
    call = re.search(r'^hpx_add_external_modules\(([^()#";]*)\)', text, re.M)
    # bracket arguments ([[...]]) can't be split into words without changing
    # them
    if not call or re.search(r'\[=*\[', call.group(1)):
        return None

    arguments = call.group(1).split()
    if not arguments or arguments[0] in keywords:
        return None
    values = {}
    current = None
    for argument in arguments[1:]:
        if argument in keywords:
            current = values.setdefault(argument, [])
        elif current is None:
            return None
        else:
            current.append(argument)
    values.setdefault(lib_name.upper(), []).append(module_name)

    return (text[:call.start()] + format_call(arguments[0], values) +
            text[call.end():])


# in the format of cmake-format
def format_call(name, values):
    result = f'hpx_add_external_modules(\n  {name}\n'
    for keyword in keywords:
        if keyword in values:
            start = f'  {keyword} '
            lines = textwrap.wrap(' '.join(values[keyword]), 80 - len(start),
                                  break_long_words=False,
                                  break_on_hyphens=False)
            if len(values[keyword]) > 6 or len(lines) > 2:
                lines = values[keyword]
                # the values of a long keyword start on a new line
                if keyword == 'PACKAGE_INCLUDES':
                    start = ' ' * 4
                    result += f'  {keyword}\n'
            line = start + ('\n' + ' ' * len(start)).join(lines)
            result += line + '\n'
    return result + ')'


def main():
    args = parse_arguments()
    lib_name, module_name = args.lib_name, args.module_name
    repository = args.repository.resolve()
    module_dir = repository / 'libs' / lib_name / module_name
    list_file = repository / 'hpx_external_modules.cmake'

    if not re.fullmatch(r'[a-z][a-z0-9_]*', module_name):
        sys.exit(f"error: '{module_name}' is not a valid module name (use "
                 'lowercase letters, digits and underscores)')
    for lib in ['core', 'full']:
        if (hpx_libs / lib / module_name).exists():
            sys.exit(f"error: HPX has a module '{module_name}' already")
        if (repository / 'libs' / lib / module_name).exists():
            sys.exit(f'error: {repository / "libs" / lib / module_name} exists '
                     'already')

    # nothing is written before the checks have passed
    by_hand = False
    name = re.sub(r'\W', '_', repository.name)
    new_repository = not list_file.exists()
    if not new_repository:
        text = add_to_call(list_file.read_text(encoding='utf-8'), lib_name,
                           module_name)
        by_hand = text is None
    else:
        text = license_header(args.copyright, '# ') + '''
# Lists the modules for HPX, see the CMake option HPX_WITH_EXTERNAL_MODULES. The
# options of the modules are defined here as well.

''' + format_call(name, {
            'MINIMUM_HPX_VERSION': [get_hpx_version()],
            lib_name.upper(): [module_name]
        }) + '\n'

    create_module(module_dir, lib_name, module_name, args.copyright)
    if not by_hand:
        list_file.write_text(text, encoding='utf-8')

    if new_repository:
        create_repository_files(repository, name, args.copyright)

    print(f'Created {module_dir}')
    if by_hand:
        print(f'Please add the module to {list_file}:\n'
              f'    {lib_name.upper()} {module_name}')
    print(f'Configure HPX with -DHPX_WITH_EXTERNAL_MODULES={repository}')


if __name__ == '__main__':
    main()
