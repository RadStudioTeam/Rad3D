// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
// Shared Pencil stroke recognition and live arc tracking.
//
// C++20 port of `PencilStroke.recognize` and `PencilArcTracker` (originally from
// apps/ipad/Rad3D/Editor/Modeling.swift; the Swift algorithm now delegates here). Only
// the C++ standard library is used: no UI, Foundation, OCCT, or platform types
// cross this boundary. Resampling, [1,2,1]/4 smoothing and least-squares circle
// fitting keep the original arithmetic; IPAD-012 tightens only the final line
// fallback against short-chord/backtracking jitter and ignores one isolated
// lift-off outlier sample.
#include <rad3d/recognition.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <new>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846264338327950288;
constexpr uint32_t kResampleCount = 49;

struct Point {
    double x = 0;
    double y = 0;
};

// Equivalent of Swift `PencilStroke.ArcFit`. `radius` and `angle` are derived
// from start/center, exactly like the Swift computed properties.
struct ArcFit {
    Point start;
    Point center;
    Point end;
    double sweep = 0;

    double radius() const { return std::hypot(start.x - center.x, start.y - center.y); }
    double angle() const { return std::atan2(start.y - center.y, start.x - center.x); }
};

// Platform-neutral result; `kind` uses the RAD_STROKE_* values.
struct Stroke {
    uint32_t kind = RAD_STROKE_NONE;
    Point start;
    Point center;
    Point end;
    double sweep = 0;
    double radius = 0;
};

Point pointOf(rad_uv p) { return {p.u, p.v}; }
rad_uv uvOf(Point p) { return {p.x, p.y}; }

Stroke lineStroke(Point start, Point end) {
    Stroke s;
    s.kind = RAD_STROKE_LINE;
    s.start = start;
    s.end = end;
    return s;
}

Stroke circleStroke(Point center, double radius) {
    Stroke s;
    s.kind = RAD_STROKE_CIRCLE;
    s.center = center;
    s.radius = radius;
    return s;
}

Stroke arcStroke(const ArcFit& fit) {
    Stroke s;
    s.kind = RAD_STROKE_ARC;
    s.start = fit.start;
    s.center = fit.center;
    s.end = fit.end;
    s.sweep = fit.sweep;
    s.radius = fit.radius();
    return s;
}

// Swift's `CGFloat.sign` for the nonzero sweep values produced by arc fits.
double signum(double value) { return value > 0 ? 1.0 : (value < 0 ? -1.0 : 0.0); }

void store(const Stroke& stroke, rad_stroke* out) {
    out->kind = stroke.kind;
    out->reserved = 0;
    out->start = uvOf(stroke.start);
    out->center = uvOf(stroke.center);
    out->end = uvOf(stroke.end);
    out->sweep = stroke.sweep;
    out->radius = stroke.radius;
}

