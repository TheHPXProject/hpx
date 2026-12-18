#!/usr/bin/env python3
'''
Copyright (c) 2019-2020 ETH Zurich
Copyright (c) 2018      Thomas Heller
Copyright (c) 2022-2026 Hartmut Kaiser

SPDX-License-Identifier: BSL-1.0
Distributed under the Boost Software License, Version 1.0. (See accompanying
file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

create_module_skeleton.py - A tool to generate a module skeleton to be used
as a component of HPX
'''

import datetime, os, re, sys

if len(sys.argv) != 3:
    print('Usage: %s <lib_name> <module_name>' % sys.argv[0])
    print('       %s <lib_name> --recreate-index' % sys.argv[0])
    print('Generates the skeleton for module_name in the <lib_name> directory under the current working directory')
    print('(run it in the directory libs), and recreates <lib_name>/CMakeLists.txt and <lib_name>/modules.rst, which')
    print('list all modules. --recreate-index only recreates these two files.')
    sys.exit(1)

lib_name = sys.argv[1]
module_name = sys.argv[2]
header_str = '=' * len(module_name)
year = datetime.date.today().year

if not os.path.isdir(lib_name):
    sys.exit(f"error: there is no directory '{lib_name}' here, run this script in the directory libs")

if module_name != '--recreate-index':
    if not re.fullmatch('[a-z][a-z0-9_]*', module_name):
        sys.exit(f"error: '{module_name}' is not a valid module name (use lowercase letters, digits and underscores)")
    # the names are unique across all libraries
    for lib in sorted(os.listdir('.')):
        if os.path.exists(os.path.join(lib, module_name)):
            sys.exit(f'error: {os.path.join(lib, module_name)} exists already')


cmake_header = f'''# Copyright (c) {year} TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
'''

readme_template = f'''
..
    Copyright (c) {year} TheHPXProject

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

{header_str}
{module_name}
{header_str}

This module is part of HPX.

Documentation can be found `here
<https://docs.hpx.dev/latest/html/modules/{module_name}/docs/index.html>`__.
'''

index_rst = f'''..
    Copyright (c) {year} TheHPXProject

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_{module_name}:

{header_str}
{module_name}
{header_str}

TODO: High-level description of the module.

See the :ref:`API reference <modules_{module_name}_api>` of this module for more
details.

'''

# the modules of the full library need the distributed runtime
distributed_only = '''
if(NOT HPX_WITH_DISTRIBUTED_RUNTIME)
  return()
endif()
''' if lib_name == 'full' else ''

if lib_name == 'full':
    dependencies = '  DEPENDENCIES hpx_core'
else:
    dependencies = '  MODULE_DEPENDENCIES hpx_config'


# the call of a command in the format of cmake-format
def command(indent, name, *arguments):
    line = f'{indent}{name}({" ".join(arguments)})'
    if len(line) <= 80:
        return line

    line = f'{indent}  {" ".join(arguments)}'
    if len(line) >= 80:
        line = '\n'.join(f'{indent}  {argument}' for argument in arguments)
    return f'{indent}{name}(\n{line}\n{indent})'


def pseudo_target(indent, kind):
    return command(indent, 'add_hpx_pseudo_target', f'{kind}.{module_name}')


def pseudo_dependencies(indent, kind):
    return command(indent, 'add_hpx_pseudo_dependencies', kind,
                   f'{kind}.{module_name}')


root_cmakelists_template = cmake_header + distributed_only + f'''
list(APPEND CMAKE_MODULE_PATH "${{CMAKE_CURRENT_SOURCE_DIR}}/cmake")

set({module_name}_headers)

# cmake-format: off
set({module_name}_compat_headers)
# cmake-format: on

set({module_name}_sources)

include(HPX_AddModule)
add_hpx_module(
  {lib_name} {module_name}
  GLOBAL_HEADER_GEN ON
  GLOBAL_HEADER_MODULE_GEN ON
  SOURCES ${{{module_name}_sources}}
  HEADERS ${{{module_name}_headers}}
  COMPAT_HEADERS ${{{module_name}_compat_headers}}
{dependencies}
  CMAKE_SUBDIRS examples tests
)
'''

examples_cmakelists_template = cmake_header + f'''
if(HPX_WITH_EXAMPLES)
{pseudo_target('  ', 'examples.modules')}
{pseudo_dependencies('  ', 'examples.modules')}

  if(HPX_WITH_TESTS AND HPX_WITH_TESTS_EXAMPLES)
{pseudo_target('    ', 'tests.examples.modules')}
{pseudo_dependencies('    ', 'tests.examples.modules')}
  endif()
endif()
'''

tests_cmakelists_template = cmake_header + f'''
include(HPX_Message)

if(HPX_WITH_TESTS)
  if(HPX_WITH_TESTS_UNIT)
{pseudo_target('    ', 'tests.unit.modules')}
{pseudo_dependencies('    ', 'tests.unit.modules')}

    add_subdirectory(unit)
  endif()

  if(HPX_WITH_TESTS_REGRESSIONS)
{pseudo_target('    ', 'tests.regressions.modules')}
{pseudo_dependencies('    ', 'tests.regressions.modules')}

    add_subdirectory(regressions)
  endif()

  if(HPX_WITH_TESTS_BENCHMARKS)
{pseudo_target('    ', 'tests.performance.modules')}
{pseudo_dependencies('    ', 'tests.performance.modules')}

    add_subdirectory(performance)
  endif()

  if(HPX_WITH_TESTS_HEADERS)
    add_hpx_header_tests(
      modules.{module_name}
      HEADERS ${{{module_name}_headers}}
      HEADER_ROOT ${{PROJECT_SOURCE_DIR}}/include
      DEPENDENCIES hpx_{module_name}
    )
  endif()
endif()
'''

