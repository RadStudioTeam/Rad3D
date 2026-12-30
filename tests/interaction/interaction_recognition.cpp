// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
// Host tests for the shared Pencil stroke recognition and live arc tracker.
//
// The cases mirror the Swift self-tests in
// apps/ipad/Rad3D/App/Rad3DApp.swift (the "shaky line", "stroke recognition",
// "arc geometry", and "tracking / adjusting radius / reverse drag / closing
// circle" checks) through the public C ABI only. No UI, OCCT, or Swift
// runtime is linked.
#include <rad3d/recognition.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;

rad_uv uv(double x, double y) { return {x, y}; }

[[noreturn]] void fail(const std::string& message) { throw std::runtime_error(message); }

void check(bool ok, const std::string& message) {
    if (!ok) fail(message);
}

// RAII wrapper for the opaque tracker handle.
class Tracker {
public:
    Tracker() : handle_(rad_arc_tracker_create_v1()) {
        if (handle_ == nullptr) fail("tracker allocation failed");
    }
    ~Tracker() { rad_arc_tracker_destroy_v1(handle_); }
    Tracker(const Tracker&) = delete;
    Tracker& operator=(const Tracker&) = delete;

    rad_stroke update(const std::vector<rad_uv>& ink, rad_uv start, rad_uv tip) {
        rad_stroke out{};
        const int status = rad_arc_tracker_update_v1(
            handle_, ink.empty() ? nullptr : ink.data(), static_cast<uint32_t>(ink.size()),
            start, tip, &out);
        check(status == 1, "tracker update returned " + std::to_string(status));
        return out;
    }

private:
    rad_arc_tracker* handle_;
};

struct Recognized {
    int status;
    rad_stroke stroke;
};

Recognized recognize(const std::vector<rad_uv>& raw) {
    rad_stroke stroke{};
    const int status = rad_recognize_stroke_v1(raw.empty() ? nullptr : raw.data(),
                                               static_cast<uint32_t>(raw.size()), &stroke);
    return {status, stroke};
}

void expectKind(const std::vector<rad_uv>& raw, uint32_t kind, const std::string& what) {
    const Recognized result = recognize(raw);
    check(result.status == 1 && result.stroke.kind == kind, what);
}

void expectNil(const std::vector<rad_uv>& raw, const std::string& what) {
    rad_stroke stroke{};
    stroke.kind = 0xDEADBEEFu; // must be replaced by RAD_STROKE_NONE
    const int status = rad_recognize_stroke_v1(raw.empty() ? nullptr : raw.data(),
                                               static_cast<uint32_t>(raw.size()), &stroke);
    check(status == 0 && stroke.kind == RAD_STROKE_NONE, what);
}

// --- Inputs from Rad3DApp.swift -------------------------------------------

std::vector<rad_uv> line() {
    std::vector<rad_uv> points;
    for (int i = 0; i <= 50; ++i) {
        points.push_back(uv(static_cast<double>(i) * 2, std::sin(static_cast<double>(i))));
    }
    return points;
}

// (0...80).map { a = i*angle/80; r = 40 + sin(7a); (r cos a, r sin a) }
std::vector<rad_uv> trace(double angle) {
    std::vector<rad_uv> points;
    for (int i = 0; i <= 80; ++i) {
        const double a = static_cast<double>(i) * angle / 80;
        const double r = 40 + std::sin(7 * a);
        points.push_back(uv(r * std::cos(a), r * std::sin(a)));
    }
    return points;
}

std::vector<rad_uv> arcTrace(double angle) {
    std::vector<rad_uv> points;
    for (int i = 0; i <= 80; ++i) {
        const double a = static_cast<double>(i) * angle / 80;
        points.push_back(uv(40 * std::cos(a), 40 * std::sin(a)));
    }
    return points;
}

std::vector<rad_uv> noisyArc() {
    std::vector<rad_uv> points;
    for (int i = 0; i <= 80; ++i) {
        const double a = static_cast<double>(i) * 1.2 / 80;
        const double radius = 40 + 1.5 * std::sin(static_cast<double>(i) * 2.7) +
                              1.2 * std::sin(static_cast<double>(i) * 4.1);
        points.push_back(uv(radius * std::cos(a) + 1.3 * std::sin(static_cast<double>(i) * 3.1),
                            radius * std::sin(a) + 1.3 * std::cos(static_cast<double>(i) * 2.3)));
    }
    return points;
}

// --- Swift self-test translations -----------------------------------------

void testShakyLines() {
    for (int mode = 0; mode <= 3; ++mode) {
        Tracker tracker;
        std::vector<rad_uv> path;
        rad_stroke last{};
        for (int i = 0; i <= 100; ++i) {
            const double x = static_cast<double>(i) * 2;
            double noise = 0;
            switch (mode) {
                case 0: noise = 3 * std::sin(x * 0.37); break;
                case 1: noise = 7 * std::exp(-std::pow((x - 40) / 8, 2)); break;
                case 2: noise = 6 * std::sin(x * kPi / 120); break;
                default: noise = i == 35 ? 12 : 0; break;
            }
            const rad_uv p = uv(x, x * 0.3 + noise);
            path.push_back(p);
            last = tracker.update(path, path[0], p);
            check(last.kind != RAD_STROKE_ARC,
                  "false arc mode " + std::to_string(mode) + " sample " + std::to_string(i));
        }
        check(last.kind == RAD_STROKE_LINE,
              "shaky line mode " + std::to_string(mode) + " did not end as line");
    }
    std::cout << "PASS shaky line modes through tracker\n";
}