// Mirrors Swift `PencilStroke.recognize` with tightened jitter boundaries
// (IPAD-012). Returns false for the Swift `nil` result; otherwise fills `out`.
// `raw` must be non-null with count >= 2.
bool recognize(const rad_uv* raw, uint32_t count, Stroke& out) {
    if (raw == nullptr || count < 2) return false;
    for (uint32_t i = 0; i < count; ++i) {
        if (!std::isfinite(raw[i].u) || !std::isfinite(raw[i].v)) return false;
    }

    // Resample by travelled distance so a pause or a slow corner has no extra
    // weight. Lengths and their sum are accumulated in input order.
    uint32_t effectiveCount = count;
    std::vector<double> lengths;
    lengths.reserve(count - 1);
    double total = 0;
    for (uint32_t i = 0; i + 1 < effectiveCount; ++i) {
        const double length = std::hypot(raw[i + 1].u - raw[i].u, raw[i + 1].v - raw[i].v);
        lengths.push_back(length);
        total += length;
    }
    if (!(total >= 9) || !std::isfinite(total)) return false;

    // Pen-up outlier guard ("抬笔不得用孤立尾点重新分类"): a single trailing
    // sample that leaps many times the local median step (for example a lift
    // event jumping back near pen-down or sideways) must not flip an already
    // established line/arc into nil, a short stub, or a different shape. Only
    // one trailing sample is ignored, and only when the remaining prefix is
    // itself a viable stroke (>= 8 samples, >= 9 mm travel).
    if (effectiveCount >= 8 && lengths.size() >= 2) {
        const double lastStep = lengths.back();
        std::vector<double> priorSteps;
        priorSteps.reserve(lengths.size() - 1);
        for (size_t i = 0; i + 1 < lengths.size(); ++i) {
            if (lengths[i] > 1e-3) priorSteps.push_back(lengths[i]);
        }
        if (priorSteps.size() >= 4) {
            std::sort(priorSteps.begin(), priorSteps.end());
            const double med = priorSteps[priorSteps.size() / 2];
            const double totalPrefix = total - lastStep;
            const double chordPrefix =
                std::hypot(raw[effectiveCount - 2].u - raw[0].u,
                           raw[effectiveCount - 2].v - raw[0].v);
            const double endFromStart =
                std::hypot(raw[effectiveCount - 1].u - raw[0].u,
                           raw[effectiveCount - 1].v - raw[0].v);
            const bool jumpBack = chordPrefix >= 9.0 &&
                                  endFromStart < chordPrefix * 0.5 &&
                                  lastStep > std::max(12.0, med * 8.0);
            const bool lateralSpike =
                lastStep > std::max(15.0, med * 10.0) &&
                totalPrefix > 0 && lastStep > totalPrefix * 0.35;
            if (totalPrefix >= 9.0 && lastStep > 12.0 && (jumpBack || lateralSpike)) {
                effectiveCount -= 1;
                lengths.pop_back();
                total = totalPrefix;
            }
        }
    }

    const Point a = pointOf(raw[0]);
    const Point b = pointOf(raw[effectiveCount - 1]);
    const uint32_t segmentCount = effectiveCount - 1;

    std::array<Point, kResampleCount> points{};
    uint32_t j = 0;
    double distance = 0;
    for (uint32_t i = 0; i < kResampleCount; ++i) {
        const double target = total * static_cast<double>(i) / 48.0;
        while (j + 1 < segmentCount && distance + lengths[j] < target) {
            distance += lengths[j];
            j += 1;
        }
        const double t = std::min(1.0, (target - distance) / std::max(0.00001, lengths[j]));
        const Point p = pointOf(raw[j]);
        const Point q = pointOf(raw[j + 1]);
        points[i] = {p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t};
    }

    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double chord = std::hypot(dx, dy);

    // Smooth the resampled path with two gentle [1,2,1]/4 passes. This
    // removes Pencil jitter without changing the pen-down / current-point
    // endpoints of the resulting two-point line.
    std::array<Point, kResampleCount> smoothed = points;
    for (int pass = 0; pass < 2; ++pass) {
        std::array<Point, kResampleCount> next = smoothed;
        for (uint32_t i = 1; i + 1 < kResampleCount; ++i) {
            next[i] = {(smoothed[i - 1].x + 2 * smoothed[i].x + smoothed[i + 1].x) / 4,
                       (smoothed[i - 1].y + 2 * smoothed[i].y + smoothed[i + 1].y) / 4};
        }
        smoothed = next;
    }

    // Measure visible bend from the chord and compare with the residual of a
    // least-squares circle. A real arc fits the circle much better than the
    // chord; a shaky but straight line does not.
    const double chordDenominator = std::max(1.0, chord);
    double maxDeviation = 0;
    double deviationSumSquares = 0;
    for (const Point& point : smoothed) {
        const double deviation =
            std::abs((point.x - a.x) * dy - (point.y - a.y) * dx) / chordDenominator;
        maxDeviation = std::max(maxDeviation, deviation);
        deviationSumSquares += deviation * deviation;
    }
    const double lineRMS = std::sqrt(deviationSumSquares / 49.0);
    const bool lineComparable = chord >= std::max(6.0, total * 0.20);
    if (lineComparable && maxDeviation <= std::max(3.0, chord * 0.035)) {
        out = lineStroke(a, b);
        return true;
    }

    // Least squares circle in centered coordinates, on the de-jittered path.
    // Only a coherent, low-residual fit is allowed to beat the line fallback;
    // everything else returns a line from start to end.
    double mx = 0;
    double my = 0;
    for (const Point& point : smoothed) {
        mx += point.x;
        my += point.y;
    }
    mx /= 49.0;
    my /= 49.0;
    double xx = 0;
    double yy = 0;
    double xy = 0;
    double xr = 0;
    double yr = 0;
    for (const Point& point : smoothed) {
        const double x = point.x - mx;
        const double y = point.y - my;
        const double r = x * x + y * y;
        xx += x * x;
        yy += y * y;
        xy += x * y;
        xr += x * r;
        yr += y * r;
    }
    const double det = 2 * (xx * yy - xy * xy);
    if (det > 0.001) {
        const Point c{mx + (xr * yy - yr * xy) / det, my + (yr * xx - xr * xy) / det};
        std::array<double, kResampleCount> radii{};
        double radiusSum = 0;
        for (uint32_t i = 0; i < kResampleCount; ++i) {
            radii[i] = std::hypot(smoothed[i].x - c.x, smoothed[i].y - c.y);
            radiusSum += radii[i];
        }
        const double r = radiusSum / 49.0;
        double radiusSumSquares = 0;
        for (uint32_t i = 0; i < kResampleCount; ++i) {
            const double delta = radii[i] - r;
            radiusSumSquares += delta * delta;
        }
        const double circleRMS = std::sqrt(radiusSumSquares / 49.0);
        if (r >= 4) {
            std::array<double, kResampleCount> angles{};
            for (uint32_t i = 0; i < kResampleCount; ++i) {
                angles[i] = std::atan2(smoothed[i].y - c.y, smoothed[i].x - c.x);
            }
            double sweep = 0;
            double travel = 0;
            for (uint32_t i = 0; i + 1 < kResampleCount; ++i) {
                const double u = angles[i];
                const double v = angles[i + 1];
                const double step = std::atan2(std::sin(v - u), std::cos(v - u));
                sweep += step;
                travel += std::abs(step);
            }
            const bool coherent = std::abs(sweep) > travel * 0.78;
            const bool betterThanLine = !lineComparable || circleRMS <= lineRMS * 0.60;
            if (coherent && betterThanLine && std::abs(sweep) >= 5.55 &&
                std::abs(sweep) <= 6.9 && chord < std::max(12.0, r * 0.80) &&
                circleRMS <= std::max(3.5, r * 0.16)) {
                out = circleStroke(c, r);
                return true;
            }
            // Use visible bend rather than a large absolute sweep: a shallow
            // but clearly curved 30-degree arc should work, while a nearly
            // straight wobble above fails the bend test.
            if (coherent && betterThanLine && std::abs(sweep) >= 0.25 &&
                std::abs(sweep) < 5.85 && circleRMS <= std::max(2.5, r * 0.10)) {
                // Return all three points on the fitted circle, not raw
                // endpoints plus a fitted midpoint. Raw endpoints can be off
                // the circle by the fitting residual; three points that do
                // not share one circle would make the reconstructed arc bulge
                // in a visibly different place.
                const double startAngle = angles[0];
                const Point start{c.x + r * std::cos(startAngle),
                                  c.y + r * std::sin(startAngle)};
                const Point end{c.x + r * std::cos(startAngle + sweep),
                                c.y + r * std::sin(startAngle + sweep)};
                const ArcFit fit{start, c, end, sweep};
                out = arcStroke(fit);
                return true;
            }
        }
    }
    // Line is the default for the "直线 / 弧" tool only when the stroke still
    // looks like a straight segment. Strokes that failed the early straight
    // check and circle/arc fitting fall here; require a small perpendicular
    // deviation relative to the chord and reject travel dominated by
    // backtracking / in-place scribbling (total/chord > 1.6). Since total >= 9
    // above, total <= chord * 1.6 implies chord >= 5.625, so jitter with net
    // chord 3-4.9 mm (and up to 5.625 mm) can never produce a short stub line.
    if (chord >= 3.0 && maxDeviation <= std::max(1.2, chord * 0.18) &&
        total <= chord * 1.6) {
        out = lineStroke(a, b);
        return true;
    }
    return false;
}

