#!/usr/bin/env python3
"""Send real simulator file URLs to a running Rad3D test session.

Usage: python3 scripts/test-ipad-openurl.py DEVICE generated.rad3d
Requires the simulator build and the synthetic plate from test-ipad.sh.
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
import uuid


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
            sim("openurl", target.as_uri())
            if target.suffix == ".rad3d":
                wait_for((projects / filename).is_file, "local project copy")
                if (projects / filename).read_bytes() != source.read_bytes():
                    raise RuntimeError("Project copy changed")
            else:
                wait_for(lambda: any((projects / ".recovery").glob("*.rad3d")), "STEP recovery")
            if target.read_bytes() != source.read_bytes():
                raise RuntimeError("Source changed")
            time.sleep(1)
            sim("io", "screenshot", out / (filename + ".png"))
            print(f"PASS openurl {filename} sourceUnchanged=1")
    print(f"Simulator screenshots in {out}")


if __name__ == "__main__":
    main()