void testRecognitionCases() {
    expectKind(line(), RAD_STROKE_LINE, "line should recognize as line");
    expectKind(arcTrace(0.6), RAD_STROKE_LINE, "arcTrace(0.6) should recognize as line");
    expectKind(trace(-2 * kPi), RAD_STROKE_CIRCLE, "trace(-2*pi) should recognize as circle");
    expectKind(arcTrace(1.2), RAD_STROKE_ARC, "arcTrace(1.2) should recognize as arc");
    expectKind(noisyArc(), RAD_STROKE_ARC, "noisyArc should recognize as arc");
    expectKind(trace(kPi), RAD_STROKE_ARC, "trace(pi) should recognize as arc");
    expectNil({uv(0, 0), uv(0, 0)}, "coincident two-point stroke should be nil");
    std::cout << "PASS recognition cases\n";
}

void testArcGeometry() {
    const std::vector<rad_uv> raw = arcTrace(1.2);
    const Recognized result = recognize(raw);
    check(result.status == 1 && result.stroke.kind == RAD_STROKE_ARC,
          "arcTrace(1.2) should be an arc for geometry checks");
    const rad_stroke& arc = result.stroke;

    const rad_uv expectedStart = uv(40, 0);
    const rad_uv expectedEnd = uv(40 * std::cos(1.2), 40 * std::sin(1.2));
    const rad_uv expectedThrough = uv(40 * std::cos(0.6), 40 * std::sin(0.6));

    // Same computation callers do from the ABI fields:
    // through = center + radius * (cos(angle + sweep/2), sin(...)).
    const double angle = std::atan2(arc.start.v - arc.center.v, arc.start.u - arc.center.u);
    const rad_uv through =
        uv(arc.center.u + arc.radius * std::cos(angle + arc.sweep / 2),
           arc.center.v + arc.radius * std::sin(angle + arc.sweep / 2));

    check(std::hypot(arc.start.u - expectedStart.u, arc.start.v - expectedStart.v) < 0.05,
          "fitted arc start is more than 0.05 from (40, 0)");
    check(std::hypot(arc.end.u - expectedEnd.u, arc.end.v - expectedEnd.v) < 0.05,
          "fitted arc end is more than 0.05 from the expected endpoint");
    check(std::hypot(through.u - expectedThrough.u, through.v - expectedThrough.v) < 0.05,
          "fitted arc through point is more than 0.05 from the expected midpoint");
    std::cout << "PASS arc fit geometry\n";
}

void testLiveTracker() {
    for (double direction : {-1.0, 1.0}) {
        const std::string dir = " direction=" + std::to_string(static_cast<int>(direction));
        Tracker tracker;
        std::vector<rad_uv> points;
        rad_stroke last{};
        for (int i = 0; i <= 72; ++i) {
            const double angle =
                direction * static_cast<double>(i) * kPi / 36;
            const rad_uv p = uv(90 * std::cos(angle), 90 * std::sin(angle));
            points.push_back(p);
            last = tracker.update(points, points[0], p);

            if (i == 18 || i == 36 || i == 54 || i == 68) {
                const std::string at = " at i=" + std::to_string(i) + dir;
                check(last.kind == RAD_STROKE_ARC, "tracking should be arc" + at);
                check(last.start.u == points[0].u && last.start.v == points[0].v,
                      "tracking start != points[0]" + at);
                check(last.end.u == p.u && last.end.v == p.v, "tracking end != p" + at);
                check(std::fabs(last.radius - 90) < 1, "tracking radius not 90" + at);
                check(std::fabs(last.sweep - angle) < 0.03, "tracking sweep != angle" + at);
            }

            if (i == 18) {
                // Swift's `var adjust = tracker` is a value copy at i == 18.
                // The C handle is not copyable, so rebuild the identical state
                // by replaying the same updates, then apply the same two drags.
                Tracker adjust;
                std::vector<rad_uv> replay;
                for (int k = 0; k <= i; ++k) {
                    replay.push_back(points[static_cast<std::size_t>(k)]);
                    (void)adjust.update(replay, points[0], points[static_cast<std::size_t>(k)]);
                }
                const std::string at = " at i=" + std::to_string(i) + dir;
                const rad_uv moved = uv(30, 60 * direction);
                std::vector<rad_uv> extended = points;
                extended.push_back(moved);
                const rad_stroke smaller = adjust.update(extended, points[0], moved);
                check(smaller.kind == RAD_STROKE_ARC, "adjusting radius should be arc" + at);
                check(smaller.end.u == moved.u && smaller.end.v == moved.v,
                      "adjusting radius end != moved" + at);
                check(std::fabs(smaller.radius - 60) < 1, "adjusting radius not 60" + at);

                const rad_uv back = uv(72, 30 * direction);
                std::vector<rad_uv> reversed = extended;
                reversed.push_back(back);
                const rad_stroke shorter = adjust.update(reversed, points[0], back);
                check(shorter.kind == RAD_STROKE_ARC, "reverse drag should be arc" + at);
                check(shorter.end.u == back.u && shorter.end.v == back.v,
                      "reverse drag end != back" + at);
                check(std::fabs(shorter.sweep) < std::fabs(smaller.sweep),
                      "reverse drag did not shorten the sweep" + at);
            }
        }
        check(last.kind == RAD_STROKE_CIRCLE, "closing circle not recognized" + dir);
    }
    std::cout << "PASS live arc tracker\n";
}

