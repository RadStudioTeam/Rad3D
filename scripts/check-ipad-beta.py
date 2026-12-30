#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
"""Validate a built iPad device Release bundle without deploying it.

Usage:
  check-ipad-beta.py [RAD3D.app] [--allow-development-signing | --require-release-signature]

Default policy allows a local unsigned Release build (reports signing=unchecked)
and rejects development/ad-hoc provisioning (get-task-allow=true or
ProvisionedDevices in embedded.mobileprovision, or codesign get-task-allow=true).
"""
import argparse
import os
import json
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys

FIXTURE_FILES = ("sketch-drag-v1.json", "inch-plate.step", "inch-pair.step")

# Forbidden binary markers. Evidence in apps/ipad sources:
# - "--verify-": all 16 self-check flags (Rad3DApp.swift:163-175, 7994-8070 and
#   Viewport.swift) live under `#if targetEnvironment(simulator) || RAD3D_DEVICE_TEST`
#   and must be absent from device Release binaries (no `--verify` test hooks).
# - "RAD3D_*": run/test environment knobs read by those probes (RAD3D_RUN_ID,
#   RAD3D_SOAK_SECONDS, RAD3D_FRAME_SECONDS, RAD3D_INTEROP_*).
# - "--legacy-sketch-": SketchModel.swift:1809-1810 contains unguarded
#   `--legacy-sketch-drag` / `--legacy-sketch-hit` fallback switches that must be
#   compile-gated before release.
# - "--show-*" and remaining debug args: `--show-constraints`, `--show-sketch*`,
#   `--show-edge*`, `--show-model*`, `--show-primitives`, `--show-pattern*`,
#   `--show-lifted*`, `--show-hidden*`, `--show-inspector*`, `--show-plane*`,
#   `--show-rotated*`, `--show-selected*`, `--show-slot*`, `--show-workspace`,
#   `--show-cylinder`, `--show-free`, and every other `--show-*` screenshot hook
#   in Rad3DApp.swift / SketchModel.swift / WorkspaceControls.swift / Viewport.swift.
#   Prefixes like `b"--show-"` and `b"--verify-"` cannot collide with normal
#   product prose, unlike bare `b"--"`.
FORBIDDEN_BINARY_MARKERS = (
    b"--verify-",
    b"RAD3D_RUN_ID",
    b"RAD3D_SOAK_SECONDS",
    b"RAD3D_FRAME_SECONDS",
    b"RAD3D_INTEROP_",
    b"--legacy-sketch-",
    b"--show-",
    b"--activate-",
    b"--moved-length",
    # Explicit audit markers kept verbatim so every named flag is accounted for:
    b"--show-constraints",
    b"--show-sketch",
    b"--show-edge",
    b"--show-model",
    b"--show-primitives",
    b"--show-pattern",
    b"--show-lifted",
    b"--show-hidden",
    b"--show-inspector",
    b"--show-plane",
    b"--show-rotated",
    b"--show-selected",
    b"--show-slot",
    b"--show-workspace",
    b"--show-cylinder",
    b"--show-free",
    b"--legacy-sketch-drag",
    b"--legacy-sketch-hit",
    # Bundled test fixture file names:
    b"sketch-drag-v1.json",
    b"inch-plate.step",
    b"inch-pair.step",
)

REQUIRED_LICENSE_BINARY_MARKERS = (
    b"github.com/RadStudioTeam/Rad3D",
    b"Open CASCADE Technology",
    b"GNU LESSER GENERAL PUBLIC LICENSE",
    b"THL A29 Limited",
)


def parse_args(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", nargs="?",
                        default="build/iphoneos/apps/ipad/Release-iphoneos/Rad3D.app",
                        help="Path to Rad3D.app")
    parser.add_argument("--expected-build", default=os.environ.get("RAD3D_IPAD_BUILD_NUMBER"),
                        help="Expected positive integer build (otherwise use apps/ipad/release.json)")
    parser.add_argument("--require-clean-source", action="store_true",
                        help="Require an unchanged checkout at configure and validation time")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--allow-development-signing", action="store_true",
                       help="Allow get-task-allow=true or ProvisionedDevices profiles")
    group.add_argument("--require-release-signature", action="store_true",
                       help="Require valid codesign signature and get-task-allow=false")
    return parser.parse_args(argv)