if module_name != '--recreate-index':
    def mkdir(path):
        if not os.path.exists(path):
            os.makedirs(path)

    mkdir(os.path.join(lib_name, module_name))

    ################################################################################
    # Generate basic directory structure
    for subdir in ['docs', 'examples', 'include', 'src', 'tests']:
        path = os.path.join(lib_name, module_name, subdir)
        mkdir(path)
    # Generate include directory structure
    # Normalize path...
    include_path = ''.join(module_name)
    path = os.path.join(lib_name, module_name, 'include', 'hpx', include_path)
    mkdir(path)
    path = os.path.join(lib_name, module_name, 'tests', 'unit')
    mkdir(path)
    path = os.path.join(lib_name, module_name, 'tests', 'regressions')
    mkdir(path)
    path = os.path.join(lib_name, module_name, 'tests', 'performance')
    mkdir(path)
    ################################################################################

    ################################################################################
    # Generate README skeleton
    with open(os.path.join(lib_name, module_name, 'README.rst'), 'w') as f:
        f.write(readme_template)
    ################################################################################

    ################################################################################
    # Generate CMakeLists.txt skeletons

    # Generate top level CMakeLists.txt
    with open(os.path.join(lib_name, module_name, 'CMakeLists.txt'), 'w') as f:
        f.write(root_cmakelists_template)

    # Generate docs/index.rst
    with open(os.path.join(lib_name, module_name, 'docs', 'index.rst'), 'w') as f:
        f.write(index_rst)

    # Generate examples/CMakeLists.txt
    with open(os.path.join(lib_name, module_name, 'examples', 'CMakeLists.txt'), 'w') as f:
        f.write(examples_cmakelists_template)

    # Generate tests/CMakeLists.txt
    with open(os.path.join(lib_name, module_name, 'tests', 'CMakeLists.txt'), 'w') as f:
        f.write(tests_cmakelists_template)

    # Generate tests/unit/CMakeLists.txt
    with open(os.path.join(lib_name, module_name, 'tests', 'unit', 'CMakeLists.txt'), 'w') as f:
        f.write(cmake_header)

    # Generate tests/regressions/CMakeLists.txt
    with open(os.path.join(lib_name, module_name, 'tests', 'regressions', 'CMakeLists.txt'), 'w') as f:
        f.write(cmake_header)

    # Generate tests/performance/CMakeLists.txt
    with open(os.path.join(lib_name, module_name, 'tests', 'performance', 'CMakeLists.txt'), 'w') as f:
        f.write(cmake_header)
    ################################################################################

################################################################################

# Scan directory to get all modules...
modules = sorted(module for module in os.listdir(lib_name)
                 if os.path.isfile(os.path.join(lib_name, module, 'CMakeLists.txt')))

# Generate the CMakeLists.txt of the library
module_list = ''.join(f'    {module}\n' for module in modules)

if lib_name == 'full':
    add_modules = '''  # the parcelports module is handled explicitly after all other modules have
  # been processed (see HPX_ParcelPorts.cmake)
  if(NOT (${module} STREQUAL "parcelports"))
    add_subdirectory(${module})
  endif()'''
else:
    add_modules = '  add_subdirectory(${module})'

modules_cmakelists = f'''# Copyright (c) 2020-{year} The STE||AR-Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# Do not edit this file! It has been generated by the
# libs/create_module_skeleton.py script.

include(HPX_Message)

# cmake-format: off
set(_hpx_{lib_name}_modules
{module_list})
# cmake-format: on

hpx_info("")
hpx_info("  Configuring libhpx{"_" + lib_name if lib_name != "full" else ""} modules:")

foreach(module ${{_hpx_{lib_name}_modules}})
{add_modules}
endforeach()

# modules from outside of HPX's source tree (see HPX_WITH_EXTERNAL_MODULES)
hpx_add_external_module_directories({lib_name} _hpx_{lib_name}_modules)

set(_hpx_{lib_name}_modules
    ${{_hpx_{lib_name}_modules}}
    PARENT_SCOPE
)
'''

with open(os.path.join(lib_name, 'CMakeLists.txt'), 'w') as f:
    f.write(modules_cmakelists)

# Generate the list of the modules' documentation
header_name_str = "Main |hpx| modules" if lib_name == "full" else lib_name.capitalize() + " modules"
header_underline_str = '=' * len(header_name_str)

modules_rst = f'''..
    Copyright (c) 2018-{year} The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _{lib_name}_modules:

{header_underline_str}
{header_name_str}
{header_underline_str}

.. toctree::
   :maxdepth: 2

'''
for module in modules:
    # some modules have no documentation
    if os.path.isfile(os.path.join(lib_name, module, 'docs', 'index.rst')):
        modules_rst += f'   /libs/{lib_name}/{module}/docs/index.rst\n'

with open(os.path.join(lib_name, 'modules.rst'), 'w') as f:
    f.write(modules_rst)

################################################################################