// C ABI contract checks that are not part of the Swift assertions.
void testApiContract() {
    const std::vector<rad_uv> straight = {uv(0, 0), uv(10, 0), uv(20, 0)};

    // recognize: invalid arguments leave *out untouched and return -1.
    rad_stroke untouched{};
    untouched.kind = 0xFFFFFFFFu;
    untouched.reserved = 0xFFFFFFFFu;
    untouched.sweep = -123;
    check(rad_recognize_stroke_v1(nullptr, 0, nullptr) == -1,
          "recognize with null out should return -1");
    check(rad_recognize_stroke_v1(nullptr, 2, &untouched) == -1,
          "recognize with null raw and count > 0 should return -1");
    check(rad_recognize_stroke_v1(straight.data(), 3, nullptr) == -1,
          "recognize with valid raw and null out should return -1");
    check(untouched.kind == 0xFFFFFFFFu && untouched.sweep == -123,
          "invalid recognize arguments must not modify out");

    // recognize: nil results (0) zero the output, including count < 2.
    check(rad_recognize_stroke_v1(nullptr, 0, &untouched) == 0 &&
              untouched.kind == RAD_STROKE_NONE,
          "null empty stroke should return 0 with NONE");
    check(untouched.reserved == 0 && untouched.start.u == 0 && untouched.start.v == 0 &&
              untouched.center.u == 0 && untouched.center.v == 0 && untouched.end.u == 0 &&
              untouched.end.v == 0 && untouched.sweep == 0 && untouched.radius == 0,
          "nil recognize result must zero all fields");
    check(rad_recognize_stroke_v1(straight.data(), 0, &untouched) == 0 &&
              untouched.kind == RAD_STROKE_NONE,
          "count == 0 should return 0 with NONE");
    check(rad_recognize_stroke_v1(straight.data(), 1, &untouched) == 0 &&
              untouched.kind == RAD_STROKE_NONE,
          "count == 1 should return 0 with NONE");

    // recognize: successful line uses raw first/last and zeroes unused fields.
    check(rad_recognize_stroke_v1(straight.data(), 3, &untouched) == 1 &&
              untouched.kind == RAD_STROKE_LINE,
          "straight stroke should recognize as line");
    check(untouched.start.u == 0 && untouched.start.v == 0 && untouched.end.u == 20 &&
              untouched.end.v == 0,
          "line start/end should be the raw first/last point");
    check(untouched.reserved == 0 && untouched.center.u == 0 && untouched.center.v == 0 &&
              untouched.sweep == 0 && untouched.radius == 0,
          "line center/sweep/radius/reserved should be zero");

    // tracker: invalid arguments and null-safe destroy.
    rad_arc_tracker_destroy_v1(nullptr);
    rad_arc_tracker* tracker = rad_arc_tracker_create_v1();
    check(tracker != nullptr, "tracker allocation failed");
    rad_stroke out{};
    out.kind = 0xFFFFFFFFu;
    check(rad_arc_tracker_update_v1(nullptr, straight.data(), 3, uv(0, 0), uv(20, 0),
                                    &out) == -1,
          "tracker update with null tracker should return -1");
    check(rad_arc_tracker_update_v1(tracker, straight.data(), 3, uv(0, 0), uv(20, 0),
                                    nullptr) == -1,
          "tracker update with null out should return -1");
    check(rad_arc_tracker_update_v1(tracker, nullptr, 3, uv(0, 0), uv(20, 0), &out) == -1,
          "tracker update with null ink and count > 0 should return -1");
    check(out.kind == 0xFFFFFFFFu, "invalid tracker arguments must not modify out");

    // A fresh tracker reports NONE, including for count < 2.
    check(rad_arc_tracker_update_v1(tracker, nullptr, 0, uv(0, 0), uv(20, 0), &out) == 1 &&
              out.kind == RAD_STROKE_NONE,
          "fresh tracker count == 0 should return 1 with NONE");
    check(rad_arc_tracker_update_v1(tracker, straight.data(), 1, uv(0, 0), uv(20, 0),
                                    &out) == 1 &&
              out.kind == RAD_STROKE_NONE,
          "fresh tracker count == 1 should return 1 with NONE");

    // The initial classifier returns .line here; tracker LINE results use the
    // start/tip passed to the update.
    check(rad_arc_tracker_update_v1(tracker, straight.data(), 3, uv(0, 0), uv(20, 0),
                                    &out) == 1 &&
              out.kind == RAD_STROKE_LINE,
          "straight stroke through tracker should initially be line");
    check(out.start.u == 0 && out.end.u == 20 && out.end.v == 0,
          "tracker line should use the supplied start/tip");

    // count < 2 is a no-op: the previous result is reported unchanged, even
    // if the caller supplies a different tip.
    const rad_stroke previous = out;
    rad_stroke preserved{};
    check(rad_arc_tracker_update_v1(tracker, nullptr, 0, uv(0, 0), uv(999, 999),
                                    &preserved) == 1,
          "tracker count == 0 should return 1");
    check(preserved.kind == previous.kind && preserved.start.u == previous.start.u &&
              preserved.start.v == previous.start.v && preserved.end.u == previous.end.u &&
              preserved.end.v == previous.end.v && preserved.sweep == previous.sweep &&
              preserved.radius == previous.radius && preserved.center.u == previous.center.u &&
              preserved.center.v == previous.center.v,
          "tracker count < 2 must preserve the previous result");
    check(rad_arc_tracker_update_v1(tracker, straight.data(), 1, uv(0, 0), uv(999, 999),
                                    &preserved) == 1 &&
              preserved.kind == previous.kind && preserved.end.u == previous.end.u &&
              preserved.end.v == previous.end.v,
          "tracker count == 1 must preserve the previous result");
    rad_arc_tracker_destroy_v1(tracker);

    // An initial full-circle classification is reported as a circle.
    rad_arc_tracker* circleTracker = rad_arc_tracker_create_v1();
    check(circleTracker != nullptr, "circle tracker allocation failed");
    const std::vector<rad_uv> circleInk = trace(-2 * kPi);
    rad_stroke circle{};
    check(rad_arc_tracker_update_v1(circleTracker, circleInk.data(),
                                    static_cast<uint32_t>(circleInk.size()), circleInk.front(),
                                    circleInk.back(), &circle) == 1 &&
              circle.kind == RAD_STROKE_CIRCLE,
          "initial full-circle classification through tracker should be a circle");
    check(circle.reserved == 0 && circle.start.u == 0 && circle.start.v == 0 &&
              circle.end.u == 0 && circle.end.v == 0 && circle.sweep == 0,
          "circle should zero start/end/sweep/reserved");
    check(std::fabs(circle.radius - 40) < 0.5 && std::fabs(circle.center.u) < 0.5 &&
              std::fabs(circle.center.v) < 0.5,
          "raised circle should be centred near the origin with radius 40");
    rad_arc_tracker_destroy_v1(circleTracker);

    std::cout << "PASS API contract\n";
}

