#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
# Static Q05 audit for the iPad app: network APIs/frameworks, forced theme,
# left-hand/pencil-only toggles, privacy manifest and accessibility labels.
# Uses only bash, python3 (stdlib) and POSIX grep, so it also runs on Linux CI.
# This is NOT a runtime airplane-mode, VoiceOver, light-theme, or human usability test.
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ ! -s licenses/THIRD_PARTY_NOTICES.md ]]; then
    echo "FAIL q05 missing licenses/THIRD_PARTY_NOTICES.md" >&2
    exit 1
fi
if [[ ! -s apps/ipad/Resources/PrivacyInfo.xcprivacy ]]; then
    echo "FAIL q05 missing apps/ipad/Resources/PrivacyInfo.xcprivacy" >&2
    exit 1
fi
# License documents contain literal URLs. Check every source for networking
# APIs and exempt only exact notice lines and the matching self-test literal.
network=$(python3 - <<'PYTHON'
from pathlib import Path
import re, sys
notice = Path("licenses/THIRD_PARTY_NOTICES.md").read_text(encoding="utf-8")
notice_lines = set(notice.splitlines())
hits = 0
for path in Path("apps/ipad").rglob("*"):
    if not path.is_file():
        continue
    if path.suffix not in {".swift", ".mm", ".h", ".plist", ".entitlements"}:
        continue
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        api = re.search(r"URLSession|URLRequest|NWConnection|CFSocket|WebSocket|NSURLConnection|NWListener|WKWebView", line)
        url = re.search(r"https?://", line)
        # The only permitted source-comment URL is the Exhibit A line.
        if n == 4 and line == "// https://mozilla.org/MPL/2.0/.":
            url = None
        # Standard XML plist DOCTYPE is an identifier string, not a network request.
        if line.strip() == '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">':
            url = None
        if path.name == "OpenSourceLicenses.swift" and line in notice_lines:
            url = None
        if path.name in {"Rad3DApp.swift", "ContentView+VerifyFlow.swift"} and re.fullmatch(r'\s*"https://codeload[.]github[.]com/Open-Cascade-SAS/OCCT/tar[.]gz/[a-f0-9]{40}",', line) and line.strip()[1:-2] in notice:
            url = None
        if api or url:
            print(f"{path}:{n}: network reference", file=sys.stderr)
            hits += 1
print(hits)
PYTHON
)
grep_paths=(apps/ipad)
for pbx in build/iphoneos/Rad3D.xcodeproj/project.pbxproj build/iphonesimulator/Rad3D.xcodeproj/project.pbxproj; do
    if [[ -f "$pbx" ]]; then grep_paths+=("$pbx"); fi
done
framework=$( (grep -RInIE 'Network\.framework|CFNetwork|NSAppTransportSecurity|NSLocalNetworkUsageDescription|NSBonjourServices|NSAllowsArbitraryLoads|NSAllowsLocalNetworking|com\.apple\.developer\.networking|com\.apple\.developer\.associated-domains|com\.apple\.developer\.networkextension|com\.apple\.developer\.multicast' "${grep_paths[@]}" 2>/dev/null || true) | wc -l | tr -d ' ')
forced_dark=$( (grep -RIn 'preferredColorScheme(.dark)' apps/ipad/Rad3D/App/Rad3DApp.swift || true) | wc -l | tr -d ' ')
dark_scheme=$( (grep -RIn 'preferredColorScheme(' apps/ipad/Rad3D/App/Rad3DApp.swift || true) | wc -l | tr -d ' ')
light_toggle=$( (grep -Fn '.tag(AppThemePreference.light.rawValue)' apps/ipad/Rad3D/App/Rad3DApp.swift || true) | wc -l | tr -d ' ')
theme_pref=$( (grep -RIn 'appTheme' apps/ipad/Rad3D/App/Rad3DApp.swift || true) | wc -l | tr -d ' ')
labels=$( (grep -RIn 'accessibilityLabel' apps/ipad/Rad3D apps/ipad/Viewport || true) | wc -l | tr -d ' ')
left=$( (grep -RIn 'leftHand' apps/ipad/Rad3D/App/Rad3DApp.swift || true) | wc -l | tr -d ' ')
pencil_only=$( (grep -RIn 'pencilOnly' apps/ipad/Rad3D/App/Rad3DApp.swift || true) | wc -l | tr -d ' ')
echo "AUDIT q05 staticOnly=1 networkAPIs=$network networkFrameworkRefs=$framework"
echo "AUDIT q05 themeSchemeDeclarations=$dark_scheme forcedDark=$forced_dark lightThemeToggle=$light_toggle appThemeRefs=$theme_pref"
echo "AUDIT q05 leftHandRefs=$left pencilOnlyRefs=$pencil_only accessibilityLabelRefs=$labels"
echo "AUDIT q05 runtimeOfflineTest=0 voiceOverAudit=0 humanNoPen=0 humanLeftHand=0 humanTheme=0"

