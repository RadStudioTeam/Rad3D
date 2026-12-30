# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
"""Validate a device or simulator soak report against its requested duration."""
import math
import sys

if len(sys.argv) != 4:
    sys.exit("Usage: check-ipad-soak.py REPORT PREFIX SECONDS")
path, prefix, requested_raw = sys.argv[1:]
if prefix not in ("PASS mixedSoak ", "PASS soak "):
    sys.exit("FAIL unknown soak mode")
if not requested_raw.isdecimal() or len(requested_raw) > 4:
    sys.exit("FAIL invalid soak duration")
requested = int(requested_raw)
if not 0 < requested <= 3600:
    sys.exit("FAIL soak duration must be 1..3600 seconds")
effective_requested = max(requested, 5)
with open(path, encoding="utf-8", errors="replace") as handle:
    text = handle.read().strip()
if len(text.splitlines()) != 1 or not text.startswith(prefix) or "FAIL" in text:
    sys.exit(f"FAIL soak report is not a clean {prefix!r} report: {text[:200]!r}")
fields = {}
for token in text.split():
    if "=" in token:
        key, value = token.split("=", 1)
        if key in fields:
            sys.exit(f"FAIL soak duplicate field {key}")
        fields[key] = value
if "seconds" not in fields:
    sys.exit("FAIL soak report missing seconds")
try:
    elapsed = float(fields["seconds"])
except ValueError as exc:
    sys.exit(f"FAIL soak non-numeric seconds: {exc}")
if not math.isfinite(elapsed) or elapsed <= 0:
    sys.exit(f"FAIL soak seconds must be positive and finite, got {elapsed}")
min_elapsed = effective_requested
if elapsed < min_elapsed:
    sys.exit(f"FAIL soak seconds={elapsed:g} below minimum {min_elapsed:g} for requested {requested:g}s")
required_one = ["autoSaveUnder5", "undo30", "redo30"]
if prefix == "PASS mixedSoak ":
    required_one.append("footprintPlateauOk")
for key in required_one:
    if fields.get(key) != "1":
        sys.exit(f"FAIL soak requires {key}=1, got {fields.get(key)!r}")
if prefix == "PASS mixedSoak ":
    if fields.get("clock") != "uptime":
        sys.exit("FAIL mixedSoak requires an uptime-based report")
    numeric_nonnegative = (
        "historyBaselineSteps", "historyBaselineBytes", "historyEndSteps", "historyEndBytes",
        "arrayMs", "editorFeedbackMs", "editorMs",
        "maxGroup", "commandMs", "rebuildMs", "snapshotMs", "sceneMs", "uploadMs",
        "maxMainGapMs", "feedbackMs", "feedbackN", "thermalPeak", "recoveryMs", "peakSteps", "peakBytes",
        "residentBaselineMB", "residentPeakMB", "residentEndMB",
        "physFootprintBaselineMB", "physFootprintPeakMB", "physFootprintEndMB",
        "maxAutoSaveSeconds", "maxAutoSaveWriteSeconds", "maxCommitToSaveStartSeconds",
    )
    for key in numeric_nonnegative:
        if key not in fields:
            sys.exit(f"FAIL mixedSoak missing {key}")
        try:
            value = float(fields[key])
        except ValueError:
            sys.exit(f"FAIL mixedSoak non-numeric {key}: {fields[key]!r}")
        if not math.isfinite(value) or value < 0:
            sys.exit(f"FAIL mixedSoak {key} must be finite and non-negative, got {fields[key]!r}")
    for unit in ("Steps", "Bytes"):
        for sample in ("Baseline", "End"):
            value = float(fields["history" + sample + unit])
            if not value.is_integer() or value > float(fields["peak" + unit]):
                sys.exit(f"FAIL mixedSoak invalid history {sample}{unit}")
    if (not 0 < float(fields["editorFeedbackMs"]) <= min(200, float(fields["editorMs"]))
            or float(fields["arrayMs"]) <= 0):
        sys.exit("FAIL mixedSoak editor feedback or array timing")
    for key, limit in (("maxMainGapMs", 1000), ("feedbackMs", 200),
                       ("peakSteps", 50), ("peakBytes", 128 * 1024 * 1024)):
        if float(fields[key]) > limit:
            sys.exit(f"FAIL mixedSoak {key} exceeds {limit}")
    for key in ("feedbackN", "peakSteps", "peakBytes", "thermalPeak"):
        if not float(fields[key]).is_integer():
            sys.exit(f"FAIL mixedSoak non-integral {key}")
    try:
        peaks = [float(s) for s in fields.get("slotSeconds", "").split(",")]
    except ValueError:
        sys.exit("FAIL mixedSoak invalid slotSeconds")
    if (len(peaks) != 12 or any(not math.isfinite(v) or v < 0 for v in peaks)
            or max(peaks) != float(fields["maxGroup"])):
        sys.exit("FAIL mixedSoak inconsistent slotSeconds")
    if requested >= 1800:
        if min(peaks) <= 0:
            sys.exit("FAIL mixedSoak missing workload")
        for key in ("commandMs", "rebuildMs", "snapshotMs", "sceneMs", "uploadMs",
                    "recoveryMs", "peakSteps", "peakBytes", "maxMainGapMs", "feedbackMs"):
            if float(fields[key]) <= 0:
                sys.exit(f"FAIL mixedSoak missing measurement {key}")
    for key in ("maxAutoSaveSeconds", "maxAutoSaveWriteSeconds", "maxCommitToSaveStartSeconds"):
        if float(fields[key]) >= 5:
            sys.exit(f"FAIL mixedSoak {key}={fields[key]} must be < 5 seconds")
    for key, minimum in (("feedbackN", 1), ("expectedRejects", 3), ("lifecycleNotifications", 4),
                         ("reopens", 1), ("exportReadbacks", 1),
                         ("checkpoints", 1), ("recoveryChecks", 1), ("edits", 1)):
        try:
            value = float(fields.get(key, "nan"))
        except ValueError:
            value = float("nan")
        if not value.is_integer() or value < minimum:
            sys.exit(f"FAIL mixedSoak requires {key}>={minimum}, got {fields.get(key)!r}")
print(f"CHECK soak report ok seconds={elapsed:g}>={min_elapsed:g} " +
      " ".join(f"{key}=1" for key in required_one))