// --- IPAD-012 anti-jitter and classification boundary regressions ----------

// Deterministic LCG so every run replays identical "random" hand jitter.
struct FixedRng {
    uint32_t state;
    double unit() {
        state = state * 1664525u + 1013904223u;
        return static_cast<double>(state >> 8) / 16777216.0;
    }
};

double travelLength(const std::vector<rad_uv>& pts) {
    double total = 0;
    for (std::size_t i = 1; i < pts.size(); ++i) {
        total += std::hypot(pts[i].u - pts[i - 1].u, pts[i].v - pts[i - 1].v);
    }
    return total;
}

rad_stroke trackerReplay(const std::vector<rad_uv>& pts) {
    Tracker tracker;
    rad_stroke last{};
    for (std::size_t i = 1; i < pts.size(); ++i) {
        last = tracker.update(std::vector<rad_uv>(pts.begin(), pts.begin() + i + 1),
                              pts.front(), pts[i]);
    }
    return last;
}

void expectZeroedNone(const rad_stroke& s, const std::string& what) {
    check(s.kind == RAD_STROKE_NONE && s.reserved == 0 && s.start.u == 0 &&
              s.start.v == 0 && s.center.u == 0 && s.center.v == 0 &&
              s.end.u == 0 && s.end.v == 0 && s.sweep == 0 && s.radius == 0,
          what);
}

// Slight hand-jitter straight line (mm) with sinusoidal + seeded random jitter
// and pause patterns (duplicate samples and nonuniform progress).
std::vector<rad_uv> jitteredLine(double length, double angle, double amplitude,
                                uint32_t seed, int sampleCount, bool pauseDuplicates,
                                bool endpointJitter) {
    FixedRng rng{seed};
    std::vector<rad_uv> pts;
    const double ca = std::cos(angle), sa = std::sin(angle);
    for (int i = 0; i <= sampleCount; ++i) {
        const double t = static_cast<double>(i) / sampleCount;
        // Nonuniform pen speed (slow-fast-slow variation) plus occasional pauses.
        double progress = t + 0.12 * std::sin(2 * kPi * t) / (2 * kPi) * 3.0;
        if (progress < 0) progress = 0;
        if (progress > 1) progress = 1;
        double lateral = 0;
        if (i != 0 && (endpointJitter || i != sampleCount)) {
            lateral = amplitude * 0.6 * std::sin(i * 0.83 + seed * 0.01) +
                      amplitude * 0.8 * (rng.unit() - 0.5);
        }
        const double along = progress * length;
        const double u = along * ca - lateral * sa;
        const double v = along * sa + lateral * ca;
        pts.push_back(uv(u, v));
        if (pauseDuplicates && (i == sampleCount / 3 || i == 2 * sampleCount / 3)) {
            pts.push_back(uv(u, v));  // sampling pause: repeated position
        }
    }
    return pts;
}

