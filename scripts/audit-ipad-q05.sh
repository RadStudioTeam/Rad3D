#!/bin/bash
# Static Q05 audit for the iPad app: network APIs/frameworks, forced theme,
# left-hand/pencil-only toggles, and accessibility labels. This is NOT a
# runtime airplane-mode, VoiceOver, light-theme, or human usability test.
set -euo pipefail
cd "$(dirname "$0")/.."
network=$( (grep -RInE 'URLSession|URLRequest|NWConnection|CFSocket|WebSocket|http://|https://' \
    apps/ipad --include='*.swift' --include='*.mm' --include='*.h' --include='*.plist' 2>/dev/null || true) | wc -l | tr -d ' ')
framework=$( (grep -RInE 'Network\.framework|CFNetwork|NSAppTransportSecurity|NSLocalNetworkUsageDescription' \
    apps/ipad build/iphoneos/Rad3D.xcodeproj/project.pbxproj 2>/dev/null || true) | wc -l | tr -d ' ')
forced_dark=$( (grep -RIn 'preferredColorScheme(.dark)' apps/ipad/Rad3D/Rad3DApp.swift || true) | wc -l | tr -d ' ')
dark_scheme=$( (grep -RIn 'preferredColorScheme(' apps/ipad/Rad3D/Rad3DApp.swift || true) | wc -l | tr -d ' ')
light_toggle=$( (grep -RIn '浅色外观' apps/ipad/Rad3D/Rad3DApp.swift || true) | wc -l | tr -d ' ')
theme_pref=$( (grep -RIn 'appTheme' apps/ipad/Rad3D/Rad3DApp.swift || true) | wc -l | tr -d ' ')
labels=$( (grep -RIn 'accessibilityLabel' apps/ipad/Rad3D apps/ipad/Viewport || true) | wc -l | tr -d ' ')
left=$( (grep -RIn 'leftHand' apps/ipad/Rad3D/Rad3DApp.swift || true) | wc -l | tr -d ' ')
pencil_only=$( (grep -RIn 'pencilOnly' apps/ipad/Rad3D/Rad3DApp.swift || true) | wc -l | tr -d ' ')
echo "AUDIT q05 staticOnly=1 networkAPIs=$network networkFrameworkRefs=$framework"
echo "AUDIT q05 themeSchemeDeclarations=$dark_scheme forcedDark=$forced_dark lightThemeToggle=$light_toggle appThemeRefs=$theme_pref"
echo "AUDIT q05 leftHandRefs=$left pencilOnlyRefs=$pencil_only accessibilityLabelRefs=$labels"
echo "AUDIT q05 runtimeOfflineTest=0 voiceOverAudit=0 humanNoPen=0 humanLeftHand=0 humanTheme=0"
if [[ "$network" != 0 || "$framework" != 0 ]]; then
    echo "FAIL q05 static network references found" >&2
    exit 1
fi
if [[ "$forced_dark" != 0 ]]; then
    echo "GAP q05 forced dark theme (light theme not supported)"
fi
if [[ "$light_toggle" == 0 ]]; then
    echo "GAP q05 no light-theme toggle"
fi
echo "NOTE q05 static audit only; Q05 is not accepted by this script"
