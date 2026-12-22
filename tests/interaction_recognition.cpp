// Host tests for the shared Pencil stroke recognition and live arc tracker.
//
// The cases mirror the Swift self-tests in
// apps/ipad/Rad3D/Rad3DApp.swift (the "shaky line", "stroke recognition",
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

} // namespace

int main() {
    try {
        testRecognitionCases();
        testArcGeometry();
        testShakyLines();
        testLiveTracker();
        testApiContract();
    } catch (const std::exception& error) {
        std::cerr << "FAIL " << error.what() << '\n';
        return 1;
    }
    std::cout << "PASS all recognition tests\n";
    return 0;
}
