#!/bin/bash
# Copyright (c) 2026 The STE||AR Group
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# Writes the backtraces of all threads of every test process that is about to
# run into the CTest timeout, so that a hang leaves more behind than the
# timeout: CTest kills the test without saying where it was.
#
# Usage: hang_backtraces.sh <bin directory> <seconds> <output directory>
#                           [<limits file>]
#
# Runs until it is killed. Every few seconds it looks for processes whose
# executable is in <bin directory> (the tests and the workers they start,
# also the ones started through mpiexec) and that have been running for
# <seconds> (or the seconds the limits file gives for the executable, one
# line '<executable name> <seconds>' each). It attaches gdb to each of them once and writes
# <output directory>/backtrace_<name>_<pid>.txt. Linux only. gdb needs to be
# allowed to attach (root with CAP_SYS_PTRACE in a container, or passwordless
# sudo); if it isn't, the file holds gdb's error.
#
# After the OS threads, the file lists the HPX threads and the backtraces of
# the suspended ones (tools/gdb/hpx.py): a test that hangs usually waits in an
# HPX thread for something that doesn't come, which the OS threads don't show
# (they run the scheduling loop or sleep in it). That part needs gdb with
# Python; without it the file holds gdb's error after the OS threads.

bin_dir=$(realpath "$1")
hpx_gdb=$(realpath "$(dirname "${BASH_SOURCE[0]}")/../../tools/gdb/hpx.py")
limit=$2
out_dir=$3
limits_file=$4

mkdir -p "$out_dir"

declare -A limits
if [ -n "$limits_file" ] && [ -f "$limits_file" ]; then
  while read -r name seconds; do
    [ -n "$name" ] && limits[$name]=$seconds
  done < "$limits_file"
fi
clk_tck=$(getconf CLK_TCK)

gdb_cmd=(gdb)
if [ "$(id -u)" != 0 ] && sudo -n true 2>/dev/null; then
  gdb_cmd=(sudo -n gdb)
fi

# When killed, let the captures that are running finish first (each one is
# bounded), so that whoever waits for this script finds complete files.
trap 'wait; exit 0' TERM

declare -A dumped
while true; do
  for proc in /proc/[0-9]*; do
    pid=${proc#/proc/}
    [ -n "${dumped[$pid]}" ] && continue

    exe=$(readlink "$proc/exe" 2>/dev/null) || continue
    [ "${exe%/*}" = "$bin_dir" ] || continue

    name=${exe##*/}
    process_limit=${limits[$name]:-$limit}

    # the 22nd field of stat is the start time in clock ticks since boot;
    # the name in the second field has no spaces for our executables (the
    # age in fractions of a second, not rounded either way)
    start=$(awk '{ print $22 }' "$proc/stat" 2>/dev/null) || continue
    # (compared unrounded; the age shown is cut to tenths, never rounded up)
    # (the comparison in parentheses: in a printf argument list, mawk takes a
    # bare > for an output redirection)
    read -r age reached < <(awk -v start="$start" -v hz="$clk_tck" \
      -v limit="$process_limit" \
      '{ a = $1 - start / hz; printf "%.1f %d\n", int(a * 10) / 10, (a >= limit) }' \
      /proc/uptime)
    [ "$reached" = 1 ] || continue

    dumped[$pid]=1
    file="$out_dir/backtrace_${name}_${pid}.txt"
    echo "Test process ${name} (pid ${pid}) is running for ${age}s," \
      "writing its backtraces to ${file}"
    # In the background: a slow attach must not hold up the captures of the
    # other processes (the other localities of the same test, say), which
    # CTest may kill soon.
    {
      echo "${name} (pid ${pid}), running for ${age}s:"
      tr '\0' ' ' < "$proc/cmdline"
      echo
      # (the HPX threads last: if loading the script fails, the OS threads
      # are written all the same)
      timeout 60 "${gdb_cmd[@]}" -p "$pid" -batch -nx \
        -ex 'set pagination off' -ex 'info threads' \
        -ex 'thread apply all bt' \
        -ex "source ${hpx_gdb}" \
        -ex 'hpx list threads' -ex 'hpx bt all suspended' 2>&1
    } > "$file" &
  done
  sleep 5
done
