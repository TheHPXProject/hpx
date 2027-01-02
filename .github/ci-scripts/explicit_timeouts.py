#!/usr/bin/env python3
# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# Reads the output of 'ctest --show-only=json-v1' from stdin and writes, for
# the executables in <bin directory> that tests with a TIMEOUT of their own
# run, one line '<executable name> <seconds>': when hang_backtraces.sh is to
# take their backtraces. CTest kills such a test at its own TIMEOUT, which the
# grace added to the default timeout doesn't extend, so the backtraces are
# taken <lead> seconds before it, or a quarter of it before for short ones
# (the earliest of the tests that run the same executable). Executables are
# found as arguments and as values of options (a worker given as
# --launch=<path>); scripts in the directory (hpxrun.py) run as their
# interpreter and are left out.
#
# Usage: explicit_timeouts.py <bin directory> <lead seconds>

import json
import math
import os
import sys

bin_dir = os.path.realpath(sys.argv[1])
lead = int(sys.argv[2])

limits = {}
for test in json.load(sys.stdin).get("tests", []):
    timeout = next((p.get("value") for p in test.get("properties", [])
                    if p.get("name") == "TIMEOUT"), None)
    if timeout is None:
        continue
    seconds = math.floor(float(timeout))
    limit = max(1, seconds - min(lead, seconds // 4))
    for arg in test.get("command", []):
        if arg.startswith("-") and "=" in arg:
            arg = arg.split("=", 1)[1]
        if os.path.dirname(os.path.realpath(arg)) == bin_dir and \
                not arg.endswith(".py"):
            name = os.path.basename(arg)
            limits[name] = min(limit, limits.get(name, limit))

for name, limit in sorted(limits.items()):
    print(name, limit)