void testJitterStraightLines() {
    const double lengths[] = {30.0, 60.0, 120.0};
    const double angles[] = {0.0, 0.41, 1.5707963267948966, 2.35, -0.9, 4.1};
    int lineCases = 0;
    for (double length : lengths) {
        for (int ai = 0; ai < 6; ++ai) {
            const double angle = angles[ai];
            for (int level = 0; level < 3; ++level) {
                const double amplitude = 0.3 + level * 0.15;  // 0.3 .. 0.6 mm
                for (int style = 0; style < 2; ++style) {
                    const int samples = style == 0 ? 70 : 160;
                    auto raw = jitteredLine(length, angle, amplitude,
                                            7001u + static_cast<uint32_t>(lineCases * 13),
                                            samples, style == 1, style == 1);
                    const Recognized r = recognize(raw);
                    check(r.status == 1 && r.stroke.kind == RAD_STROKE_LINE,
                          "slightly jittered line must stay LINE L=" +
                              std::to_string(length));
                    check(std::hypot(r.stroke.start.u - raw.front().u,
                                     r.stroke.start.v - raw.front().v) < 1e-9,
                          "line start stays at pen-down sample");
                    // End stays close to the intended geometric end (allowing
                    // up to the endpoint jitter itself).
                    const double ex = length * std::cos(angle);
                    const double ey = length * std::sin(angle);
                    check(std::hypot(r.stroke.end.u - ex, r.stroke.end.v - ey) < 1.0,
                          "line end stays near intended endpoint");
                    check(r.stroke.radius == 0 && r.stroke.sweep == 0,
                          "LINE result zeroes fit fields");
                    if (lineCases % 7 == 0) {
                        const rad_stroke tracked = trackerReplay(raw);
                        check(tracked.kind == RAD_STROKE_LINE,
                              "jittered straight line stays LINE through live tracker");
                    }
                    ++lineCases;
                }
            }
        }
    }
    check(lineCases >= 100, "at least 100 jittered line cases executed");

    // 64 more clean straight lines spanning many angles, speeds, ease profiles
    // and pause patterns: never misclassified as ARC or CIRCLE, exact endpoints.
    for (int i = 0; i < 64; ++i) {
        const double angle = i * (2 * kPi / 64.0) + 0.11 * std::sin(i * 3.1);
        const double length = 22.0 + (i % 6) * 24.0;  // 22 .. 142 mm
        const double ca = std::cos(angle), sa = std::sin(angle);
        const int steps = (i % 3 == 0) ? 36 : (i % 3 == 1) ? 190 : 96;
        std::vector<rad_uv> pts;
        for (int k = 0; k <= steps; ++k) {
            const double t = static_cast<double>(k) / steps;
            const double tt = (i % 4 == 1) ? t * t * (3.0 - 2.0 * t) : t;
            const double along = tt * length;
            const double u = 15.0 + along * ca;
            const double v = -9.0 + along * sa;
            pts.push_back(uv(u, v));
            if (i % 4 == 3 && (k == 9 || k == steps / 2)) pts.push_back(uv(u, v));
        }
        const Recognized r = recognize(pts);
        check(r.status == 1 && r.stroke.kind == RAD_STROKE_LINE,
              "clean fast/slow/paused line " + std::to_string(i) + " recognized as LINE");
        check(r.stroke.start.u == pts.front().u && r.stroke.start.v == pts.front().v &&
                  r.stroke.end.u == pts.back().u && r.stroke.end.v == pts.back().v,
              "clean line endpoints match pen-down and final point exactly");
    }
    std::cout << "PASS jitter straight lines and 64 line boundaries\n";
}

// In-place hook / scribble jitter constructed with exact net chord in
// [3.2, 4.8] mm and travelled path >= 9 mm.
std::vector<rad_uv> inPlaceJitter(double targetChord, double angle, int variant,
                                  int densityIdx) {
    const int n = densityIdx == 0 ? 24 : (densityIdx == 1 ? 60 : 140);
    FixedRng rng{13579u + static_cast<uint32_t>(variant * 97 + densityIdx * 13)};
    const double A = 2.4 + 0.5 * (variant % 4);
    const double B = 1.8 + 0.4 * (variant % 3);
    const double w1 = 6.0 * kPi * (1.0 + 0.35 * densityIdx);
    const double w2 = 9.0 * kPi * (1.0 + 0.21 * ((variant + densityIdx) % 3));
    const double ph = 0.63 * variant;
    const double ca = std::cos(angle), sa = std::sin(angle);
    std::vector<rad_uv> pts;
    for (int i = 0; i <= n; ++i) {
        const double t = static_cast<double>(i) / n;
        const double env = std::sin(kPi * t);
        double along = 0, lat = 0;
        if (variant % 2 == 0) {
            along = targetChord * t + A * std::sin(w1 * t) * env;
            lat = B * std::cos(w2 * t + ph) * env;
        } else {
            const double hook = t < 0.5 ? 4.0 * t : 4.0 - 8.0 * (t - 0.5) * t;
            along = targetChord * t + hook * 1.6 * env + A * 0.5 * std::sin(w1 * t) * env;
            lat = B * std::sin(w2 * t + ph) * env;
        }
        along += 0.7 * (rng.unit() - 0.5) * env;
        lat += 0.7 * (rng.unit() - 0.5) * env;
        pts.push_back(uv(along * ca - lat * sa, along * sa + lat * ca));
    }
    pts.front() = uv(0, 0);
    pts.back() = uv(targetChord * ca, targetChord * sa);
    return pts;
}

