#!/usr/bin/env python3
#
# Copyright (c) 2026 TheHPXProject
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
"""Summarizes the iteration factors measured on one or more machines.

Reads the outputs of

    task_size_single_loop_test --hpx:threads=2 --factors --executor=<executor>

and prints for each loop the factor HPX has (see
hpx/parallel/algorithms/iteration_factors.hpp), the one measured on each
machine and the average over the machines with its range. Outputs given with the
same machine are runs of the same measurement: their median counts, and all of
them must have the same loops and sizes (an interrupted run has fewer). The
numbers of elements of a machine, and the machines, are combined with the
geometric mean.

Example:

    iteration_factors.py medusa=m1.csv medusa=m2.csv spark=s1.csv spark=s2.csv

A loop named ..._scalar runs the element-wise loop of the algorithm: compare it
with the factor of that loop, HPX prints none for it. A factor of 0 is printed
as '-', it isn't known; machines with different factors, for instance for a loop
that has a kernel on one of them only, show all of them ('3.5/11'). Don't mix
executors in one call.
"""

import argparse
import csv
import math
import statistics
import sys

HEADER = ["loop", "elements", "ns_per_element", "bytes", "factor", "measured_factor"]


def geomean(values):
    values = list(values)
    return math.exp(sum(math.log(v) for v in values) / len(values))


def machine_and_file(argument):
    machine, separator, file = argument.partition("=")
    if not separator or not machine or not file:
        raise argparse.ArgumentTypeError(f"not a machine=file: {argument}")
    return machine, file


def read_rows(file):
    """The rows of a file, which may hold other output before the header."""
    with open(file, newline="", encoding="utf-8") as stream:
        rows = iter(csv.reader(stream))
        if not any(row == HEADER for row in rows):
            sys.exit(f"{file}: no output of task_size_single_loop_test --factors")
        found = [dict(zip(HEADER, row)) for row in rows if len(row) == len(HEADER)]
    if not found:
        sys.exit(f"{file}: no loops")
    return found


def collect(arguments):
    """compiled[loop][machine], and measured[loop][machine][elements]: a list of runs"""
    compiled, measured, cases = {}, {}, {}
    for machine, file in arguments:
        rows = read_rows(file)
        found = {(row["loop"], row["elements"]) for row in rows}
        if cases.setdefault(machine, found) != found:
            sys.exit(f"{file}: not the same loops and sizes as {machine}'s other runs")
        for row in rows:
            loop, factor = row["loop"], float(row["factor"])
            # (0: not known, for instance for a range too small to partition;
            # machines may differ: remove has no kernel with NEON)
            known = compiled.setdefault(loop, {})
            if factor > 0 and known.setdefault(machine, factor) != factor:
                sys.exit(f"{file}: HPX's factor of {loop} differs from {known[machine]:g}")
            by_size = measured.setdefault(loop, {}).setdefault(machine, {})
            value = float(row["measured_factor"])
            if value > 0:
                by_size.setdefault(int(row["elements"]), []).append(value)
    return compiled, measured


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("files", nargs="+", type=machine_and_file, metavar="machine=file")
    compiled, measured = collect(parser.parse_args().files)

    machines = list(dict.fromkeys(m for loops in measured.values() for m in loops))
    width = max(len(loop) for loop in measured) + 1
    columns = [max(len(machine), 7) for machine in machines]

    def line(loop, factor, cells, average, spread):
        cells = " ".join(f"{c:>{w}}" for c, w in zip(cells, columns))
        print(f"{loop:{width}} {factor:>6} {cells} {average:>8} {spread:>13}".rstrip())

    line("loop", "HPX", machines, "average", "range")
    for loop, by_machine in measured.items():
        factors = {
            machine: geomean(statistics.median(runs) for runs in sizes.values())
            for machine, sizes in by_machine.items()
            if sizes
        }
        cells = [f"{factors[m]:.2f}" if m in factors else "-" for m in machines]
        factor = "/".join(f"{f:g}" for f in sorted(set(compiled[loop].values()))) or "-"
        if factors:
            low, high = min(factors.values()), max(factors.values())
            average = f"{geomean(factors.values()):.2f}"
            line(loop, factor, cells, average, f"{low:.2f}-{high:.2f}")
        else:
            line(loop, factor, cells, "-", "-")


if __name__ == "__main__":
    main()