def extract_plist_bytes(raw):
    start = raw.find(b"<plist")
    end = raw.find(b"</plist>", start) if start >= 0 else -1
    if start < 0 or end < 0:
        return None
    try:
        value = plistlib.loads(raw[start:end + len(b"</plist>")])
        return value if isinstance(value, dict) else None
    except Exception:
        return None


def load_profile(path):
    # Mobileprovision files are CMS-wrapped plists; decode with `security` when
    # available, otherwise fall back to the embedded XML plist payload.
    security = shutil.which("security")
    if security:
        result = subprocess.run([security, "cms", "-D", "-i", str(path)],
                                capture_output=True, check=False)
        if result.returncode == 0:
            value = extract_plist_bytes(result.stdout)
            if value is not None:
                return value, None
    raw = path.read_bytes()
    value = extract_plist_bytes(raw)
    if value is None:
        try:
            value = plistlib.loads(raw)
        except Exception:
            value = None
    if isinstance(value, dict):
        return value, None
    return None, "embedded.mobileprovision could not be decoded as a plist"


def codesign_entitlements(codesign, app):
    # Recent macOS codesign prints a [Dict]/[Bool] text format by default for
    # `--entitlements -`; `--xml` requests the stable XML plist form.
    for extra in (["--xml", "--entitlements", "-"], ["--entitlements", ":-"]):
        result = subprocess.run([codesign, "-d", *extra, str(app)],
                                capture_output=True, check=False)
        blob = result.stdout + b"\n" + result.stderr
        value = extract_plist_bytes(blob)
        if value is not None:
            return value
    result = subprocess.run([codesign, "-d", "--entitlements", "-", str(app)],
                            capture_output=True, check=False)
    blob = result.stdout + b"\n" + result.stderr
    if re.search(rb"<key>get-task-allow</key>\s*<true\s*/>", blob) or re.search(
            rb"\[Key\]\s*get-task-allow\s*\[Value\]\s*\[Bool\]\s*true", blob):
        return {"get-task-allow": True}
    if re.search(rb"<key>get-task-allow</key>\s*<false\s*/>", blob) or re.search(
            rb"\[Key\]\s*get-task-allow\s*\[Value\]\s*\[Bool\]\s*false", blob):
        return {"get-task-allow": False}
    return {}


def check_documents(app, info, check):
    expected = {
        "org.rad3d.project": ("UTExportedTypeDeclarations", ["rad3d"]),
        "org.rad3d.step": ("UTImportedTypeDeclarations", ["step", "stp"]),
    }
    def entries(key):
        items = info.get(key)
        if not isinstance(items, list) or not all(isinstance(item, dict) for item in items):
            check(False, f"missing or malformed {key}")
            return []
        return items

    declarations = entries("CFBundleDocumentTypes")
    check(len(declarations) == len(expected), "unexpected document handler count")
    check(info.get("LSSupportsOpeningDocumentsInPlace") is False, "external files must open as copies")
    for identifier, (key, extensions) in expected.items():
        matching = [item for item in entries(key) if item.get("UTTypeIdentifier") == identifier]
        tags = matching[0].get("UTTypeTagSpecification") if len(matching) == 1 else None
        check(isinstance(tags, dict) and tags.get("public.filename-extension") == extensions,
              f"invalid {key} for {identifier}")
        check(any(entry.get("LSItemContentTypes") == [identifier]
                  and entry.get("CFBundleTypeRole") == "Viewer" for entry in declarations),
              f"missing copy-only handler for {identifier}")

    resources = Path(__file__).resolve().parents[1] / "apps/ipad/Resources"
    for table in ("Files", "InfoPlist", "UI"):
        catalog = json.loads((resources / f"{table}.xcstrings").read_text())["strings"]
        for language in ("en", "zh-Hans"):
            path = app / f"{language}.lproj" / f"{table}.strings"
            try:
                compiled = plistlib.loads(path.read_bytes())
            except (OSError, plistlib.InvalidFileException):
                check(False, f"missing or invalid {path.name} ({language})")
                continue
            for key, item in catalog.items():
                value = item["localizations"][language]["stringUnit"]["value"]
                check(isinstance(compiled, dict) and compiled.get(key) == value,
                      f"missing or stale {key} in {path.name} ({language})")


