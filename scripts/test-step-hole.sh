#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
# Run geometry.step_import first to create the fixtures in the host build tree.
set -euo pipefail
cd "$(dirname "$0")/.."
host=${1:-build/mac}
export RAD3D_REQUIRE_GMSH=1
unset EXPECT_Z_HOLE
for h in 8 6; do
    export EXPECT_VOLUME="$(python3 -c "import math; print($h*(4000-25*math.pi))")"
    export EXPECT_BBOX="0,0,0,80,50,$h"
    EXPECT_Z_HOLE=20,15,10 ./scripts/test-independent-step.sh "$host/hole-20-$h.step" "hole-correct-$h"
done
# The mirrored bore passes global checks. Require rejection for the right reason.
bad="$host/hole-60-6.step"
./scripts/test-independent-step.sh "$bad" hole-control
if output=$(EXPECT_Z_HOLE=20,15,10 ./scripts/test-independent-step.sh "$bad" hole-mirrored 2>&1); then
    echo "FAIL mirrored hole accepted" >&2
    exit 1
fi
if [[ "$output" != *"hole rim x,y,diameter,z="* ]]; then
    echo "$output" >&2
    exit 1
fi
echo "PASS stepHole thickness=6,8 mirroredRejected=1"
