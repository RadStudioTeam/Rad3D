#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
"""Gate IPAD-015 end-to-end input, drag preview and cut-visible latency report.

Usage:
    python3 scripts/check-ipad-perf.py <report.txt> \
        [--max-input-p95 30] [--max-drag-p95 50] [--max-cut-p95 300] [--min-samples 100]
"""

import argparse
import math
import sys

METRICS = (
    ("inputFrame", "inputFrameP95Ms", "inputP95Ok"),
    ("dragPreview", "dragPreviewP95Ms", "dragP95Ok"),
    ("editVisible", "editVisibleP95Ms", "editP95Ok"),
    ("undoVisible", "undoVisibleP95Ms", "undoP95Ok"),
    ("cutVisible", "cutVisibleP95Ms", "cutP95Ok"),
)
REQUIRED_SUFFIXES = ("N", "P50Ms", "P95Ms", "MaxMs")


class GateArgumentParser(argparse.ArgumentParser):
    def error(self, message):
        raise ValueError(message)


def fail(message):
    clean = str(message).replace("\r", " ").replace("\n", " ")
    print(f"FAIL iPad Perf {clean}", file=sys.stderr)
    return 1


def main(argv=None):
    parser = GateArgumentParser(description="iPad end-to-end performance gates")
    parser.add_argument("report", help="Path to input-latency report text file")
    parser.add_argument("--max-input-p95", type=float, default=30.0)
    parser.add_argument("--max-drag-p95", type=float, default=50.0)
    parser.add_argument("--max-cut-p95", type=float, default=300.0)
    parser.add_argument("--min-samples", type=float, default=100.0)
    try:
        args = parser.parse_args(argv)
    except ValueError as exc:
        return fail(f"invalid arguments: {exc}")

    for name, value in (
        ("--max-input-p95", args.max_input_p95),
        ("--max-drag-p95", args.max_drag_p95),
        ("--max-cut-p95", args.max_cut_p95),
        ("--min-samples", args.min_samples),
    ):
        if not math.isfinite(value) or value <= 0:
            return fail(f"{name} must be a finite positive number, got {value}")
    if float(int(args.min_samples)) != args.min_samples:
        return fail(f"--min-samples must be an integer, got {args.min_samples}")

    try:
        with open(args.report, "r", encoding="utf-8") as handle:
            raw_text = handle.read()
    except (OSError, UnicodeError) as exc:
        return fail(f"cannot read report {args.report}: {exc}")

    pass_line = None
    for line in raw_text.splitlines():
        stripped = line.strip()
        if stripped.startswith("FAIL inputLatency"):
            return fail("report includes failed inputLatency run")
        if stripped.startswith("PASS inputLatency "):
            if pass_line is not None:
                return fail("multiple inputLatency runs in report")
            pass_line = stripped
    if pass_line is None:
        return fail("report has no line starting with 'PASS inputLatency '")
    if "FAIL" in pass_line:
        return fail("PASS inputLatency line contains FAIL")

    fields = {}
    for token in pass_line.split()[2:]:
        if "=" in token:
            key, value = token.split("=", 1)
            if key in fields:
                return fail(f"duplicate field {key}")
            fields[key] = value

    required_keys = [f"{prefix}{suffix}" for prefix, _, _ in METRICS for suffix in REQUIRED_SUFFIXES]
    numbers = {}
    for key in required_keys:
        if key not in fields:
            return fail(f"missing required field {key}")
        try:
            value = float(fields[key])
        except ValueError:
            return fail(f"field {key} is not numeric: {fields[key]}")
        if not math.isfinite(value):
            return fail(f"field {key} is not finite: {fields[key]}")
        numbers[key] = value

    limits = {
        "inputFrame": args.max_input_p95,
        "dragPreview": args.max_drag_p95,
        "editVisible": 300,
        "undoVisible": 500,
        "cutVisible": args.max_cut_p95,
    }
    for prefix, _, ok_key in METRICS:
        n = numbers[f"{prefix}N"]
        p95 = numbers[f"{prefix}P95Ms"]
        limit = limits[prefix]
        if not n.is_integer():
            return fail(f"{prefix}N must be an integer")
        if not 0 <= numbers[prefix + "P50Ms"] <= p95 <= numbers[prefix + "MaxMs"]:
            return fail(f"{prefix} requires 0 <= P50 <= P95 <= Max")
        if n < args.min_samples:
            return fail(f"{prefix}N={n:g} below minimum samples {args.min_samples:g}")
        expected_ok = 1 if p95 <= limit else 0
        if ok_key in fields:
            if fields[ok_key] != str(expected_ok):
                return fail(f"{ok_key}={fields[ok_key]} disagrees with measured {prefix}P95Ms={p95:g} (limit {limit:g}, expected {expected_ok})")
        if p95 > limit:
            return fail(f"{prefix}P95Ms={p95:g} exceeds threshold {limit:g}")

    if "e2eSamples100" in fields:
        expected_e2e = 1 if all(numbers[f"{prefix}N"] >= 100.0 for prefix, _, _ in METRICS) else 0
        if fields["e2eSamples100"] != str(expected_e2e):
            return fail(f"e2eSamples100={fields['e2eSamples100']} disagrees with sample counts")

    lines = ["metric        N      P50(ms)     P95(ms)     Max(ms)"]
    for prefix, _, _ in METRICS:
        lines.append(
            f"{prefix:<13} {numbers[prefix + 'N']:>5g}  "
            f"{numbers[prefix + 'P50Ms']:>11.3f}  "
            f"{numbers[prefix + 'P95Ms']:>11.3f}  "
            f"{numbers[prefix + 'MaxMs']:>11.3f}"
        )
    for line in lines:
        print(line)
    min_n = min(int(numbers[f"{prefix}N"]) for prefix, _, _ in METRICS)
    print(
        f"PASS iPad Perf Gates inputP95={numbers['inputFrameP95Ms']:g} "
        f"dragP95={numbers['dragPreviewP95Ms']:g} cutP95={numbers['cutVisibleP95Ms']:g} n={min_n}"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
