#!/usr/bin/env python3
#
# Copyright (c) 2026 Arpit Khandelwal
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

import sys
import collections
import csv
import math
import time
import argparse
import re

BLOCKS = [' ', '▏', '▎', '▍', '▌', '▋', '▊', '▉', '█']
SPARKS = [' ', '▂', '▃', '▄', '▅', '▆', '▇', '█']
NEW_RUN = object()

def clear_screen():
    print("\033[2J\033[H", end="")

def extract_locality(name):
    match = re.search(r'\{locality#(\d+)', name)
    return int(match.group(1)) if match else 0

def draw_bar(val, max_val, max_width=35):
    if max_val <= 0 or val <= 0:
        return ""
    scaled = (val / max_val) * max_width
    full_blocks = int(scaled)
    remainder = scaled - full_blocks

    bar = BLOCKS[-1] * full_blocks
    if remainder > 0.05:
        bar += BLOCKS[int(remainder * len(BLOCKS))]

    return bar

def draw_sparkline(history):
    if not history:
        return ""
    if len(history) == 1:
        return SPARKS[0]

    min_val, max_val = min(history), max(history)
    span = max_val - min_val
    if span == 0:
        return SPARKS[0] * len(history)

    sparkline = ""
    for v in history:
        idx = int((v - min_val) / span * (len(SPARKS) - 1))
        sparkline += SPARKS[idx]

    return sparkline.ljust(10)

def detect_anomaly(val, ema):
    """ Detects if the current value deviates wildly from the Exponential Moving Average """
    if ema == 0.0:
        return ""
    ratio = val / ema

    # Ignore anomalies for extremely tiny absolute values to prevent noise
    if ema < 0.5 and val < 0.5:
        return ""

    if ratio > 1.6:
        # Flashing Red Alert High Spike
        return f"\033[5;91m [⚡ SPIKE: +{int((ratio-1)*100)}%] \033[0m"
    elif ratio < 0.4:
        # Flashing Yellow Alert Drop
        return f"\033[5;93m [⚠️ DROP: -{int((1-ratio)*100)}%] \033[0m"
    return ""

def render_dashboard(history_dict, ema_dict, sequence_num):
    clear_screen()
    print(f"\033[93m{'='*20} HPX ADVANCED DASHBOARD (Seq: {sequence_num}) {'='*20}\033[0m\n")

    if not history_dict:
        print("Waiting for HPX counter data that matches filters...")
        return

    latest_values = {k: v[-1] for k, v in history_dict.items() if v}
    if not latest_values:
        return

    all_values = list(latest_values.values())
    global_max = max(all_values) if all_values else 1.0

    # Sort counter names primarily by Locality, then by name
    sorted_names = sorted(latest_values.keys(), key=lambda n: (extract_locality(n), n))

    current_locality = -1

    for name in sorted_names:
        loc = extract_locality(name)
        if loc != current_locality:
            print(f"\n\033[1;36m>> Locality #{loc} \033[0m")
            current_locality = loc

        val = latest_values[name]
        hist = list(history_dict[name])
        ema = ema_dict.get(name, val)

        # Color coding
        color = '\033[92m'  # Green
        if val > global_max * 0.8:
            color = '\033[91m'  # Red
        elif val > global_max * 0.4:
            color = '\033[93m'  # Yellow

        reset = '\033[0m'

        # Shorten extreme long counter names nicely
        short_name = name if len(name) < 45 else "..." + name[-42:]

        bar = draw_bar(val, global_max)
        spark = draw_sparkline(hist)
        anomaly_tag = detect_anomaly(val, ema)

        print(f"{short_name[:45]:<45} | \033[36m{spark}\033[0m | {color}{val:>12.3f}{reset} | {color}{bar}{reset} {anomaly_tag}")

    print("\n\033[90m(Press Ctrl+C to exit)\033[0m")

def is_value(field):
    """ A field of a csv row: a number, "invalid", or an array as 1:2:3 """
    try:
        for part in field.split(':'):
            float(part)
    except ValueError:
        return field == "invalid"
    return True