void testShortChordJitterRejected() {
    int total = 0, bypassGuard = 0, smallChordBypass = 0;
    for (int dirIdx = 0; dirIdx < 12; ++dirIdx) {
        const double angle = dirIdx * (2 * kPi / 12.0) + 0.07 * (dirIdx % 3);
        for (int chordIdx = 0; chordIdx < 9; ++chordIdx) {
            const double targetChord = 3.2 + chordIdx * 0.2;  // 3.2 .. 4.8 mm
            for (int densityIdx = 0; densityIdx < 3; ++densityIdx) {
                const auto raw = inPlaceJitter(targetChord, angle,
                                               chordIdx * 3 + densityIdx, densityIdx);
                const double totalLen = travelLength(raw);
                const double chord = std::hypot(raw.back().u - raw.front().u,
                                                raw.back().v - raw.front().v);
                check(totalLen >= 9.0 && chord >= 3.19 && chord <= 4.81,
                      "synthetic jitter precondition total >= 9 and chord in 3.2..4.8");
                double maxRadiusFromDown = 0;
                for (const rad_uv& p : raw) {
                    maxRadiusFromDown =
                        std::max(maxRadiusFromDown,
                                 std::hypot(p.u - raw.front().u, p.v - raw.front().v));
                }
                // SketchModel.swift:4240 treats a stroke as a tap (no geometry)
                // only when tipDist < 4 AND every sample is within 4 of down.
                const bool platformTapGuardCatches =
                    chord < 4.0 && maxRadiusFromDown < 4.0;
                if (!platformTapGuardCatches) ++bypassGuard;
                if (chord < 4.0 && maxRadiusFromDown >= 4.0) ++smallChordBypass;

                expectNil(raw, "in-place jitter with chord 3.2-4.8 and total>=9 returns NONE");
                rad_stroke zeroCheck{1, 1, {1, 1}, {1, 1}, {1, 1}, 1, 1};
                const int st = rad_recognize_stroke_v1(
                    raw.data(), static_cast<uint32_t>(raw.size()), &zeroCheck);
                check(st == 0, "in-place jitter status 0");
                expectZeroedNone(zeroCheck, "rejected jitter zeroes every rad_stroke field");

                // Live tracker path used by SketchSurface at lift-off: the final
                // tracked result must also be NONE (no stub line or phantom arc).
                const rad_stroke tracked = trackerReplay(raw);
                check(tracked.kind == RAD_STROKE_NONE,
                      "in-place jitter through live tracker ends as NONE");
                ++total;
            }
        }
    }
    check(total == 324, "324 short-chord jitter cases executed");
    check(bypassGuard > 300 && smallChordBypass > 100,
          "suite covers strokes that escape SketchModel's 4mm tap guard");

    // Pure collinear backtracking (overshoot then return along same axis) has
    // near-zero maxDeviation; it must be rejected by the travel/chord ratio.
    for (double endX : {3.2, 3.8, 4.5, 4.8}) {
        std::vector<rad_uv> raw;
        for (int i = 0; i <= 40; ++i) raw.push_back(uv(10.0 * i / 40.0, 0.1 * std::sin(i)));
        for (int i = 1; i <= 30; ++i) {
            raw.push_back(uv(10.0 - (10.0 - endX) * i / 30.0, 0.1 * std::sin(i + 40)));
        }
        const double chord = std::hypot(raw.back().u - raw.front().u, 0.0);
        check(travelLength(raw) >= 9.0 && chord >= 3.2 && chord <= 4.8,
              "collinear backtrack precondition");
        expectNil(raw, "collinear overshoot-and-return jitter must not become short line");
    }
    std::cout << "PASS short-chord jitter rejected (" << total
              << " cases, " << bypassGuard << " bypass platform 4mm guard)\n";
}