// Mirrors the private storage of Swift `PencilArcTracker`.
struct TrackerState {
    bool hasNormal = false;
    Point normal;
    double sign = 1;

    bool hasPrevious = false;
    ArcFit previous;

    bool hasCandidate = false;
    ArcFit candidate;

    bool hasClosing = false;
    ArcFit closingReference;

    Stroke result; // kind NONE while Swift `result` is nil
};

// Mirrors Swift `PencilArcTracker.update`. `ink` may be null only when
// count < 2, in which case the previous result is kept untouched.
void updateTracker(TrackerState& t, const rad_uv* ink, uint32_t count, Point start, Point tip) {
    if (count < 2) return;
    const double dx = tip.x - start.x;
    const double dy = tip.y - start.y;
    const double chord = std::hypot(dx, dy);

    if (!t.hasNormal) {
        Stroke shape;
        if (!recognize(ink, count, shape) || shape.kind != RAD_STROKE_ARC) {
            t.hasCandidate = false;
            // Swift's `.line` and `nil` carry no endpoints. For the C ABI a
            // line result always spans the gesture's start and current tip;
            // a recognized circle keeps its fitted centre and radius.
            t.result = shape.kind == RAD_STROKE_LINE ? lineStroke(start, tip) : shape;
            return;
        }
        const ArcFit fit{shape.start, shape.center, shape.end, shape.sweep};
        const double bend = fit.radius() * (1 - std::cos(fit.sweep / 2));
        t.result = lineStroke(start, tip);
        // A single kink can fit a circle. Require visible bow across the
        // stroke and continued travel in the same turn before locking.
        if (!(bend >= std::max(8.0, chord * 0.065)) || !(std::abs(fit.sweep) >= 0.52)) {
            t.hasCandidate = false;
            return;
        }
        if (!t.hasCandidate) {
            t.candidate = fit;
            t.hasCandidate = true;
            return;
        }
        const ArcFit old = t.candidate;
        if (signum(old.sweep) != signum(fit.sweep)) {
            t.candidate = fit;
            t.hasCandidate = true;
            return;
        }
        const double advance = std::hypot(fit.end.x - old.end.x, fit.end.y - old.end.y);
        if (!(advance >= std::min(12.0, std::max(6.0, old.radius() * 0.09)))) return;
        if (!(std::abs(fit.sweep) >= std::abs(old.sweep) - 0.05) ||
            !(std::abs(fit.radius() - old.radius()) <= old.radius() * 0.4)) {
            t.candidate = fit;
            t.hasCandidate = true;
            return;
        }
        t.sign = fit.sweep < 0 ? -1.0 : 1.0;
        const double angle = fit.angle();
        t.normal = {-std::cos(angle), -std::sin(angle)};
        t.hasNormal = true;
    }

    const Point n = t.normal;
    const double inward = dx * n.x + dy * n.y;
    const double forward = t.sign * (dx * n.y - dy * n.x);
    // The tangent solution becomes ill-conditioned near a full turn. Keep the
    // last stable radius and solve the chord bisector instead.
    if (t.hasPrevious && std::abs(t.previous.sweep) > 4.7 && !t.hasClosing) {
        t.closingReference = t.previous;
        t.hasClosing = true;
    }
    if (t.hasClosing) {
        const ArcFit ref = t.closingReference;
        const double r = ref.radius();
        if (chord < std::min(14.0, std::max(5.0, r * 0.18))) {
            t.result = circleStroke(ref.center, r);
            return;
        }
        if (chord < r * 0.85 && forward < 0) {
            const double h = std::sqrt(r * r - chord * chord / 4) * t.sign / chord;
            const Point center{start.x + dx / 2 + dy * h, start.y + dy / 2 - dx * h};
            const double sweep = t.sign * (2 * kPi - 2 * std::asin(chord / (2 * r)));
            const ArcFit arc{start, center, tip, sweep};
            t.result = arcStroke(arc);
            return;
        }
        t.hasClosing = false;
    }
    if (!(chord > 3) || !(inward > 0.001)) {
        t.result = chord > 3 ? lineStroke(start, tip) : Stroke{};
        return;
    }
    const double sweep = t.sign * 2 * std::atan2(inward, forward);
    const double radius = chord * chord / (2 * inward);
    if (!(std::abs(sweep) > 0.06) || !(radius >= 2) || !std::isfinite(radius)) {
        t.result = lineStroke(start, tip);
        return;
    }
    const Point center{start.x + radius * n.x, start.y + radius * n.y};
    const ArcFit arc{start, center, tip, sweep};
    t.hasPrevious = true;
    t.previous = arc;
    t.result = arcStroke(arc);
}

} // namespace

