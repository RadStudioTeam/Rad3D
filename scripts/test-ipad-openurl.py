#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
"""Send real simulator file URLs to a running Rad3D test session.

Usage: python3 scripts/test-ipad-openurl.py DEVICE generated.rad3d
Requires the simulator build and the synthetic plate from test-ipad.sh.
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
from typing import Optional
import uuid
import zipfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("device")
    parser.add_argument("project", type=Path)
    parser.add_argument("--language", choices=["en", "zh-Hans"], default="en")
    parser.add_argument("--step-extension", choices=["step", "STP"], default="STP")
    args = parser.parse_args()
    bundle = "org.rad3d.ipad"
    run = str(uuid.uuid4()).upper()
    out = Path("build/ipad-openurl") / run
    out.mkdir(parents=True)
    sources = [args.project, Path("docs/examples/inch-plate.step")]

    def sim(action, *params, **kwargs):
        options = ["--terminate-running-process"] if action == "launch" else []
        cmd = ["xcrun", "simctl", action, *options, args.device, *params]
        result = subprocess.run(cmd, capture_output=True, text=True, timeout=90, **kwargs)
        if result.returncode:
            raise RuntimeError(f"simctl {action} failed: {result.stderr.replace(args.device, '<device>')}")
        return result.stdout.strip()

    container = Path(sim("get_app_container", bundle, "data"))
    if not container.is_absolute() or not (container / "tmp").is_dir():
        raise RuntimeError("No app container")
    projects = container / "Library/Application Support/Projects/.tests" / run
    files_catalog = json.loads(
        (Path(__file__).resolve().parents[1] / "apps/ipad/Resources/Files.xcstrings")
        .read_text(encoding="utf-8")
    )["strings"]

    def localized_file_text(key: str) -> str:
        return files_catalog[key]["localizations"][args.language]["stringUnit"]["value"]

    def expected_project_bodies(path: Path) -> Optional[int]:
        try:
            with zipfile.ZipFile(path) as archive:
                return sum(
                    name.startswith("bodies/") and name.endswith(".brep")
                    for name in archive.namelist()
                )
        except zipfile.BadZipFile:
            return None

    def read_workspace_state() -> dict[str, str]:
        state_path = container / "tmp" / f"document-host-{run}.txt"
        if not state_path.is_file():
            return {}
        result = {}
        for line in state_path.read_text(encoding="utf-8").splitlines():
            if "=" in line:
                key, value = line.split("=", 1)
                result[key] = value
        return result

    def wait_for(predicate, name):
        for _ in range(180):
            if predicate():
                return
            time.sleep(0.25)
        sim("io", "screenshot", out / "timeout.png")
        raise RuntimeError(f"Missing {name}. See {out}/timeout.png")

    # --verify-* isolates Projects only. No injected file URL or direct import call.
    sim("launch", bundle, "--verify-document-host",
        "-AppleLanguages", f"({args.language})", env=dict(os.environ, SIMCTL_CHILD_RAD3D_RUN_ID=run))
    wait_for(projects.is_dir, "test library")
    with tempfile.TemporaryDirectory(dir=container / "tmp") as temp:
        for source, filename in zip(sources, ("Sample.rad3d", f"Sample.{args.step_extension}")):
            target = Path(temp) / filename
            shutil.copyfile(source, target)
            # Put Rad3D in the background, then open the file URL through the
            # system so the foreground transition and queued open are exercised.
            sim("launch", "com.apple.Preferences")
            time.sleep(1.0)
            def delivered() -> bool:
                if target.suffix == ".rad3d":
                    return (projects / filename).is_file()
                return any((projects / ".recovery").glob("*.rad3d"))

            for attempt in range(3):
                try:
                    sim("openurl", target.as_uri())
                    break
                except RuntimeError:
                    # SpringBoard can time out while the simulator is busy even
                    # though the URL was handed off. Wait for evidence before
                    # sending the same request again.
                    for _ in range(20):
                        if delivered():
                            break
                        time.sleep(0.25)
                    if delivered():
                        break
                    if attempt == 2:
                        raise
                    sim("launch", "com.apple.Preferences")
                    time.sleep(1.0)
            if target.suffix == ".rad3d":
                wait_for((projects / filename).is_file, "local project copy")
                if (projects / filename).read_bytes() != source.read_bytes():
                    raise RuntimeError("Project copy changed")
                expected = {
                    "home": "0",
                    "title": Path(filename).stem,
                    "file": filename,
                    "bodies": str(expected_project_bodies(source)),
                    "canUndo": "0",
                    "canRedo": "0",
                }
            else:
                wait_for(lambda: any((projects / ".recovery").glob("*.rad3d")), "STEP recovery")
                expected = {
                    "home": "0",
                    "title": localized_file_text("file.untitled"),
                    "file": "",
                    "bodies": "1",
                    "canUndo": "1",
                    "canRedo": "0",
                }
            state = {}
            for _ in range(120):
                state = read_workspace_state()
                if state and all(state.get(key) == value for key, value in expected.items()):
                    break
                time.sleep(0.25)
            else:
                raise RuntimeError(
                    f"Unexpected workspace state after {filename}: "
                    f"expected {expected}, got {state}"
                )
            if target.read_bytes() != source.read_bytes():
                raise RuntimeError("Source changed")
            time.sleep(1)
            state = read_workspace_state()
            if not all(state.get(key) == value for key, value in expected.items()):
                raise RuntimeError(
                    f"Workspace state changed after {filename}: "
                    f"expected {expected}, got {state}"
                )
            sim("io", "screenshot", out / (filename + ".png"))
            print(
                f"PASS openurl {filename} sourceUnchanged=1 home=0 "
                f"title={state['title']} bodies={state['bodies']} "
                f"undo={state['canUndo']} redo={state['canRedo']}"
            )
    print(f"Simulator screenshots in {out}")


if __name__ == "__main__":
    main()
