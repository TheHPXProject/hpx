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

With --write, writes the file for HPX's CMake option
HPX_WITH_ITERATION_FACTORS_FILE instead, from outputs of

    task_size_single_loop_test --hpx:threads=<all> --rates --loops=all \\
        --executor=<executor>

on the machine HPX is built for (or on several, which count alike): the factors
with which its loops run fastest, where they gain at least --min-gain percent
over HPX's and at least three of four outputs agree. Here, give the outputs for
all the executors the loops will run on, and those of several processes for
each, best on more than one node: rates are compared within a process only, the
median over the processes counts, and one process alone often shows gains that
the next one doesn't have. Example:

    iteration_factors.py --write=factors.cmake \\
        spark=sfj1.csv spark=sfj2.csv spark=parallel1.csv spark=parallel2.csv

HPX's names for the factors depend on the build: a build with datapar kernels
measures the factors of the kernels, one without them those of the element-wise
loops.
"""

import argparse
import collections
import csv
import datetime
import fractions
import math
import statistics
import sys

HEADER = ["loop", "elements", "ns_per_element", "bytes", "factor", "measured_factor"]

RATES_HEADER = [
    "loop",
    "constant",
    "elements",
    "placement",
    "factor",
    "built_in_rate",
    "rate",
    "cores",
    "median_us",
]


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


def as_ratio(factor):
    """A float printed with six digits as the ratio of small integers it was"""
    return fractions.Fraction(factor).limit_denominator(64)


def read_rates(arguments):
    """The outputs of --rates: the built-in rate, HPX's factor of each constant,
    the builds, and cases[constant][machine][loop, elements, placement][factor], the
    times at a factor over the mean of the process by the process's file"""
    built_in, current, builds = set(), {}, []
    cases = collections.defaultdict(
        lambda: collections.defaultdict(
            lambda: collections.defaultdict(lambda: collections.defaultdict(dict))
        )
    )
    for machine, file in arguments:
        with open(file, newline="", encoding="utf-8") as stream:
            lines = stream.read().splitlines()
        header = ",".join(RATES_HEADER)
        if header not in lines:
            sys.exit(f"{file}: no output of task_size_single_loop_test --rates")
        start = lines.index(header)
        build = lines[start - 1] if start > 0 else ""
        if build.startswith("# ") and (machine, build[2:]) not in builds:
            builds.append((machine, build[2:]))

        run = collections.defaultdict(dict)
        for row in csv.reader(lines[start + 1 :]):
            if len(row) != len(RATES_HEADER):
                continue
            row = dict(zip(RATES_HEADER, row))
            constant = row["constant"]
            if constant == "-":
                continue
            if "|" in constant:
                sys.exit(
                    f"{file}: {row['loop']} ran with one of {constant}, which have the same "
                    "factor in this build: measure with a build that has HPX's own factors"
                )
            factor, rate = as_ratio(float(row["factor"])), int(row["built_in_rate"])
            if current.setdefault(constant, factor) != factor:
                sys.exit(f"{file}: HPX's factor {constant} differs from {current[constant]}")
            built_in.add(rate)
            # a loop at twice the rate runs as it would with half the factor
            case = constant, row["loop"], row["elements"], row["placement"]
            run[case][factor * rate / int(row["rate"])] = float(row["median_us"])
        for (constant, *case), times in run.items():
            mean = geomean(times.values())
            for factor, time in times.items():
                cases[constant][machine][tuple(case)][factor][file] = time / mean
    if len(built_in) != 1:
        sys.exit("the files don't have one built-in copy rate")
    return built_in.pop(), current, builds, cases


def agreement(by_machine, now, best):
    """How many of the outputs with a constant are faster at best than now"""
    ratios = collections.defaultdict(list)
    for by_case in by_machine.values():
        for times in by_case.values():
            for file in times[now].keys() & times[best].keys():
                ratios[file].append(times[now][file] / times[best][file])
    return sum(geomean(values) > 1 for values in ratios.values()), len(ratios)


def best_factors(current, cases, min_gain):
    """For all constants: the name, HPX's factor, the best one if it gains enough, the
    gain in percent, and the outputs that agree and all of them"""
    for constant, by_machine in cases.items():
        machines = []
        for by_case in by_machine.values():
            medians = [
                {factor: statistics.median(runs.values()) for factor, runs in times.items()}
                for times in by_case.values()
            ]
            # (all cases have the same factors, but for an interrupted run)
            common = set.intersection(*(set(times) for times in medians))
            machines.append({f: geomean(times[f] for times in medians) for f in common})
        common = set.intersection(*(set(times) for times in machines))
        times = {f: geomean(machine[f] for machine in machines) for f in common}
        now = current[constant]
        if now not in times:
            sys.exit(f"{constant}: no times at HPX's own rate")
        best = min(times, key=times.get)
        gain = 100 * (times[now] / times[best] - 1)
        agree, outputs = agreement(by_machine, now, best)
        if gain < min_gain or 4 * agree < 3 * outputs:
            best = now
        yield constant, now, best, gain, agree, outputs


def write_factors(file, arguments, min_gain):
    rate, current, builds, cases = read_rates(arguments)
    changed = []
    print(f"{'factor':24} {'HPX':>6} {'written':>8} {'gain':>7} {'agree':>8}")
    for constant, now, best, gain, agree, outputs in best_factors(current, cases, min_gain):
        written = str(best) if best != now else "-"
        print(f"{constant:24} {str(now):>6} {written:>8} {gain:6.1f}% {agree:>4}/{outputs}")
        if best != now:
            changed.append(f"    {constant}={best.numerator}/{best.denominator}  # {now}")
    lines = [
        # REUSE-IgnoreStart (the header of the file written, not of this one)
        f"# Copyright (c) {datetime.date.today().year} TheHPXProject",
        "#",
        "# SPDX-License-Identifier: BSL-1.0",
        "# Distributed under the Boost Software License, Version 1.0. (See accompanying",
        "# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)",
        # REUSE-IgnoreEnd
        "",
        "# Iteration factors for HPX_WITH_ITERATION_FACTORS_FILE, written by",
        "# tools/iteration_factors.py; the factors HPX had are in the comments.",
        "#",
        *(f"# {machine}: {build}" for machine, build in builds),
        f"set(HPX_ITERATION_FACTORS_COPY_BYTES_PER_NS {rate})",
        "set(HPX_ITERATION_FACTORS",
        *changed,
        ")",
    ]
    with open(file, "w", encoding="utf-8") as stream:
        stream.write("\n".join(lines) + "\n")
    if len(arguments) < 8:
        print(f"only {len(arguments)} outputs: take at least 4 for each executor", file=sys.stderr)


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("files", nargs="+", type=machine_and_file, metavar="machine=file")
    parser.add_argument("--write", metavar="file", help="write a file of factors for CMake")
    parser.add_argument(
        "--min-gain",
        type=float,
        default=3.0,
        metavar="percent",
        help="with --write, keep HPX's factor for a smaller gain (default: 3)",
    )
    arguments = parser.parse_args()
    if arguments.write:
        write_factors(arguments.write, arguments.files, arguments.min_gain)
        return
    compiled, measured = collect(arguments.files)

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
