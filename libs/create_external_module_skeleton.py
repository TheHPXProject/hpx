#!/usr/bin/env python3
'''
Copyright (c) 2026 TheHPXProject

SPDX-License-Identifier: BSL-1.0
Distributed under the Boost Software License, Version 1.0. (See accompanying
file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

create_external_module_skeleton.py - A tool to generate the skeleton of a module
in a repository outside of HPX (see the CMake option HPX_WITH_EXTERNAL_MODULES).
It creates the repository's hpx_external_modules.cmake, or adds the module to it.
'''

import argparse
import datetime
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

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
    text = (hpx_libs.parent / 'CMakeLists.txt').read_text()
    return '.'.join(
        re.search(rf'^set\(HPX_VERSION_{part} (\d+)\)', text, re.M).group(1)
        for part in ['MAJOR', 'MINOR', 'SUBMINOR'])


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
                              file.read_text())
                file.write_text(text)
        (created / 'README.rst').write_text(
            readme(holder, module_name,
                   'TODO: High-level description of the module.\n'))

        module_dir.parent.mkdir(parents=True, exist_ok=True)
        shutil.move(created, module_dir)


# Returns the text of hpx_external_modules.cmake with the module added to the
# call of hpx_add_external_modules, or None if the call is too unusual.
def add_to_call(text, lib_name, module_name):
    call = re.search(r'^hpx_add_external_modules\(([^()#"]*)\)', text, re.M)
    if not call:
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
            line = f'  {keyword} ' + ' '.join(values[keyword])
            if len(line) > 80:
                line = f'  {keyword}' + ''.join(
                    f'\n    {value}' for value in values[keyword])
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
    if list_file.exists():
        text = add_to_call(list_file.read_text(), lib_name, module_name)
        by_hand = text is None
    else:
        name = re.sub(r'\W', '_', repository.name)
        text = license_header(args.copyright, '# ') + '''
# Lists the modules for HPX, see the CMake option HPX_WITH_EXTERNAL_MODULES. The
# options of the modules are defined here as well.

''' + format_call(name, {
            'MINIMUM_HPX_VERSION': [get_hpx_version()],
            lib_name.upper(): [module_name]
        }) + '\n'

    create_module(module_dir, lib_name, module_name, args.copyright)
    if not by_hand:
        list_file.write_text(text)

    readme_file = repository / 'README.rst'
    if not any(repository.glob('README*')):
        readme_file.write_text(
            readme(
                args.copyright, repository.name, '''Modules for HPX. To build them as a part of HPX, configure HPX with:

.. code-block:: shell-session

    $ cmake -DHPX_WITH_EXTERNAL_MODULES=<path to this directory> ...
'''))

    print(f'Created {module_dir}')
    if by_hand:
        print(f'Please add the module to {list_file}:\n'
              f'    {lib_name.upper()} {module_name}')
    print(f'Configure HPX with -DHPX_WITH_EXTERNAL_MODULES={repository}')


if __name__ == '__main__':
    main()