void testArcAndCircleBoundaries() {
    // Existing visible-bend boundary (sagitta vs max(3.0, 0.035*chord)): shallow
    // arcs above it recognize as ARC; very low-bend ones stay LINE (as pinned by
    // the pre-existing arcTrace(0.6) LINE assertion). Neither threshold changed.
    struct ArcCase { double deg; double r; };
    const ArcCase shallowArcs[] = {
        {27.0, 120.0}, {28.0, 120.0}, {30.0, 100.0}, {30.0, 120.0},
        {35.0, 80.0},  {35.0, 120.0}, {40.0, 60.0},  {40.0, 80.0},
        {40.0, 120.0}, {45.0, 40.0},  {45.0, 60.0},  {45.0, 80.0}, {45.0, 120.0}};
    for (const ArcCase& c : shallowArcs) {
        for (double sign : {1.0, -1.0}) {
            const double sweep = sign * c.deg * kPi / 180.0;
            const double base = 0.37;
            const double cx = -c.r * std::cos(base), cy = -c.r * std::sin(base);
            std::vector<rad_uv> raw;
            for (int i = 0; i <= 80; ++i) {
                const double a = base + sweep * i / 80.0;
                raw.push_back(uv(cx + c.r * std::cos(a), cy + c.r * std::sin(a)));
            }
            const Recognized r = recognize(raw);
            const std::string label = "shallow arc deg=" + std::to_string(c.deg) +
                                      " r=" + std::to_string(c.r) +
                                      " sign=" + std::to_string(sign);
            check(r.status == 1 && r.stroke.kind == RAD_STROKE_ARC,
                  label + " recognizes as ARC");
            const rad_stroke& arc = r.stroke;
            check(std::fabs(arc.radius - c.r) < 0.5, label + " radius within 0.5mm");
            check(std::fabs(arc.sweep - sweep) < 0.03, label + " sweep within 0.03 rad");
            // Chord direction and fitted midpoint within tight tolerance.
            const double ex0 = cx + c.r * std::cos(base);
            const double ey0 = cy + c.r * std::sin(base);
            const double ex1 = cx + c.r * std::cos(base + sweep);
            const double ey1 = cy + c.r * std::sin(base + sweep);
            const double expectedChordAngle = std::atan2(ey1 - ey0, ex1 - ex0);
            const double actualChordAngle =
                std::atan2(arc.end.v - arc.start.v, arc.end.u - arc.start.u);
            const double chordAngleDiff = std::atan2(
                std::sin(actualChordAngle - expectedChordAngle),
                std::cos(actualChordAngle - expectedChordAngle));
            check(std::fabs(chordAngleDiff) < 0.03, label + " chord direction within 0.03 rad");
            const double startAngle =
                std::atan2(arc.start.v - arc.center.v, arc.start.u - arc.center.u);
            const double mx = arc.center.u + arc.radius * std::cos(startAngle + arc.sweep / 2);
            const double my = arc.center.v + arc.radius * std::sin(startAngle + arc.sweep / 2);
            const double midA = base + sweep / 2;
            check(std::hypot(mx - (cx + c.r * std::cos(midA)),
                             my - (cy + c.r * std::sin(midA))) < 0.5,
                  label + " arc through-point within 0.5mm");
        }
    }
    // Low-bend shallow arcs (including 25 deg across r=40..120) stay LINE per
    // existing design; they are not forced into ARC or CIRCLE or NONE.
    const ArcCase lowBend[] = {{25.0, 40.0},  {25.0, 80.0}, {25.0, 120.0},
                               {30.0, 40.0},  {35.0, 40.0}, {40.0, 40.0}};
    for (const ArcCase& c : lowBend) {
        std::vector<rad_uv> raw;
        const double sweep = c.deg * kPi / 180.0;
        for (int i = 0; i <= 80; ++i) {
            const double a = sweep * i / 80.0;
            raw.push_back(uv(c.r * std::cos(a), c.r * std::sin(a)));
        }
        expectKind(raw, RAD_STROKE_LINE,
                   "low-bend shallow arc keeps baseline LINE classification");
    }

    // Large arcs 240..300 deg remain ARC (never CIRCLE), preserving radius/sweep.
    for (double deg : {240.0, 260.0, 280.0, 300.0}) {
        for (double sign : {1.0, -1.0}) {
            const double r = 60.0;
            const double sweep = sign * deg * kPi / 180.0;
            std::vector<rad_uv> raw;
            for (int i = 0; i <= 120; ++i) {
                const double a = sweep * i / 120.0;
                raw.push_back(uv(r * std::cos(a), r * std::sin(a)));
            }
            const Recognized res = recognize(raw);
            check(res.status == 1 && res.stroke.kind == RAD_STROKE_ARC,
                  "large arc 240-300 deg is ARC not CIRCLE");
            check(std::fabs(std::fabs(res.stroke.sweep) - std::fabs(sweep)) < 0.04 &&
                      res.stroke.sweep * sweep > 0,
                  "large arc sweep magnitude and sign");
            check(std::fabs(res.stroke.radius - r) < 1.0, "large arc radius near 60mm");
        }
    }

    // Near-full / full circles >= 345 deg classify as CIRCLE (existing circle
    // threshold sweep >= 5.55 rad is intentionally unchanged), zeroing start/end.
    for (double deg : {345.0, 350.0, 355.0, 360.0}) {
        for (double sign : {1.0, -1.0}) {
            const double r = 70.0, cx = 30.0, cy = -20.0, base = 0.4;
            const double sweep = sign * deg * kPi / 180.0;
            std::vector<rad_uv> raw;
            for (int i = 0; i <= 120; ++i) {
                const double a = base + sweep * i / 120.0;
                raw.push_back(uv(cx + r * std::cos(a), cy + r * std::sin(a)));
            }
            const Recognized res = recognize(raw);
            check(res.status == 1 && res.stroke.kind == RAD_STROKE_CIRCLE,
                  "345..360 deg closed stroke classifies as CIRCLE");
            check(std::fabs(res.stroke.radius - r) < 1.5 &&
                      std::hypot(res.stroke.center.u - cx, res.stroke.center.v - cy) < 1.0,
                  "circle radius and center within fit tolerance");
            check(res.stroke.start.u == 0 && res.stroke.start.v == 0 &&
                      res.stroke.end.u == 0 && res.stroke.end.v == 0 &&
                      res.stroke.sweep == 0,
                  "CIRCLE result zeroes start/end/sweep per ABI");
        }
    }
    std::cout << "PASS shallow/large arc and circle boundaries\n";
}