if [[ "$network" != 0 || "$framework" != 0 ]]; then
    echo "FAIL q05 static network references found" >&2
    exit 1
fi
if [[ "$forced_dark" != 0 ]]; then
    echo "FAIL q05 forced dark theme prevents light appearance" >&2
    exit 1
fi
if [[ "$light_toggle" == 0 ]] ||
   ! grep -Fq '.tag(AppThemePreference.system.rawValue)' apps/ipad/Rad3D/App/Rad3DApp.swift ||
   ! grep -Fq '.tag(AppThemePreference.dark.rawValue)' apps/ipad/Rad3D/App/Rad3DApp.swift; then
    echo "FAIL q05 missing appearance options" >&2
    exit 1
fi
if grep -RIn 'overrideUserInterfaceStyle = .dark' apps/ipad/Rad3D apps/ipad/Viewport >/dev/null 2>&1; then
    echo "FAIL q05 sketch canvas still forces dark appearance" >&2
    exit 1
fi
if grep -RIn 'environment(\\.colorScheme,.dark)' apps/ipad/Rad3D >/dev/null 2>&1; then
    echo "FAIL q05 calculator still forces dark appearance" >&2
    exit 1
fi

python3 - <<'PYTHON'
from pathlib import Path
import plistlib

privacy_path = Path("apps/ipad/Resources/PrivacyInfo.xcprivacy")
try:
    privacy = plistlib.loads(privacy_path.read_bytes())
except Exception as exc:
    raise SystemExit(f"FAIL q05 PrivacyInfo.xcprivacy is not a valid plist: {exc}")
if not isinstance(privacy, dict):
    raise SystemExit("FAIL q05 PrivacyInfo.xcprivacy root must be a dict")
if privacy.get("NSPrivacyTracking") is not False or privacy.get("NSPrivacyTrackingDomains"):
    raise SystemExit("FAIL q05 privacy manifest must declare NSPrivacyTracking=false and no tracking domains")
if privacy.get("NSPrivacyCollectedDataTypes") != []:
    raise SystemExit("FAIL q05 privacy manifest must declare no collected data types")
reasons = {}
for item in privacy.get("NSPrivacyAccessedAPITypes") or []:
    if isinstance(item, dict):
        reasons[item.get("NSPrivacyAccessedAPIType")] = set(item.get("NSPrivacyAccessedAPITypeReasons") or [])
for category, required in (("UserDefaults", {"CA92.1"}), ("FileTimestamp", {"C617.1", "3B52.1"})):
    if not (required <= reasons.get("NSPrivacyAccessedAPICategory" + category, set())):
        raise SystemExit(f"FAIL q05 privacy manifest missing {category} access reasons")
cmake = Path("apps/ipad/CMakeLists.txt").read_text(encoding="utf-8")
if "PrivacyInfo.xcprivacy" not in cmake:
    raise SystemExit("FAIL q05 apps/ipad/CMakeLists.txt does not package PrivacyInfo.xcprivacy")
print("AUDIT q05 privacyPlistValid=1 privacyReasonsComplete=1 privacyPackagedInCMake=1")
PYTHON

echo "PASS q05 staticAudit=1 (static checks only)"
echo "NOTE q05 static audit only; cannot replace runtime airplane-mode/VoiceOver/human no-pen acceptance; Q05 is not accepted by this script"
