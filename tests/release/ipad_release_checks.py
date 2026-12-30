# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
"""Offline regression cases for iPad Beta validation scripts."""
from pathlib import Path
import json
import re
import runpy
import plistlib
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class ReleaseChecks(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def check_report(self, script, text, expected, *args):
        report = self.root / "report.txt"
        report.write_text(text, encoding="utf-8")
        result = subprocess.run([sys.executable, ROOT / "scripts" / script, report, *args],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, expected, result.stdout + result.stderr)
        if expected:
            self.assertIn("FAIL", result.stderr)

    def test_source_notices(self):
        check = runpy.run_path(str(ROOT / "scripts/check-licenses.py"))["header_ok"]
        for name in ("scripts/check-licenses.py", "scripts/windows.ps1", "CMakeLists.txt", "website/index.html",
                     "website/assets/css/site.css", "apps/ipad/Resources/Info.plist.in",
                     "apps/ipad/Rad3D/Licenses/OpenSourceLicenses.swift"):
            with self.subTest(name=name):
                path = ROOT / name
                text = path.read_text()
                self.assertTrue(check(path, text))
                self.assertFalse(check(path, text.replace("SPDX-License-Identifier:", "", 1)))
                self.assertFalse(check(path, text.replace("https://mozilla.org/MPL/2.0/.", "", 1)))
                self.assertFalse(check(path, 'let marker = """\n' + text + '\n"""'))

    def test_latency(self):
        valid = "PASS inputLatency " + " ".join(
            f"{metric}N=100 {metric}P50Ms=10 {metric}P95Ms=20 {metric}MaxMs=50"
            for metric in ("inputFrame", "dragPreview", "cutVisible", "editVisible", "undoVisible"))
        self.check_report("check-ipad-perf.py", valid, 0)
        for bad in (valid + " inputFrameN=100", valid + "\nFAIL inputLatency timeout",
                    valid + "\n" + valid, valid.replace("N=100", "N=100.5"),
                    valid.replace("Ms=10", "Ms=-1"), valid.replace("Ms=50", "Ms=15"),
                    valid.replace("undoVisibleN=100", "undoVisibleN=99"),
                    valid.replace("editVisibleN=100", ""), valid + " editVisibleN=100",
                    valid.replace("undoVisibleP95Ms=20", "undoVisibleP95Ms=nan"),
                    valid.replace("editVisibleP95Ms=20 editVisibleMaxMs=50",
                                  "editVisibleP95Ms=301 editVisibleMaxMs=400"),
                    valid.replace("undoVisibleP95Ms=20 undoVisibleMaxMs=50",
                                  "undoVisibleP95Ms=501 undoVisibleMaxMs=510"),
                    valid.replace("Ms=20", "Ms=31")):
            with self.subTest(report=bad):
                self.check_report("check-ipad-perf.py", bad, 1)

    def test_duration(self):
        for duration, expected in (("1780", 1), ("1799.99", 1), ("1800", 0)):
            self.check_report("check-ipad-soak.py",
                              f"PASS soak seconds={duration} autoSaveUnder5=1 undo30=1 redo30=1",
                              expected, "PASS soak ", "1800")

    def test_mixed_soak(self):
        valid = (
            "PASS mixedSoak seconds=1800 clock=uptime maxGroup=7 autoSaveUnder5=1 "
            "commandMs=10 rebuildMs=5 snapshotMs=1 sceneMs=1 uploadMs=2 arrayMs=80 "
            "editorMs=350 editorFeedbackMs=100 feedbackMs=45 feedbackN=10 maxMainGapMs=35 "
            "historyBaselineSteps=2 historyBaselineBytes=80 historyEndSteps=50 historyEndBytes=200 "
            "peakSteps=50 peakBytes=220 thermalPeak=1 recoveryMs=170 slotSeconds=1,1,1,1,1,1,1,7,1,1,1,1 "
            "undo30=1 redo30=1 footprintPlateauOk=1 residentBaselineMB=100 "
            "residentPeakMB=120 residentEndMB=110 physFootprintBaselineMB=30 "
            "physFootprintPeakMB=50 physFootprintEndMB=40 maxAutoSaveSeconds=4.9 "
            "maxAutoSaveWriteSeconds=1 maxCommitToSaveStartSeconds=3.9 expectedRejects=3 "
            "lifecycleNotifications=4 reopens=1 exportReadbacks=1 checkpoints=1 recoveryChecks=1 edits=10")
        for report, expected in ((valid, 0), (valid.replace("clock=uptime", ""), 1),
                                 (valid.replace("1800", "1799"), 1),
                                 (valid.replace("4.9", "5.121"), 1),
                                 (valid.replace("peakBytes=220", "peakBytes=134217729"), 1),
                                 (valid.replace("peakBytes=220", "peakBytes=199"), 1),
                                 (valid.replace("peakSteps=50", "peakSteps=51"), 1),
                                 (valid.replace("historyEndSteps=50", "historyEndSteps=51"), 1),
                                 (valid.replace("feedbackMs=45", "feedbackMs=201"), 1),
                                 (valid.replace("editorFeedbackMs=100", "editorFeedbackMs=201"), 1),
                                 (valid.replace("maxMainGapMs=35", "maxMainGapMs=1001"), 1),
                                 (valid.replace("rebuildMs=5", "rebuildMs=nan"), 1),
                                 (valid.replace("maxGroup=7", "maxGroup=6"), 1),
                                 (valid.replace("undo30=1", "undo30=0"), 1)):
            with self.subTest(report=report):
                self.check_report("check-ipad-soak.py", report, expected, "PASS mixedSoak ", "1800")

    def test_file_catalogs(self):
        ipad = ROOT / "apps/ipad"
        swift = (ipad / "Rad3D/Projects/FileText.swift").read_text().split("enum FileIssue")[0]
        keys = {"file." + key for key in re.findall(r"^    case (\w+)$", swift, re.M)}
        self.assertIn("file.menu", keys)
        for name in ("Files", "InfoPlist"):
            catalog = json.loads((ipad / f"Resources/{name}.xcstrings").read_text())
            self.assertEqual(catalog["sourceLanguage"], "en")
            if name == "Files":
                self.assertEqual(set(catalog["strings"]), keys)
            else:
                self.assertTrue({"STEP model", "Rad3D project"} <= set(catalog["strings"]))
            for key, item in catalog["strings"].items():
                formats = []
                for language in ("en", "zh-Hans"):
                    unit = item["localizations"][language]["stringUnit"]
                    self.assertEqual(unit["state"], "translated", key)
                    self.assertTrue(unit["value"].strip(), key)
                    formats.append(re.findall(r"%[@a-zA-Z]", unit["value"]))
                self.assertEqual(*formats, key)

    def test_release_identity(self):
        identity = runpy.run_path(str(ROOT / "scripts/check-ipad-beta.py"))["release_identity"]
        default = identity()
        config = json.loads((ROOT / "apps/ipad/release.json").read_text())
        self.assertEqual(default["CFBundleShortVersionString"], config["version"])
        self.assertEqual(default["CFBundleVersion"], config["build"])
        self.assertEqual(default["Rad3DSourceRevision"], subprocess.check_output(
            ["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip())
        for number in ("1", "2", "9999"):
            self.assertEqual(identity(number)["CFBundleVersion"], number)
        for bad in ("0", "001", "1.1", "-1", "10000", "", "1 ", "１"):
            with self.subTest(build=bad), self.assertRaises(ValueError):
                identity(bad)

    def test_metadata_and_fixtures(self):
        checker = ROOT / "scripts/check-ipad-beta.py"
        info = runpy.run_path(str(checker))["release_identity"]("2")
        def failures():
            (self.root / "Info.plist").write_bytes(plistlib.dumps(info))
            result = subprocess.run([sys.executable, checker, self.root, "--expected-build", "2"],
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 1)  # No real executable in this fixture.
            return result.stderr
        for key in tuple(info):
            with self.subTest(key=key):
                self.assertNotIn(key + " =", failures())
                original = info[key]
                info[key] = "stale"
                self.assertIn(key + " =", failures())
                info[key] = original
        info["DeviceUDID"] = "synthetic"
        self.assertIn("device identity field", failures())
        del info["DeviceUDID"]
        for name in ("renamed.step", "device.log", "test.xcresult", "symbols.dSYM", "capture.bin"):
            item = self.root / name
            if item.suffix in (".xcresult", ".dSYM"):
                item.mkdir()
                self.assertIn("unexpected directory", failures())
                item.rmdir()
            else:
                item.touch()
                self.assertIn("unexpected file", failures())
                item.unlink()
        folder = self.root / "nested"
        folder.mkdir()
        for name in ("inch-plate.step", "inch-pair.step", "sketch-drag-v1.json", "user.rad3d"):
            (folder / name).touch()
            self.assertIn("nested/" + name, failures())

    def test_bundle(self):
        (self.root / "Info.plist").write_bytes(plistlib.dumps({}))
        (self.root / "sample.rad3d").mkdir()
        result = subprocess.run([sys.executable, ROOT / "scripts/check-ipad-beta.py",
                                 self.root, "--require-release-signature"],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 1)
        for message in ("invalid CFBundleExecutable", "bundled .rad3d", "requires a codesign signature"):
            self.assertIn(message, result.stderr)


if __name__ == "__main__":
    unittest.main()