void testIsolatedTailAndNonFiniteSafety() {
    // 1. Clean straight line (1 mm steps) + isolated lift sample jumping back
    //    next to pen-down: category stays LINE and end is not the jump sample.
    std::vector<rad_uv> cleanLine;
    for (int i = 0; i <= 60; ++i) cleanLine.push_back(uv(static_cast<double>(i), 0.0));
    auto jumpBack = cleanLine;
    jumpBack.push_back(uv(1.0, 0.5));
    const Recognized cleanR = recognize(cleanLine);
    const Recognized jumpR = recognize(jumpBack);
    check(cleanR.status == 1 && jumpR.status == 1 &&
              cleanR.stroke.kind == RAD_STROKE_LINE &&
              jumpR.stroke.kind == cleanR.stroke.kind,
          "jump-back tail sample does not change LINE category");
    check(std::hypot(jumpR.stroke.end.u - 60.0, jumpR.stroke.end.v) < 1.0 &&
              std::hypot(jumpR.stroke.end.u - 1.0, jumpR.stroke.end.v - 0.5) > 50.0,
          "jump-back tail ignored for line end point");

    // 2. Angled straight line + isolated lateral spike at lift: still LINE,
    //    endpoints near real stroke end rather than the 25 mm lateral spike.
    std::vector<rad_uv> angled;
    const double ang = 0.6;
    for (int i = 0; i <= 80; ++i) {
        const double s = 50.0 * i / 80.0;
        angled.push_back(uv(s * std::cos(ang), s * std::sin(ang)));
    }
    auto spike = angled;
    spike.back().u += 25.0;  // 25 mm sideways jump on the very last sample
    const Recognized spikeR = recognize(spike);
    check(spikeR.status == 1 && spikeR.stroke.kind == RAD_STROKE_LINE,
          "lateral tail spike does not reclassify line as arc/none");
    check(std::hypot(spikeR.stroke.end.u - angled.back().u,
                     spikeR.stroke.end.v - angled.back().v) < 1.5,
          "line end ignores isolated lateral tail spike");

    // 3. Clean arc + isolated tail sample near pen-down: stays ARC with
    //    essentially unchanged radius and sweep.
    const std::vector<rad_uv> cleanArc = arcTrace(1.2);
    auto arcJump = cleanArc;
    arcJump.push_back(uv(38.0, 2.0));
    const Recognized arcR = recognize(arcJump);
    check(arcR.status == 1 && arcR.stroke.kind == RAD_STROKE_ARC,
          "isolated tail near start does not turn arc into line/none");
    check(std::fabs(arcR.stroke.radius - 40.0) < 0.3 &&
              std::fabs(arcR.stroke.sweep - 1.2) < 0.03,
          "arc radius/sweep preserved despite isolated tail");

    // 4. Controls: ordinary coarse strokes and a faster-but-normal last segment
    //    must NOT be treated as outliers.
    const std::vector<rad_uv> normalFast = {
        uv(0, 0), uv(1, 0), uv(2, 0), uv(3, 0), uv(4, 0),
        uv(5, 0), uv(6, 0), uv(7, 0), uv(8, 0), uv(12, 0)};
    const Recognized nf = recognize(normalFast);
    check(nf.status == 1 && nf.stroke.kind == RAD_STROKE_LINE &&
              nf.stroke.end.u == 12.0,
          "normal final segment is not dropped");
    const std::vector<rad_uv> coarseFive = {
        uv(0, 0), uv(15, 0), uv(30, 0), uv(45, 0), uv(60, 0)};
    const Recognized cf = recognize(coarseFive);
    check(cf.status == 1 && cf.stroke.kind == RAD_STROKE_LINE &&
              cf.stroke.end.u == 60.0,
          "short sample-count stroke never drops its last point");

    // 5. Non-finite samples are safely rejected as NONE (never crash or emit a
    //    bogus stroke), and do not lock a tracker into an arc.
    std::vector<rad_uv> badLine = cleanLine;
    badLine[20].u = NAN;
    expectNil(badLine, "NaN sample rejected as NONE");
    expectZeroedNone(recognize(badLine).stroke, "NaN rejection zeroes stroke");
    badLine = cleanLine;
    badLine.back().v = INFINITY;
    expectNil(badLine, "Inf sample rejected as NONE");
    {
        Tracker tracker;
        const std::vector<rad_uv> badInk = {uv(0, 0), uv(5, NAN), uv(10, 0)};
        const rad_stroke tracked = tracker.update(badInk, uv(0, 0), uv(10, 0));
        check(tracked.kind == RAD_STROKE_NONE, "NaN ink does not lock tracker into arc");
    }
    std::cout << "PASS isolated tail samples and non-finite safety\n";
}

} // namespace

int main() {
    try {
        testRecognitionCases();
        testArcGeometry();
        testShakyLines();
        testLiveTracker();
        testApiContract();
        testJitterStraightLines();
        testShortChordJitterRejected();
        testArcAndCircleBoundaries();
        testIsolatedTailAndNonFiniteSafety();
    } catch (const std::exception& error) {
        std::cerr << "FAIL " << error.what() << '\n';
        return 1;
    }
    std::cout << "PASS all recognition tests\n";
    return 0;
}