def release_identity(build=None):
    root = Path(__file__).resolve().parents[1]
    config = json.loads((root / "apps/ipad/release.json").read_text(encoding="utf-8"))
    version = config["version"]
    if build is None:
        build = config["build"]
    if not isinstance(version, str) or not re.fullmatch(r"(?:0|[1-9][0-9]*)(?:[.](?:0|[1-9][0-9]*)){2}", version):
        raise ValueError("invalid iPad product version")
    if not isinstance(build, str) or not re.fullmatch(r"[1-9][0-9]{0,3}", build):
        raise ValueError("invalid iPad build number")
    if not (root / ".git").exists():
        raise ValueError("release verification requires a Git checkout")
    revision = subprocess.check_output(["git", "rev-parse", "--verify", "HEAD"], cwd=root,
                                       text=True).strip()
    inputs = json.loads(subprocess.check_output(
        [sys.executable, "-B", root / "scripts/workspace-fingerprint.py", "--json"], cwd=root))
    return {"CFBundleShortVersionString": version, "CFBundleVersion": build,
            "Rad3DInputFingerprint": inputs["sha256"], "Rad3DInputState": inputs["inputState"],
            "Rad3DSourceRevision": revision}


def main(argv=None):
    args = parse_args(argv)
    try:
        identity = release_identity(args.expected_build)
    except (KeyError, TypeError, ValueError, OSError, subprocess.CalledProcessError) as exc:
        print(f"FAIL release identity: {exc}", file=sys.stderr)
        return 1
    app = Path(args.app)
    errors = []

    def check(condition, message):
        if not condition:
            errors.append(message)

    if args.require_clean_source or args.require_release_signature:
        root = Path(__file__).resolve().parents[1]
        status = subprocess.run(["git", "status", "--porcelain", "--untracked-files=normal"],
                                cwd=root, capture_output=True)
        check(identity["Rad3DInputState"] == "clean" and not status.returncode and not status.stdout,
              "release verification requires a clean checkout")
    check(app.is_dir(), f".app bundle directory missing: {app}")
    info_path = app / "Info.plist"
    info = None
    if info_path.is_file():
        try:
            loaded = plistlib.loads(info_path.read_bytes())
            info = loaded if isinstance(loaded, dict) else None
        except Exception as exc:
            errors.append(f"Info.plist invalid: {exc}")
    check(info is not None, "missing or unreadable Info.plist")

    if info is not None:
        check_documents(app, info, check)
        for key, expected in {
            "CFBundleIdentifier": "org.rad3d.ipad",
            **identity,
            "MinimumOSVersion": "16.0",
            "CFBundleSupportedPlatforms": ["iPhoneOS"],
            "UIDeviceFamily": [2],
        }.items():
            check(info.get(key) == expected,
                  f"{key} = {info.get(key)!r}, expected {expected!r}")
        check(bool(info.get("CFBundleIcons~ipad")) and (app / "Assets.car").is_file(),
              "missing iPad icons (CFBundleIcons~ipad or Assets.car)")

    privacy_path = app / "PrivacyInfo.xcprivacy"
    check(privacy_path.is_file(), "missing PrivacyInfo.xcprivacy at bundle root")
    if privacy_path.is_file():
        try:
            privacy = plistlib.loads(privacy_path.read_bytes())
        except Exception as exc:
            privacy = None
            errors.append(f"PrivacyInfo.xcprivacy invalid: {exc}")
        if isinstance(privacy, dict):
            check(privacy.get("NSPrivacyTracking") is False
                  and not privacy.get("NSPrivacyTrackingDomains")
                  and privacy.get("NSPrivacyCollectedDataTypes") == [],
                  "privacy manifest tracking or data collection mismatch")
            api_types = privacy.get("NSPrivacyAccessedAPITypes") or []
            reasons = {}
            if isinstance(api_types, list):
                for item in api_types:
                    if isinstance(item, dict) and isinstance(item.get("NSPrivacyAccessedAPIType"), str):
                        item_reasons = item.get("NSPrivacyAccessedAPITypeReasons") or []
                        if isinstance(item_reasons, list):
                            reasons[item["NSPrivacyAccessedAPIType"]] = set(item_reasons)
            for category, required in (("UserDefaults", {"CA92.1"}),
                                       ("FileTimestamp", {"C617.1", "3B52.1"})):
                check(required <= reasons.get("NSPrivacyAccessedAPICategory" + category, set()),
                      f"privacy manifest missing {category} access reasons {sorted(required)}")
        else:
            errors.append("PrivacyInfo.xcprivacy root is not a dict")

    bundled_license = app / "LICENSE"
    check(bundled_license.is_file(), "missing LICENSE at bundle root")
    if bundled_license.is_file():
        try:
            license_text = bundled_license.read_text(encoding="utf-8")
        except (OSError, UnicodeError) as exc:
            errors.append(f"bundle LICENSE unreadable: {exc}")
            license_text = ""
        check("Mozilla Public License Version 2.0" in license_text
              and "Exhibit A" in license_text and "Mozilla Public License, v. 2.0" in license_text,
              "bundle LICENSE is empty or not the MPL-2.0 text")

    binary = None
    executable = info.get("CFBundleExecutable") if info else None
    if (not isinstance(executable, str) or not executable.strip()
            or "/" in executable or chr(0) in executable):
        errors.append("missing or invalid CFBundleExecutable")
    else:
        binary_path = (app / info["CFBundleExecutable"]).resolve()
        try:
            binary_path.relative_to(app.resolve())
            inside_bundle = True
        except ValueError:
            inside_bundle = False
        if inside_bundle and binary_path.is_file() and not (app / executable).is_symlink():
            binary = binary_path.read_bytes()
        else:
            errors.append(f"executable binary missing or outside bundle: {info['CFBundleExecutable']}")

    if binary is not None:
        seen = set()
        for marker in FORBIDDEN_BINARY_MARKERS:
            if marker in seen:
                continue
            seen.add(marker)
            check(marker not in binary, f"forbidden test/debug/fixture marker {marker!r} in binary")
        for marker in REQUIRED_LICENSE_BINARY_MARKERS:
            check(marker in binary, f"missing license text {marker!r} in binary")

    # Repository license sources must accompany the embedded license texts.
    script_repo_licenses = Path(__file__).resolve().parent.parent / "licenses"
    repo_licenses = script_repo_licenses if script_repo_licenses.is_dir() else Path("licenses")
    for name in ("THIRD_PARTY_NOTICES.md", "OCCT-LGPL-2.1.txt",
                 "OCCT_LGPL_EXCEPTION.txt", "rapidjson.txt"):
        license_file = repo_licenses / name
        check(license_file.is_file() and license_file.stat().st_size > 0,
              f"missing or empty license source {license_file}")
    root_license = Path(__file__).resolve().parent.parent / "LICENSE"
    check(root_license.is_file() and root_license.stat().st_size > 0,
          f"missing or empty repository MPL license source {root_license}")

    if info is not None:
        for key in info:
            check(not re.search(r"udid|deviceidentifier|deviceserial|provisioneddevices", key, re.I),
                  "unexpected device identity field in Info.plist")

    # Bundle payload hygiene: no test fixtures, .tests directories, or user projects.
    allowed_dirs = {"en.lproj", "zh-Hans.lproj", "_CodeSignature"}
    allowed_files = {"Info.plist", "PrivacyInfo.xcprivacy", "LICENSE", "Assets.car",
                     "PkgInfo", "Rad3D", "embedded.mobileprovision", "_CodeSignature/CodeResources"}
    forbidden_fixture_names = set(FIXTURE_FILES)
    if app.is_dir():
        for entry in sorted(app.rglob("*")):
            rel = entry.relative_to(app)
            name = rel.as_posix()
            if entry.is_symlink():
                errors.append("unexpected symbolic link in Release")
            elif entry.is_dir():
                check(name in allowed_dirs, "unexpected directory in Release")
            else:
                check(name in allowed_files or
                      re.fullmatch(r"(en|zh-Hans)[.]lproj/(Files|UI|InfoPlist)[.]strings", name) or
                      re.fullmatch(r"AppIcon[0-9]+x[0-9]+@[23]x(~ipad)?[.]png", name),
                      "unexpected file in Release")
            if ".tests" in rel.parts:
                errors.append(f"bundled .tests path is forbidden: {rel}")
                continue
            if entry.name in forbidden_fixture_names and entry.name != "Assets.car":
                errors.append(f"bundled test fixture file is forbidden: {rel}")
            if entry.suffix.lower() == ".rad3d":
                errors.append(f"bundled .rad3d user project file is forbidden: {rel}")

    # Signing / provisioning profile checks.
    codesign = shutil.which("codesign")
    has_cs_dir = (app / "_CodeSignature").is_dir()
    cs_signed = False
    if codesign:
        probe = subprocess.run([codesign, "-dv", str(app)], capture_output=True, check=False)
        cs_signed = probe.returncode == 0
        if (has_cs_dir or cs_signed) and args.require_release_signature:
            verify = subprocess.run([codesign, "--verify", "--strict", str(app)],
                                    capture_output=True, check=False)
            check(verify.returncode == 0,
                  f"codesign --verify --strict failed: {verify.stderr.decode('utf-8', 'replace').strip()}")
        elif has_cs_dir:
            verify = subprocess.run([codesign, "--verify", "--strict", str(app)],
                                    capture_output=True, check=False)
            check(verify.returncode == 0,
                  f"bundle has _CodeSignature but codesign verification failed: {verify.stderr.decode('utf-8', 'replace').strip()}")
    elif args.require_release_signature:
        errors.append("--require-release-signature needs macOS codesign")

    cs_ent = {}
    if cs_signed and codesign:
        cs_ent = codesign_entitlements(codesign, app)

    profile = None
    profile_path = app / "embedded.mobileprovision"
    if profile_path.exists():
        profile, profile_error = load_profile(profile_path)
        if profile_error:
            errors.append(profile_error)

    dev_reasons = []
    profile_ent = {}
    profile_get_task_allow = None
    if profile is not None:
        if isinstance(profile.get("Entitlements"), dict):
            profile_ent = profile["Entitlements"]
        if "get-task-allow" in profile_ent:
            profile_get_task_allow = profile_ent.get("get-task-allow")
        if profile_ent.get("get-task-allow") is True or profile.get("get-task-allow") is True:
            dev_reasons.append("provisioning profile get-task-allow=true")
        if "ProvisionedDevices" in profile:
            dev_reasons.append("provisioning profile contains ProvisionedDevices")
    cs_get_task_allow = cs_ent.get("get-task-allow")
    if cs_get_task_allow is True:
        dev_reasons.append("codesign entitlements get-task-allow=true")

    if args.require_release_signature:
        check(profile is not None and not profile.get("ProvisionsAllDevices"),
              "TestFlight requires an embedded non-enterprise distribution profile")
        app_id = cs_ent.get("application-identifier")
        check(isinstance(app_id, str) and app_id.endswith(".org.rad3d.ipad")
              and app_id == profile_ent.get("application-identifier"),
              "signature and profile must identify the same Rad3D app")
        check(cs_signed, "--require-release-signature requires a codesign signature")
        check(cs_ent.get("get-task-allow", False) is False and profile_get_task_allow is False,
              "release requires get-task-allow=false in profile and no debug entitlement")
        for reason in dev_reasons:
            check(False, f"release signature rejects development material: {reason}")
        signing_label = "release-verified"
    elif dev_reasons:
        if args.allow_development_signing:
            signing_label = "development-allowed"
            for reason in dev_reasons:
                print("WARN iPad Release development signing allowed by flag: " + reason, file=sys.stderr)
        else:
            for reason in dev_reasons:
                errors.append(f"development signing material ({reason}); pass --allow-development-signing to allow")
            signing_label = "development-rejected"
    elif profile is not None or cs_signed or has_cs_dir:
        signing_label = "signed-non-development"
    else:
        signing_label = "unchecked"

    if errors:
        for message in errors:
            print("FAIL iPad Release: " + message, file=sys.stderr)
        return 1

    short_version = info["CFBundleShortVersionString"] if info else "?"
    build_version = info["CFBundleVersion"] if info else "?"
    print(f"PASS iPad Release {short_version} build {build_version} revision={identity['Rad3DSourceRevision']} "
          f"inputs={identity['Rad3DInputFingerprint']} state={identity['Rad3DInputState']} "
          f"iPadOnly=1 minimumOS=16.0 "
          f"privacy=1 licenses=1 testFlagsAbsent=1 fixturesAbsent=1 documents=1 languages=2 signing={signing_label}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