struct rad_arc_tracker {
    TrackerState state;
};

extern "C" int rad_recognize_stroke_v1(const rad_uv* raw, uint32_t count, rad_stroke* out) {
    if (out == nullptr) return -1;
    if (raw == nullptr && count != 0) return -1;
    try {
        Stroke stroke;
        if (raw == nullptr || count < 2 || !recognize(raw, count, stroke)) {
            store(Stroke{}, out);
            return 0;
        }
        store(stroke, out);
        return 1;
    } catch (...) {
        // Recognition allocates its sample buffers; an allocation failure is a
        // rejected stroke, never an exception across the C ABI. *out stays as
        // it was, matching the documented -1 argument-failure behavior.
        return -1;
    }
}

extern "C" rad_arc_tracker* rad_arc_tracker_create_v1(void) {
    try {
        return new (std::nothrow) rad_arc_tracker{};
    } catch (...) {
        return nullptr;
    }
}

extern "C" void rad_arc_tracker_destroy_v1(rad_arc_tracker* tracker) {
    try { delete tracker; } catch (...) {}
}

extern "C" int rad_arc_tracker_update_v1(rad_arc_tracker* tracker, const rad_uv* ink,
                                         uint32_t count, rad_uv start, rad_uv tip,
                                         rad_stroke* out) {
    if (tracker == nullptr || out == nullptr) return -1;
    if (ink == nullptr && count > 0) return -1;
    try {
        // Work on a copy so allocation failure during recognition cannot leave
        // the tracker half-updated; publish both state and result on success.
        TrackerState next = tracker->state;
        updateTracker(next, ink, count, pointOf(start), pointOf(tip));
        rad_stroke result{};
        store(next.result, &result);
        *out = result;
        tracker->state = next;
        return 1;
    } catch (...) {
        return -1;
    }
}