def read_counters(stream):
    """
    Reads the output of an HPX application run with --hpx:print-counter, in
    any of its formats:

      (default)       <name>,<count>,<time>,[s],<value>[,[<unit>]] per counter
      csv, csv-short  a header with the names, then a row of values each time

    Yields (sequence number, [(counter name, value), ...], complete), where
    complete tells that no other counters follow for this sequence number.
    Yields None to discard guessed values and NEW_RUN between full CSV runs.

    Other lines are the application's own output and are skipped, as are
    values that aren't a (finite) number.
    """
    header = []      # the names of the csv columns
    guessed = False  # header has no full names, it may be other output
    is_text = False  # the counters are printed in the default format
    last_text = []   # the last line that isn't a row, the header may be next
    row_num = 0
    warned = False

    for line in stream:
        # names with a comma are quoted
        try:
            fields = next(csv.reader([line.strip()]), [])
        except csv.Error:  # e.g. a very long line of the application
            continue
        if not fields:
            continue

        complete = False
        if len(fields) >= 5 and fields[0].startswith('/') and fields[3] == '[s]':
            try:
                seq_num = int(fields[1])
            except ValueError:
                continue
            is_text = True
            if guessed:
                guessed = False
                yield None
            counters = [(fields[0], fields[4])]
        elif all(is_value(field) for field in fields):
            if is_text:
                continue
            if len(fields) != len(header):
                # Keep a header that matched several values, HPX prints it only
                # once. A single number may have been anything.
                is_final = header and not (guessed and len(header) == 1)
                if is_final or len(fields) != len(last_text):
                    if len(fields) > 1 and not warned:
                        print(f"hpx_stat_viewer: skipping rows of {len(fields)} "
                              f"values, the header has {len(header or last_text)} "
                              "names", file=sys.stderr)
                        warned = True
                    continue
                if guessed:
                    row_num = 0
                    yield None
                header = last_text
                guessed = True
            row_num += 1
            seq_num = row_num
            counters = zip(header, fields)
            complete = True
        else:
            last_text = fields
            # full counter names can't be anything else than a new header
            if all(f.startswith('/') and '{' in f for f in fields):
                # HPX appends to the file and prints the header once per run.
                if header and not is_text:
                    yield None if guessed else NEW_RUN
                    guessed = False
                    row_num = 0
                header = fields
            continue

        values = []
        for name, text in counters:
            try:
                value = float(text)
            except ValueError:
                continue
            if math.isfinite(value):
                values.append((name, value))
        yield seq_num, values, complete

def main():
    parser = argparse.ArgumentParser(description="HPX Advanced Dashboard CLI")
    parser.add_argument('--filter', type=str, default=".*", help="Regex to filter counter names (e.g. 'idle-rate|utilization')")
    parser.add_argument('--replay', type=str, help="Path to an offline .csv HPX performance log to replay")
    parser.add_argument('--speed', type=float, default=0.2, help="Seconds to sleep between sequence updates in replay mode")
    args = parser.parse_args()

    filter_regex = re.compile(args.filter)
    history_dict = collections.defaultdict(lambda: collections.deque(maxlen=10))
    ema_dict = {}
    current_sequence = -1
    matched_earlier_run = False

    ALPHA = 0.4 # Smoothing factor for EMA

    stream = open(args.replay, 'r') if args.replay else sys.stdin

    print("====== HPX ADVANCED DASHBOARD ======")
    if args.replay:
        print(f"Replaying offline log: {args.replay} at {args.speed}s per sequence update...")
    else:
        print("Waiting for live HPX counter output on stdin...\n")

    time.sleep(1)

    try:
        drawn = True  # whether the values of current_sequence are on screen
        for sample in read_counters(stream):
            if sample is None or sample is NEW_RUN:
                # The next run may have no values that pass the filter.
                if history_dict:
                    if sample is NEW_RUN:
                        matched_earlier_run = True
                    clear_screen()
                    sys.stdout.flush()
                history_dict.clear()
                ema_dict.clear()
                current_sequence = -1
                drawn = True
                continue

            seq_num, counters, complete = sample
            counters = [c for c in counters if filter_regex.search(c[0])]
            if not counters:
                continue

            if seq_num > current_sequence and not drawn:
                render_dashboard(history_dict, ema_dict, current_sequence)
                if args.replay:
                    time.sleep(args.speed)

            current_sequence = seq_num
            drawn = False

            for counter_name, value in counters:
                history_dict[counter_name].append(value)

                # Update the Exponential Moving Average (EMA)
                if counter_name not in ema_dict:
                    ema_dict[counter_name] = value
                else:
                    ema_dict[counter_name] = (value * ALPHA) + (ema_dict[counter_name] * (1 - ALPHA))

            if complete:
                render_dashboard(history_dict, ema_dict, current_sequence)
                drawn = True
                if args.replay:
                    time.sleep(args.speed)

        # Final render when stream closes
        if not drawn:
            render_dashboard(history_dict, ema_dict, current_sequence)
        if matched_earlier_run or history_dict:
            print("\n\033[92m[DONE] Replay or Live Stream completed.\033[0m")
        else:
            print("No counter values found that match the filter.")

    except KeyboardInterrupt:
        print("\n\033[93m[EXIT] Closed by user.\033[0m")
    finally:
        if args.replay:
            stream.close()

if __name__ == '__main__':
    main()
