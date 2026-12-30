// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
package org.rad3d.android;

final class SketchProjection {
    final float density, unitsPerMm, originX, originY;
    final boolean valid;

    SketchProjection(int width, int height, float density) {
        this.density = density;
        float w = width / density;
        float h = height / density;
        valid = w >= 1 && h >= 1;
        unitsPerMm = Math.max(1f, Math.min(10f,
                Math.min((w - 48f) / 34f, (h - 48f) / 22f)));
        originX = Math.max(24f, (w - 32f * unitsPerMm) / 2f);
        originY = (h + 20f * unitsPerMm) / 2f;
    }

    float screenX(double u) {
        return (float) ((originX + u * unitsPerMm) * density);
    }

    float screenY(double v) {
        return (float) ((originY - v * unitsPerMm) * density);
    }

    double logical(float pixel) { return pixel / density; }
}
