#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
# If a copy of the MPL was not distributed with this file, You can obtain one at
# https://mozilla.org/MPL/2.0/.
# Run geometry.transactions first to create the two plate exports.
set -euo pipefail
cd "$(dirname "$0")/.."
host=${1:-build/mac}
for h in 6 8; do
    ref="$host/transaction-output/tx-hole-$h"
    volume=$(python3 -c "import math; print($h*(4000-25*math.pi))")
    REQUIRE_GMSH=1 EXPECT_VOLUME="$volume" EXPECT_BBOX="0,0,0,80,50,$h" EXPECT_Z_HOLE=20,15,10 \
        bash scripts/test-independent-step.sh "$ref.step" "transaction-$h"
    python3 -B scripts/check-stl-mesh.py "$ref.stl" --tx-plate "$h" \
        --expect-size "80,50,$h" --size-tol 0.01 --expect-volume "$volume" --volume-rel-tol 0.001
done
