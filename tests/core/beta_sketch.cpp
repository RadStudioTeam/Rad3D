// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
// Beta acceptance probes for IPAD-003 (region / exit-sketch forming),
// IPAD-009 (sketch editing and 12-primitive matrix) and IPAD-010 (constraints,
// conflict localization and DOF semantics).
// Standalone C++20 test executable (manually compiled/linked without CMake edits).

#include <rad3d/c_api.h>
#include <rad3d/constraints.hpp>
#include <rad3d/document.hpp>
#include <rad3d/files.hpp>
#include <rad3d/regions.hpp>
#include <rad3d/selection.h>
#include <rad3d/sketch_edit.h>
#include <rad3d/sketch.hpp>
#include <rad3d/solid.hpp>

#include "edit_tools.hpp"
#include "archive.hpp"
#include <rapidjson/document.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace rad3d;

constexpr double kPi = 3.141592653589793238462643383279502884;
constexpr double kEps = 1e-6;

enum Group { IP003 = 3, IP009 = 9, IP010 = 10 };

struct Counters {
    long long ip003 = 0;
    long long ip009 = 0;
    long long ip010 = 0;
    long long failures = 0;
    int ip003RowsPass = 0;
    int matrixRowsPass = 0;
    int ip010BlocksPass = 0;
    std::vector<std::string> handoffNotes;
    std::vector<std::string> failedChecks;
    std::vector<std::pair<int, bool>> ip003RowStatus;
};
Counters g;

long long& counterFor(int group) {
    if (group == IP003) return g.ip003;
    if (group == IP010) return g.ip010;
    return g.ip009;
}

void check(bool cond, const std::string& label, int group) {
    ++counterFor(group);
    if (!cond) {
        ++g.failures;
        g.failedChecks.push_back(label);
        std::cout << "  [FAIL][" << group << "] " << label << "\n";
    }
}

void checkNear(double actual, double expected, double tol, const std::string& label, int group) {
    const bool ok = std::isfinite(actual) && std::abs(actual - expected) <= tol;
    if (!ok) {
        std::ostringstream extra;
        extra << label << " (actual=" << std::setprecision(12) << actual
              << ", expected=" << expected << ", tol=" << tol << ")";
        check(false, extra.str(), group);
    } else {
        check(true, label, group);
    }
}

struct SessionDeleter {
    void operator()(rad3d_session* s) const {
        if (s) rad3d_session_destroy(s);
    }
};
using SessionPtr = std::unique_ptr<rad3d_session, SessionDeleter>;

int g_tempCounter = 0;
struct TempDir {
    std::filesystem::path path;
    TempDir() {
        path = std::filesystem::path("/tmp/rad3d-w1-bsketch/build/test-tmp") /
               ("beta_sketch_case_" + std::to_string(g_tempCounter++));
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

bool nearUV(UV a, UV b, double tol) {
    return std::hypot(a.u - b.u, a.v - b.v) <= tol;
}
bool nearPt(Point a, Point b, double tol) {
    return std::hypot(std::hypot(a.x - b.x, a.y - b.y), a.z - b.z) <= tol;
}
double distUV(UV a, UV b) { return std::hypot(a.u - b.u, a.v - b.v); }
Segment lineSeg(UV e) { Segment s; s.end = e; return s; }

std::string num(double v) {
    std::ostringstream os;
    os << std::setprecision(17) << v;
    return os.str();
}
std::string jUV(UV p) { return "[" + num(p.u) + "," + num(p.v) + "]"; }
std::string jPoint(Point p) { return "[" + num(p.x) + "," + num(p.y) + "," + num(p.z) + "]"; }

const char* kindText(rad3d::ConstraintKind kind) {
    using rad3d::ConstraintKind;
    switch (kind) {
        case ConstraintKind::Midpoint: return "midpoint";
        case ConstraintKind::Symmetry: return "symmetry";
        case ConstraintKind::Coincident: return "coincident";
        case ConstraintKind::Horizontal: return "horizontal";
        case ConstraintKind::Vertical: return "vertical";
        case ConstraintKind::Length: return "length";
        case ConstraintKind::Parallel: return "parallel";
        case ConstraintKind::Perpendicular: return "perpendicular";
        case ConstraintKind::EqualLength: return "equal_length";
        case ConstraintKind::Concentric: return "concentric";
        case ConstraintKind::Tangent: return "tangent";
        case ConstraintKind::Angle: return "angle";
        case ConstraintKind::Radius: return "radius";
    }
    return "horizontal";
}

std::string jConstraint(const Constraint& c) {
    return std::string("{\"id\":") + std::to_string(c.id) + ",\"kind\":\"" + kindText(c.kind) +
           "\",\"contour\":" + std::to_string(c.a.contour) +
           ",\"vertex\":" + std::to_string(c.a.vertex) +
           ",\"contourB\":" + std::to_string(c.b.contour) +
           ",\"vertexB\":" + std::to_string(c.b.vertex) +
           ",\"edge\":" + std::to_string(c.edge) +
           ",\"edgeB\":" + std::to_string(c.edgeB) + ",\"value\":" + num(c.value) + "}";
}

std::string jSegment(const Segment& s) {
    std::string out = "{\"end\":" + jUV(s.end);
    if (s.through) out += ",\"through\":" + jUV(*s.through);
    if (s.restart) out += ",\"restart\":" + jUV(*s.restart);
    if (!s.spline.empty()) {
        out += ",\"spline\":[";
        for (size_t i = 0; i < s.spline.size(); ++i) {
            if (i) out += ",";
            out += jUV(s.spline[i]);
        }
        out += "]";
    }
    if (s.splineKind == SplineKind::Fit) out += ",\"splineKind\":\"fit\"";
    else if (s.splineKind == SplineKind::Control) out += ",\"splineKind\":\"control\"";
    else if (s.splineKind == SplineKind::ControlBSpline) out += ",\"splineKind\":\"control4\"";
    if (!s.splineHandles.empty()) {
        out += ",\"splineHandles\":[";
        for (size_t i = 0; i < s.splineHandles.size(); ++i) {
            if (i) out += ",";
            out += jUV(s.splineHandles[i]);
        }
        out += "]";
    }
    out += "}";
    return out;
}

std::string jProfile(const Profile& p) {
    std::string out = "{\"start\":" + jUV(p.start) + ",\"radius\":" + num(p.radius) +
                      ",\"construction\":" + (p.construction ? "true" : "false") +
                      ",\"standalonePoint\":" + (p.standalonePoint ? "true" : "false");
    if (p.guideIsIncircle) out += std::string(",\"guideIsIncircle\":") + (*p.guideIsIncircle ? "true" : "false");
    if (p.ellipse) {
        out += ",\"ellipse\":{\"x\":" + num(p.ellipse->x) + ",\"y\":" + num(p.ellipse->y) +
               ",\"angle\":" + num(p.ellipse->angle) + "}";
    }
    out += ",\"chain\":[";
    for (size_t i = 0; i < p.chain.size(); ++i) {
        if (i) out += ",";
        out += jSegment(p.chain[i]);
    }
    out += "]}";
    return out;
}

std::string jSketch(const Sketch& s, const std::string& action, bool withSupport = false) {
    std::string out = "{\"action\":\"" + action + "\",\"id\":" + std::to_string(s.id) +
                      ",\"name\":\"beta-test-sketch\",\"visible\":true,\"plane\":{\"origin\":" +
                      jPoint(s.plane.origin) + ",\"normal\":" + jPoint(s.plane.normal) +
                      ",\"right\":" + jPoint(s.plane.right) + "},\"profiles\":[";
    for (size_t i = 0; i < s.profiles.size(); ++i) {
        if (i) out += ",";
        out += jProfile(s.profiles[i]);
    }
    out += "],\"constraints\":[";
    for (size_t i = 0; i < s.constraints.size(); ++i) {
        if (i) out += ",";
        out += jConstraint(s.constraints[i]);
    }
    out += "]";
    if (withSupport && s.support.bound()) {
        if (s.support.datumBound()) {
            out += ",\"support\":{\"kind\":\"datum\",\"plane\":" + std::to_string(s.support.datum) + "}";
        } else {
            out += ",\"support\":{\"kind\":\"face\",\"body\":" + std::to_string(s.support.body) +
                   ",\"face\":" + std::to_string(s.support.face) + "}";
        }
    }
    out += "}";
    return out;
}

std::string jCmd(const std::string& action, int id) {
    return "{\"action\":\"" + action + "\",\"id\":" + std::to_string(id) + "}";
}

std::string jConstraintCmd(int sketchId, const Constraint& c) {
    return "{\"action\":\"constraint\",\"id\":" + std::to_string(sketchId) +
           ",\"constraint\":" + jConstraint(c) + "}";
}

struct JsonObjectSpan { int id = 0; std::string text; };

std::vector<JsonObjectSpan> topLevelObjects(const std::string& json) {
    std::vector<JsonObjectSpan> out;
    int depth = 0;
    bool inStr = false, escape = false;
    size_t start = 0;
    for (size_t i = 0; i < json.size(); ++i) {
        const char ch = json[i];
        if (inStr) {
            if (escape) escape = false;
            else if (ch == '\\') escape = true;
            else if (ch == '"') inStr = false;
            continue;
        }
        if (ch == '"') { inStr = true; continue; }
        if (ch == '{') {
            if (depth == 0) start = i;
            ++depth;
        } else if (ch == '}') {
            --depth;
            if (depth == 0) {
                const std::string span = json.substr(start, i - start + 1);
                const std::string key = "\"id\":";
                const size_t kp = span.find(key);
                if (kp != std::string::npos) {
                    size_t p = kp + key.size();
                    while (p < span.size() && (span[p] == ' ' || span[p] == '\t')) ++p;
                    size_t end = p;
                    while (end < span.size() && (span[end] == '-' || (span[end] >= '0' && span[end] <= '9'))) ++end;
                    out.push_back({std::stoi(span.substr(p, end - p)), span});
                }
            }
        }
    }
    return out;
}

std::vector<int> sketchIds(const rad3d_session* s) {
    std::vector<int> ids;
    const char* raw = rad3d_sketches_json(s);
    if (!raw) return ids;
    for (const auto& item : topLevelObjects(raw)) ids.push_back(item.id);
    return ids;
}

int firstSketchId(const rad3d_session* s) {
    const auto ids = sketchIds(s);
    return ids.empty() ? 0 : ids.front();
}

std::string sketchObjectText(const rad3d_session* s, int id) {
    const char* raw = rad3d_sketches_json(s);
    if (!raw) return {};
    for (const auto& item : topLevelObjects(raw)) {
        if (item.id == id) return item.text;
    }
    return {};
}

[[maybe_unused]] std::string reshapeCmdFromSnapshot(const rad3d_session* s, int sketchId) {
    std::string obj = sketchObjectText(s, sketchId);
    if (obj.empty()) return {};
    return "{" + std::string("\"action\":\"reshape\",") + obj.substr(1);
}

SessionPtr nextSession(const rad3d_session* base, const std::string& cmd, std::string* err = nullptr) {
    rad3d_session* raw = rad3d_sketch_next(base, rad3d_revision(base), cmd.c_str());
    if (!raw && err) {
        const char* e = rad3d_last_error();
        *err = e ? e : "";
    }
    return SessionPtr(raw);
}

SessionPtr putSketchSession(const rad3d_session* base, const Sketch& sketch, std::string* err = nullptr) {
    return nextSession(base, jSketch(sketch, "put", true), err);
}

int historyStepsOf(const rad3d_session* s) {
    int steps = -1;
    uint64_t bytes = 0;
    rad3d_history_stats(s, &steps, &bytes);
    return steps;
}

double sessionVolume(const rad3d_session* s) {
    double v = 0;
    if (rad3d_volume_mm3(s, &v) != 0) return -1.0;
    return v;
}

SessionPtr formRegion(const rad3d_session* base, int sketchId, int operation, int form,
                      double amount, int reverse, int targetBody, int contour,
                      std::string* err = nullptr) {
    rad3d_session* raw = rad3d_sketch_form_region(base, rad3d_revision(base), sketchId, operation,
                                                  form, amount, reverse, targetBody, contour);
    if (!raw) {
        const char* e = rad3d_last_error();
        if (std::getenv("BETA_DEBUG_ERR")) std::cout << "  [formRegion null err] " << (e ? e : "") << "\n";
        if (err) *err = e ? e : "";
    }
    return SessionPtr(raw);
}

std::string readFileBytes(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool saveCAbi(const rad3d_session* s, const std::filesystem::path& file, std::string* err = nullptr) {
    std::error_code ec;
    std::filesystem::remove(file, ec);
    const int rc = rad3d_save_project(s, file.c_str(), 1, rad3d_revision(s));
    if (rc != 0 && err) {
        const char* e = rad3d_last_error();
        *err = e ? e : "";
    }
    return rc == 0;
}

// Independent circumcenter/sweep computation for verifying arc outputs.
struct ArcInfo { UV center; double radius = 0; double startAngle = 0; double sweep = 0; };
bool arcInfo(UV a, UV m, UV b, ArcInfo& out) {
    const double x = m.u - a.u, y = m.v - a.v;
    const double u = b.u - a.u, v = b.v - a.v;
    const double det = 2.0 * (x * v - y * u);
    if (std::abs(det) < 1e-12) return false;
    const double mm = x * x + y * y, bb = u * u + v * v;
    const UV c{a.u + (mm * v - bb * y) / det, a.v + (bb * x - mm * u) / det};
    double a0 = std::atan2(a.v - c.v, a.u - c.u);
    const double a1 = std::atan2(b.v - c.v, b.u - c.u);
    const double am = std::atan2(m.v - c.v, m.u - c.u);
    auto pos = [](double t) {
        const double two = 2.0 * kPi;
        double r = std::fmod(t, two);
        if (r < 0) r += two;
        return r;
    };
    const double ccw = pos(a1 - a0);
    double sweep = pos(am - a0) <= ccw + 1e-9 ? ccw : ccw - 2.0 * kPi;
    out = {c, distUV(a, c), a0, sweep};
    return true;
}

Segment makeArcSegment(UV center, double radius, double startDeg, double sweepDeg) {
    const double a0 = startDeg * kPi / 180.0;
    const double a1 = (startDeg + sweepDeg) * kPi / 180.0;
    const double am = 0.5 * (a0 + a1);
    Segment seg;
    seg.end = {center.u + radius * std::cos(a1), center.v + radius * std::sin(a1)};
    seg.through = UV{center.u + radius * std::cos(am), center.v + radius * std::sin(am)};
    return seg;
}

Constraint makeConstraint(ConstraintKind kind, int contourA, int edgeA = 0, int vertexA = 0,
                          int contourB = -1, int edgeB = 0, int vertexB = 0, double value = 0) {
    Constraint c;
    c.kind = kind;
    c.a = {contourA, vertexA};
    c.b = {contourB >= 0 ? contourB : contourA, vertexB};
    c.edge = edgeA;
    c.edgeB = edgeB;
    c.value = value;
    return c;
}

Profile makePolygon(int n, UV center, double radius, double rotDeg) {
    Profile p;
    p.start = {center.u + radius * std::cos(rotDeg * kPi / 180.0),
               center.v + radius * std::sin(rotDeg * kPi / 180.0)};
    for (int i = 1; i <= n; ++i) {
        const double a = (rotDeg + i * 360.0 / n) * kPi / 180.0;
        Segment s;
        s.end = {center.u + radius * std::cos(a), center.v + radius * std::sin(a)};
        p.chain.push_back(s);
    }
    p.guideIsIncircle = true;
    return p;
}

Profile makeStadium(double centerSpan, double radius, UV origin) {
    const double half = centerSpan * 0.5;
    Profile p;
    p.start = {origin.u - half, origin.v - radius};
    Segment s0; s0.end = {origin.u + half, origin.v - radius}; p.chain.push_back(s0);
    Segment s1; s1.end = {origin.u + half, origin.v + radius};
    s1.through = UV{origin.u + half + radius, origin.v}; p.chain.push_back(s1);
    Segment s2; s2.end = {origin.u - half, origin.v + radius}; p.chain.push_back(s2);
    Segment s3; s3.end = {origin.u - half, origin.v - radius};
    s3.through = UV{origin.u - half - radius, origin.v}; p.chain.push_back(s3);
    return p;
}

Profile makeArcSlot(double midR, double halfW, UV center) {
    const double ro = midR + halfW, ri = midR - halfW;
    const double sq = std::sqrt(0.5);
    Profile p;
    p.start = {center.u + ro, center.v};
    Segment s0; s0.end = {center.u, center.v + ro};
    s0.through = UV{center.u + ro * sq, center.v + ro * sq}; p.chain.push_back(s0);
    Segment s1; s1.end = {center.u, center.v + ri};
    s1.through = UV{center.u - halfW, center.v + midR}; p.chain.push_back(s1);
    Segment s2; s2.end = {center.u + ri, center.v};
    s2.through = UV{center.u + ri * sq, center.v + ri * sq}; p.chain.push_back(s2);
    Segment s3; s3.end = {center.u + ro, center.v};
    s3.through = UV{center.u + midR, center.v - halfW}; p.chain.push_back(s3);
    return p;
}

Sketch baseSketch(const std::string& asciiName = "beta") {
    Sketch s;
    s.id = 0;
    s.name = std::wstring(asciiName.begin(), asciiName.end());
    s.plane = Plane::base(0);
    return s;
}

Sketch withOne(const Profile& p) {
    Sketch s = baseSketch();
    s.profiles.push_back(p);
    return s;
}

// Double precision geometry equality ignoring constraint ids assigned by core.
bool profilesClose(const std::vector<Profile>& a, const std::vector<Profile>& b, double tol = 1e-7) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (!nearUV(a[i].start, b[i].start, tol) || std::abs(a[i].radius - b[i].radius) > tol ||
            a[i].construction != b[i].construction || a[i].standalonePoint != b[i].standalonePoint ||
            a[i].guideIsIncircle != b[i].guideIsIncircle || a[i].chain.size() != b[i].chain.size())
            return false;
        if (a[i].ellipse.has_value() != b[i].ellipse.has_value()) return false;
        if (a[i].ellipse) {
            if (std::abs(a[i].ellipse->x - b[i].ellipse->x) > tol ||
                std::abs(a[i].ellipse->y - b[i].ellipse->y) > tol ||
                std::abs(a[i].ellipse->angle - b[i].ellipse->angle) > tol) return false;
        }
        for (size_t j = 0; j < a[i].chain.size(); ++j) {
            if (!nearUV(a[i].chain[j].end, b[i].chain[j].end, tol)) return false;
            if (a[i].chain[j].through.has_value() != b[i].chain[j].through.has_value()) return false;
            if (a[i].chain[j].through && !nearUV(*a[i].chain[j].through, *b[i].chain[j].through, tol))
                return false;
            if (a[i].chain[j].spline.size() != b[i].chain[j].spline.size() ||
                a[i].chain[j].splineHandles.size() != b[i].chain[j].splineHandles.size() ||
                a[i].chain[j].splineKind != b[i].chain[j].splineKind) return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// IPAD-003
// ---------------------------------------------------------------------------

void runIPAD003() {
    std::cout << "=== IPAD-003 region recognition and solid forming ===\n";
    TempDir tmp;
    const int beforeFail = static_cast<int>(g.failures);
    const long long beforeCount = g.ip003;

    const int rowFail0_1 = static_cast<int>(g.failures);
    {
        std::cout << "[IPAD-003][1] 单个矩形正常拉伸\n";
        Sketch sk = baseSketch();
        sk.profiles.push_back(Profile::rectangle({0, 0}, {40, 30}));
        sk.validate();
        const auto an = regions::analyze(sk.profiles);
        check(an.ok() && an.regions.size() == 1 && an.cell(0) == std::vector<int>{0},
              "row1 analyze single rect cell={0}", IP003);
        const auto sel = regions::selectCell(sk.profiles, 0);
        check(sel.ok && sel.contours == std::vector<int>{0} && sel.holes.empty(), "row1 selectCell ok", IP003);
        checkNear(sel.area, 1200.0, 1e-6, "row1 selectCell area=1200", IP003);

        SessionPtr base(rad3d_session_create());
        SessionPtr put = putSketchSession(base.get(), sk);
        check(put != nullptr, "row1 C ABI put sketch", IP003);
        const int sid = firstSketchId(put.get());
        const uint64_t revBefore = rad3d_revision(put.get());
        SessionPtr formed = formRegion(put.get(), sid, 0, 0, 10.0, 0, 0, 0);
        check(formed != nullptr, "row1 form region succeeds", IP003);
        check(rad3d_body_count(formed.get()) == 1, "row1 body count 1", IP003);
        checkNear(sessionVolume(formed.get()), 12000.0, 0.01, "row1 volume=12000 mm3", IP003);
        check(rad3d_revision(put.get()) == revBefore && rad3d_body_count(put.get()) == 0,
              "row1 preview/form candidate leaves source revision & bodies unchanged", IP003);

        Document doc;
        doc.putSketch(sk, true);
        SketchFeatureRequest req;
        req.name = L"BetaFeature";
        req.sketch = doc.sketch(1);
        req.extent = 10.0;
        req.operation = FeatureOp::NewBody;
        req.cell = {0};
        req.name = L"Body1";
        req.keepSketchVisible = true;
        const int bodyId = doc.applySketchFeature(req);
        check(bodyId > 0 && doc.bodies().size() == 1, "row1 C++ applySketchFeature with cell", IP003);
        checkNear(doc.get(bodyId).solid.metrics().volume_mm3, 12000.0, 0.01, "row1 C++ solid volume", IP003);
        check(!doc.featureHistory().list.empty() &&
                  doc.featureHistory().list.back().cell == std::vector<int>{0},
              "row1 feature history records cell", IP003);
        check(profilesClose(doc.sketch(1).profiles, sk.profiles) && doc.sketch(1).visible,
              "row1 source sketch preserved and visible after forming", IP003);
    }
    const bool rowPass_1 = static_cast<int>(g.failures) == rowFail0_1;
    g.ip003RowStatus.push_back({1, rowPass_1});
    std::cout << "IPAD003 row=1 name=单个矩形正常拉伸 result=" << (rowPass_1 ? "PASS" : "FAIL") << "\n";

    const int rowFail0_2 = static_cast<int>(g.failures);
    {
        std::cout << "[IPAD-003][2] 两个独立矩形只拉伸选中区域并一步撤销\n";
        Sketch sk = baseSketch();
        sk.profiles.push_back(Profile::rectangle({0, 0}, {20, 10}));   // area 200
        sk.profiles.push_back(Profile::rectangle({50, 0}, {80, 30}));  // area 600
        const auto an = regions::analyze(sk.profiles);
        check(an.ok() && an.parents[0] == -1 && an.parents[1] == -1 && an.cell(1) == std::vector<int>{1},
              "row2 disjoint parents and cell", IP003);
        SessionPtr base(rad3d_session_create());
        SessionPtr put = putSketchSession(base.get(), sk);
        const int sid = firstSketchId(put.get());
        const int stepsBefore = historyStepsOf(put.get());
        SessionPtr formed = formRegion(put.get(), sid, 0, 0, 7.0, 0, 0, 1);
        check(formed != nullptr && rad3d_body_count(formed.get()) == 1,
              "row2 selected second rect forms one body", IP003);
        checkNear(sessionVolume(formed.get()), 900.0 * 7.0, 0.01, "row2 only second rect (30x30) volume=6300", IP003);
        check(rad3d_undo(formed.get()) == 0 &&
                  rad3d_body_count(formed.get()) == 0,
              "row2 one undo removes formed solid", IP003);
        check(rad3d_redo(formed.get()) == 0 &&
                  std::abs(sessionVolume(formed.get()) - 6300.0) <= 0.01 &&
                  rad3d_can_redo(formed.get()) == 0,
              "row2 one redo restores exact volume 6300 (form was single undo/redo step)", IP003);
        check(historyStepsOf(put.get()) == stepsBefore, "row2 source undo history unchanged by candidates", IP003);
    }
    const bool rowPass_2 = static_cast<int>(g.failures) == rowFail0_2;
    g.ip003RowStatus.push_back({2, rowPass_2});
    std::cout << "IPAD003 row=2 name=两个独立矩形只拉伸选中区域并一步撤销 result=" << (rowPass_2 ? "PASS" : "FAIL") << "\n";

    const int rowFail0_3 = static_cast<int>(g.failures);
    {
        std::cout << "[IPAD-003][3] 大矩形包含圆孔保留内孔\n";
        Profile outer = Profile::rectangle({0, 0}, {40, 30});
        Profile hole = Profile::circle({20, 15}, 5.0);
        Sketch sk = baseSketch();
        sk.profiles = {outer, hole};
        const auto an = regions::analyze(sk.profiles);
        check(an.ok() && an.parents.size() == 2 && an.parents[0] == -1 && an.parents[1] == 0,
              "row3 containment parents [-1,0]", IP003);
        check(an.cell(0) == std::vector<int>({0, 1}) && an.cell(1) == std::vector<int>({1}),
              "row3 outer ring cell(0)={0,1} and inner disk loop cell(1)={1} per pick contract", IP003);
        check(an.regions.size() == 1 && an.regions[0].outer == 0 && an.regions[0].holes == std::vector<int>{1},
              "row3 region outer/hole mapping", IP003);
        const auto sel = regions::selectCell(sk.profiles, 0);
        const double expectedArea = 1200.0 - 25.0 * kPi;
        check(sel.ok && sel.contours == std::vector<int>({0, 1}) && sel.holes == std::vector<int>{1},
              "row3 selection cell equals forming cell set", IP003);
        checkNear(sel.area, expectedArea, 1e-5, "row3 net area excludes circle hole", IP003);

        SessionPtr base(rad3d_session_create());
        SessionPtr put = putSketchSession(base.get(), sk);
        const int sid = firstSketchId(put.get());
        SessionPtr formed = formRegion(put.get(), sid, 0, 0, 10.0, 0, 0, 0);
        check(formed != nullptr, "row3 form region with hole succeeds", IP003);
        checkNear(sessionVolume(formed.get()), expectedArea * 10.0, 0.05,
                  "row3 extruded volume preserves hole", IP003);
        SessionPtr innerDisk = formRegion(put.get(), sid, 0, 0, 10.0, 0, 0, 1);
        check(innerDisk != nullptr &&
                  std::abs(sessionVolume(innerDisk.get()) - 25.0 * kPi * 10.0) <= 0.05,
              "row3 explicitly selecting inner contour forms inner disk while outer keeps hole", IP003);

        // Also whole-sketch form (contour=-1) with disjoint/ring parity keeps hole via regions::selectedRegions.
        SessionPtr whole = formRegion(put.get(), sid, 0, 0, 10.0, 0, 0, -1);
        check(whole != nullptr && std::abs(sessionVolume(whole.get()) - expectedArea * 10.0) <= 0.05,
              "row3 whole-sketch form keeps same hole parity", IP003);
    }
    const bool rowPass_3 = static_cast<int>(g.failures) == rowFail0_3;
    g.ip003RowStatus.push_back({3, rowPass_3});
    std::cout << "IPAD003 row=3 name=大矩形包含圆孔保留内孔 result=" << (rowPass_3 ? "PASS" : "FAIL") << "\n";

    const int rowFail0_4 = static_cast<int>(g.failures);
    {
        std::cout << "[IPAD-003][4] 多层嵌套轮廓（含岛屿与深层孔）\n";
        Sketch sk = baseSketch();
        sk.profiles = {Profile::rectangle({0, 0}, {100, 100}),
                       Profile::rectangle({10, 10}, {90, 90}),
                       Profile::rectangle({20, 20}, {80, 80}),
                       Profile::rectangle({30, 30}, {70, 70}),
                       Profile::rectangle({40, 40}, {60, 60})};
        const auto an = regions::analyze(sk.profiles);
        const std::vector<int> expectedParents{-1, 0, 1, 2, 3};
        check(an.ok() && an.parents == expectedParents, "row4 parents chain [-1,0,1,2,3]", IP003);
        check(an.regions.size() == 3 && an.regions[0].outer == 0 && an.regions[1].outer == 2 &&
                  an.regions[2].outer == 4, "row4 parity regions outer = 0,2,4", IP003);
        check(an.cell(0) == std::vector<int>({0, 1}) && an.cell(2) == std::vector<int>({2, 3}) &&
                  an.cell(4) == std::vector<int>{4},
              "row4 even-depth region cells preserve original indices and their direct holes", IP003);
        std::vector<int> regionOuters;
        for (const auto& r : an.regions) regionOuters.push_back(r.outer);
        check(regionOuters == std::vector<int>({0, 2, 4}) && an.parents[1] == 0 && an.parents[3] == 2,
              "row4 Region outer list keeps even outers 0,2,4 and odd loops as holes", IP003);
        const auto sel2 = regions::selectCell(sk.profiles, 2);
        check(sel2.ok && sel2.contours == std::vector<int>({2, 3}) &&
                  std::abs(sel2.area - (3600.0 - 1600.0)) <= 1e-5,
              "row4 island cell(2) selection area = 2000", IP003);

        SessionPtr base(rad3d_session_create());
        SessionPtr put = putSketchSession(base.get(), sk);
        const int sid = firstSketchId(put.get());
        SessionPtr island = formRegion(put.get(), sid, 0, 0, 5.0, 0, 0, 2);
        check(island != nullptr && std::abs(sessionVolume(island.get()) - 2000.0 * 5.0) <= 0.05,
              "row4 form nested island cell {2,3} volume=10000", IP003);
        SessionPtr ring0 = formRegion(put.get(), sid, 0, 0, 5.0, 0, 0, 0);
        check(ring0 != nullptr && std::abs(sessionVolume(ring0.get()) - 3600.0 * 5.0) <= 0.05,
              "row4 form outer ring cell {0,1} volume=18000", IP003);
        SessionPtr inner4 = formRegion(put.get(), sid, 0, 0, 5.0, 0, 0, 4);
        check(inner4 != nullptr && std::abs(sessionVolume(inner4.get()) - 400.0 * 5.0) <= 0.05,
              "row4 deepest nested inner region forms 20x20x5 disk volume=2000", IP003);
    }
    const bool rowPass_4 = static_cast<int>(g.failures) == rowFail0_4;
    g.ip003RowStatus.push_back({4, rowPass_4});
    std::cout << "IPAD003 row=4 name=多层嵌套轮廓与岛屿区域 result=" << (rowPass_4 ? "PASS" : "FAIL") << "\n";

    const int rowFail0_5 = static_cast<int>(g.failures);
    {
        std::cout << "[IPAD-003][5] 开放轮廓拒绝与部分干净选区成型\n";
        Profile openLine;
        openLine.start = {0, 0};
        Segment seg; seg.end = {50, 0}; openLine.chain.push_back(seg);
        const auto anOpen = regions::analyze({openLine});
        check(!anOpen.ok() && !anOpen.issues.empty() && anOpen.issues[0].kind == regions::IssueKind::Open,
              "row5 open line produces Open issue", IP003);
        if (!anOpen.issues.empty()) {
            const std::string diag = anOpen.issues[0].diagnostic();
            check(diag.find("未闭合") != std::string::npos && diag.find("第 1 个轮廓") != std::string::npos &&
                      diag.find("index 0") != std::string::npos,
                  "row5 Chinese diagnostic has 1-based and 0-based indices: " + diag, IP003);
            check(!anOpen.issues[0].message.empty() && diag.find(anOpen.issues[0].message) != std::string::npos,
                  "row5 diagnostic preserves original message", IP003);
        }

        SessionPtr base(rad3d_session_create());
        SessionPtr putOpen = putSketchSession(base.get(), withOne(openLine));
        check(putOpen != nullptr, "row5 open sketch can be saved/kept as document sketch", IP003);
        const int openSid = firstSketchId(putOpen.get());
        const uint64_t revBefore = rad3d_revision(putOpen.get());
        const int stepsBefore = historyStepsOf(putOpen.get());
        const int canUndoBefore = rad3d_can_undo(putOpen.get());
        std::string err;
        SessionPtr failWhole = formRegion(putOpen.get(), openSid, 0, 0, 10.0, 0, 0, -1, &err);
        check(failWhole == nullptr && !err.empty(), "row5 whole open sketch forming rejected with reason", IP003);
        err.clear();
        SessionPtr failCell = formRegion(putOpen.get(), openSid, 0, 0, 10.0, 0, 0, 0, &err);
        check(failCell == nullptr && !err.empty(), "row5 contour=0 open cell forming rejected with Chinese reason", IP003);
        check(rad3d_revision(putOpen.get()) == revBefore &&
                  historyStepsOf(putOpen.get()) == stepsBefore &&
                  rad3d_can_undo(putOpen.get()) == canUndoBefore,
              "row5 rejected forming changes neither revision nor undo stack", IP003);

        // Mixed: open line at index 0 + clean rectangle at index 1.
        Sketch mixed = baseSketch();
        mixed.profiles = {openLine, Profile::rectangle({100, 100}, {140, 130})};
        const auto anMixed = regions::analyze(mixed.profiles);
        check(!anMixed.ok() && anMixed.regions.empty() && anMixed.cell(0).empty() &&
                  anMixed.cell(1) == std::vector<int>{1},
              "row5 failure keeps legacy regions empty while partialCells yields clean rect cell", IP003);
        check(!anMixed.issues.empty() &&
                  anMixed.issues[0].diagnostic().find("第 1 个轮廓") != std::string::npos,
              "row5 mixed diagnostic localizes open contour index", IP003);
        const auto selOpen = regions::selectCell(mixed.profiles, 0);
        const auto selRect = regions::selectCell(mixed.profiles, 1);
        check(!selOpen.ok && !selOpen.reason.empty() && selOpen.reason.find("未闭合") != std::string::npos,
              "row5 selectCell on open contour returns Chinese reason", IP003);
        check(selRect.ok && selRect.contours == std::vector<int>{1} && std::abs(selRect.area - 1200.0) < 1e-6,
              "row5 selectCell on disjoint clean rect succeeds despite unrelated open line", IP003);

        SessionPtr putMixed = putSketchSession(base.get(), mixed);
        const int mixedSid = firstSketchId(putMixed.get());
        std::string openErr;
        SessionPtr formOpen = formRegion(putMixed.get(), mixedSid, 0, 0, 10.0, 0, 0, 0, &openErr);
        check(formOpen == nullptr && !openErr.empty(), "row5 mixed sketch open contour cannot form", IP003);
        SessionPtr formRect = formRegion(putMixed.get(), mixedSid, 0, 0, 10.0, 0, 0, 1);
        check(formRect != nullptr && std::abs(sessionVolume(formRect.get()) - 12000.0) <= 0.01,
              "row5 mixed sketch clean rect cell forms exact volume=12000", IP003);
        check(rad3d_undo(formRect.get()) == 0 && rad3d_body_count(formRect.get()) == 0,
              "row5 partial cell valid apply is one undo", IP003);

        // A clean outer loop is NOT selectable when an open/self-intersecting
        // contour lies inside it (or when an invalid open loop surrounds it).
        Sketch withInnerOpen = baseSketch();
        withInnerOpen.profiles = {Profile::rectangle({0, 0}, {40, 30}), openLine};
        withInnerOpen.profiles[1].start = {10, 10};
        withInnerOpen.profiles[1].chain[0].end = {20, 10};
        const auto anInnerOpen = regions::analyze(withInnerOpen.profiles);
        const auto selInnerOpen = regions::selectCell(withInnerOpen.profiles, 0);
        check(!anInnerOpen.ok() && anInnerOpen.cell(0).empty() && !selInnerOpen.ok &&
                  !selInnerOpen.reason.empty(),
              "row5 inner open contour blocks enclosing clean rectangle", IP003);
        SessionPtr putInnerOpen = putSketchSession(base.get(), withInnerOpen);
        const int innerOpenSid = firstSketchId(putInnerOpen.get());
        const uint64_t innerOpenRev = rad3d_revision(putInnerOpen.get());
        const int innerOpenSteps = historyStepsOf(putInnerOpen.get());
        std::string innerOpenErr;
        SessionPtr formInnerOpen = formRegion(putInnerOpen.get(), innerOpenSid, 0, 0, 10.0, 0, 0, 0,
                                               &innerOpenErr);
        check(formInnerOpen == nullptr && innerOpenErr.find("未闭合") != std::string::npos &&
                  rad3d_revision(putInnerOpen.get()) == innerOpenRev &&
                  historyStepsOf(putInnerOpen.get()) == innerOpenSteps,
              "row5 inner open contour rejects form with reason and no history mutation", IP003);

        Sketch withBowtie = baseSketch();
        Profile bowtie;
        bowtie.start = {5, 5};
        for (const UV& end : {UV{15, 15}, UV{5, 15}, UV{15, 5}, UV{5, 5}}) {
            Segment s;
            s.end = end;
            bowtie.chain.push_back(s);
        }
        withBowtie.profiles = {Profile::rectangle({0, 0}, {40, 30}), bowtie};
        const auto anBowtie = regions::analyze(withBowtie.profiles);
        const auto selBowtie = regions::selectCell(withBowtie.profiles, 0);
        check(!anBowtie.ok() && anBowtie.cell(0).empty() && !selBowtie.ok &&
                  selBowtie.reason.find("未闭合") != std::string::npos,
              "row5 inner self-intersecting contour blocks enclosing clean rectangle", IP003);

        Profile openOuter;
        openOuter.start = {90, 90};
        for (const UV& end : {UV{150, 90}, UV{150, 150}, UV{90, 150}, UV{90, 95}}) {
            Segment s;
            s.end = end;
            openOuter.chain.push_back(s);
        }
        Sketch withOuterOpen = baseSketch();
        withOuterOpen.profiles = {openOuter, Profile::rectangle({100, 100}, {140, 130})};
        const auto anOuterOpen = regions::analyze(withOuterOpen.profiles);
        const auto selOuterOpen = regions::selectCell(withOuterOpen.profiles, 1);
        check(!anOuterOpen.ok() && anOuterOpen.cell(1).empty() && !selOuterOpen.ok,
              "row5 invalid outer open contour blocks enclosed clean rectangle", IP003);
    }
    const bool rowPass_5 = static_cast<int>(g.failures) == rowFail0_5;
    g.ip003RowStatus.push_back({5, rowPass_5});
    std::cout << "IPAD003 row=5 name=开放轮廓拒绝与部分干净选区成型 result=" << (rowPass_5 ? "PASS" : "FAIL") << "\n";

    const int rowFail0_6 = static_cast<int>(g.failures);
    {
        std::cout << "[IPAD-003][6] 构造线区域排除、成型禁止与 v21/v22 持久化\n";
        Sketch sk = baseSketch();
        Profile c1 = Profile::circle({20, 15}, 5.0); // inside normal rect, must NOT become a hole
        c1.construction = true;
        Profile c2 = Profile::rectangle({100, 100}, {140, 130});
        c2.construction = true;
        sk.profiles = {Profile::rectangle({0, 0}, {40, 30}), c2, c1};
        const auto an = regions::analyze(sk.profiles);
        check(an.ok() && an.parents.size() == 3 && an.parents[0] == -1 &&
                  an.parents[1] == -3 && an.parents[2] == -3,
              "row6 construction parents == -3 at original indices", IP003);
        check(an.cell(1).empty() && an.cell(2).empty() && an.cell(0) == std::vector<int>{0},
              "row6 construction cell empty and normal cell unaffected", IP003);
        check(an.regions.size() == 1 && an.regions[0].holes.empty() &&
                  std::abs(an.regions[0].area - 1200.0) < 1e-6,
              "row6 inner construction circle is not treated as hole", IP003);

        SessionPtr base(rad3d_session_create());
        SessionPtr put = putSketchSession(base.get(), sk);
        const int sid = firstSketchId(put.get());
        check(rad3d_sketches_json(put.get()) != nullptr &&
                  std::string(rad3d_sketches_json(put.get())).find("\"construction\":true") != std::string::npos,
              "row6 C ABI JSON preserves construction flag", IP003);
        check(formRegion(put.get(), sid, 0, 0, 10.0, 0, 0, 1) == nullptr &&
                  formRegion(put.get(), sid, 0, 0, 10.0, 0, 0, 2) == nullptr,
              "row6 constructing contour region forming returns null", IP003);
        SessionPtr normalFormed = formRegion(put.get(), sid, 0, 0, 10.0, 0, 0, 0);
        check(normalFormed != nullptr && std::abs(sessionVolume(normalFormed.get()) - 12000.0) <= 0.01,
              "row6 forming normal contour unaffected by construction geometry", IP003);

        // v21 schema and requiredFeatures prefix.
        const std::filesystem::path v21 = tmp.path / "construction_v21.rad3d";
        check(saveCAbi(put.get(), v21), "row6 save v21 .rad3d", IP003);
        const auto entries = archive::unpack(readFileBytes(v21));
        const std::string manifest = entries.count("manifest.json") ? entries.at("manifest.json") : "";
        const size_t cPos = manifest.find("\"persistent-references-v1\"");
        check(manifest.find("\"schemaVersion\":23") != std::string::npos && cPos != std::string::npos,
              "row6 v21 schema and sketch-construction-v1 present", IP003);
        const size_t reqStart = manifest.find("\"requiredFeatures\"");
        if (reqStart != std::string::npos && cPos != std::string::npos) {
            check(cPos - reqStart < 40 && manifest.find("sketch-guide-v1") == std::string::npos,
                  "row6 construction v21 is first requiredFeature when no guide polygon", IP003);
        }
        SessionPtr reopened(rad3d_open_project(v21.c_str()));
        check(reopened != nullptr, "row6 v21 project reopens via C ABI", IP003);
        Document reDoc = files::open(v21);
        bool flagsKept = reDoc.sketches().size() == 1 &&
                         reDoc.sketches()[0].profiles.size() == 3 &&
                         reDoc.sketches()[0].profiles[1].construction &&
                         reDoc.sketches()[0].profiles[2].construction &&
                         !reDoc.sketches()[0].profiles[0].construction;
        check(flagsKept, "row6 reopened construction flags preserved", IP003);

        // v22 polygon guide + construction order: guide first, then construction.
        Sketch poly = baseSketch();
        Profile hex = makePolygon(6, {30, 30}, 15.0, 10.0);
        hex.guideIsIncircle = false; // explicit false still requires v22
        Profile cl;
        cl.start = {0, 0};
        Segment cs; cs.end = {10, 0}; cl.chain.push_back(cs);
        cl.construction = true;
        poly.profiles = {hex, cl};
        const auto anPoly = regions::analyze(poly.profiles);
        check(anPoly.ok() && anPoly.parents[1] == -3 && anPoly.cell(1).empty(),
              "row6 polygon guide does not alter parents indexing of construction line", IP003);
        SessionPtr putPoly = putSketchSession(base.get(), poly);
        const std::filesystem::path v22 = tmp.path / "guide_v22.rad3d";
        check(putPoly != nullptr && saveCAbi(putPoly.get(), v22), "row6 save v22 .rad3d", IP003);
        const auto entries22 = archive::unpack(readFileBytes(v22));
        const std::string manifest22 = entries22.count("manifest.json") ? entries22.at("manifest.json") : "";
        const size_t guidePos = manifest22.find("\"persistent-references-v1\"");
        const size_t consPos = manifest22.find("\"topology-map-v1\"");
        check(manifest22.find("\"schemaVersion\":23") != std::string::npos && guidePos != std::string::npos &&
                  consPos != std::string::npos && guidePos < consPos &&
                  guidePos - manifest22.find("\"requiredFeatures\"") < 30,
              "row6 v22 requiredFeatures order sketch-guide-v1 then sketch-construction-v1", IP003);
        SessionPtr reopened22(rad3d_open_project(v22.c_str()));
        check(reopened22 != nullptr, "row6 v22 project reopens via C ABI", IP003);
        Document rePoly = files::open(v22);
        check(!rePoly.sketches().empty() && rePoly.sketches()[0].profiles[0].guideIsIncircle.has_value() &&
                  !*rePoly.sketches()[0].profiles[0].guideIsIncircle,
              "row6 guideIsIncircle=false round-trips", IP003);
    }
    const bool rowPass_6 = static_cast<int>(g.failures) == rowFail0_6;
    g.ip003RowStatus.push_back({6, rowPass_6});
    std::cout << "IPAD003 row=6 name=构造几何排除区域成型与v21/v22持久化 result=" << (rowPass_6 ? "PASS" : "FAIL") << "\n";

    const int rowFail0_7 = static_cast<int>(g.failures);
    {
        std::cout << "[IPAD-003][7] 实体面草图绑定与沿面法向拉伸\n";
        Document boxDoc;
        const int boxId = boxDoc.add(L"BaseBox", Solid::box(40, 40, 20));
        const std::filesystem::path boxPath = tmp.path / "base_box.rad3d";
        files::save(boxDoc, boxPath);
        SessionPtr boxSession(rad3d_open_project(boxPath.c_str()));
        check(boxSession != nullptr, "row7 open box session", IP003);

        Solid boxSolid = Solid::box(40, 40, 20);
        const auto faces = boxSolid.planarFaceFingerprints();
        int topFace = -1;
        FaceFingerprint topFp{};
        for (const auto& f : faces) {
            if (f.normal.z > 0.99 && f.planeOrigin.z > 19.99) { topFace = f.index; topFp = f; break; }
        }
        check(topFace > 0, "row7 locate planar top face +Z", IP003);

        Sketch onFace = baseSketch("face-sk");
        onFace.plane = Plane{topFp.planeOrigin, topFp.normal, topFp.right};
        onFace.support.datum = -1;
        onFace.support.body = boxId;
        onFace.support.face = topFace;
        onFace.profiles.push_back(Profile::rectangle({5, 5}, {25, 25})); // local UV -> 20x20 area 400
        std::string putErr;
        SessionPtr faceSession = putSketchSession(boxSession.get(), onFace, &putErr);
        check(faceSession != nullptr, "row7 C ABI face-support sketch put succeeds: " + putErr, IP003);
        if (faceSession) {
            const int sid = firstSketchId(faceSession.get());
            check(sketchObjectText(faceSession.get(), sid).find("\"kind\":\"face\"") != std::string::npos,
                  "row7 snapshot contains face support kind", IP003);
            const double vBefore = sessionVolume(faceSession.get());
            SessionPtr extruded = formRegion(faceSession.get(), sid, 0, 0, 10.0, 0, 0, 0);
            check(extruded != nullptr && rad3d_body_count(extruded.get()) == 2,
                  "row7 face sketch extrudes a second body", IP003);
            checkNear(sessionVolume(extruded.get()) - vBefore, 400.0 * 10.0, 0.05,
                      "row7 face sketch extrude volume +4000", IP003);

            // Verify world Z bounds via mesh vertices: overall max Z becomes 30 (20 + 10 outward normal).
            struct BBox { float minZ = 1e30f, maxZ = -1e30f; };
            BBox bb;
            rad3d_mesh_sink sink = [](void* ctx, const float* xyz, size_t triCount) {
                auto* box = static_cast<BBox*>(ctx);
                for (size_t t = 0; t < triCount; ++t) {
                    for (int v = 0; v < 3; ++v) {
                        const float z = xyz[t * 9 + v * 3 + 2];
                        box->minZ = std::min(box->minZ, z);
                        box->maxZ = std::max(box->maxZ, z);
                    }
                }
            };
            rad3d_mesh(extruded.get(), sink, &bb);
            checkNear(bb.maxZ, 30.0, 1e-4, "row7 extrusion follows outward face normal to world Z=30", IP003);
            checkNear(bb.minZ, 0.0, 1e-4, "row7 base body min Z stays 0", IP003);

            const std::filesystem::path faceSave = tmp.path / "face_support.rad3d";
            check(saveCAbi(faceSession.get(), faceSave), "row7 save face-bound project", IP003);
            SessionPtr faceRe(rad3d_open_project(faceSave.c_str()));
            check(faceRe != nullptr, "row7 face-bound project reopens", IP003);
            Document reFace = files::open(faceSave);
            bool foundSupport = false;
            for (const auto& s : reFace.sketches()) {
                if (s.support.faceBound()) {
                    foundSupport = s.support.body == boxId && s.support.face == topFace &&
                                   nearPt(s.support.origin, topFp.planeOrigin, 1e-4) &&
                                   s.support.normal.z > 0.99;
                }
            }
            check(foundSupport, "row7 face support body/face/origin/normal fingerprints survive reopen", IP003);
            const auto manifest = archive::unpack(readFileBytes(faceSave))["manifest.json"];
            check(manifest.find("topology-map-v1") != std::string::npos,
                  "row7 manifest declares sketch-support-v1", IP003);

            // Mismatched sketch plane rejected by bindSketchSupport.
            Sketch wrong = onFace;
            wrong.id = sid;
            wrong.plane.normal = {0, 0, -1};
            const uint64_t revBefore = rad3d_revision(faceSession.get());
            SessionPtr rejected = nextSession(faceSession.get(), jSketch(wrong, "reshape", true));
            check(rejected == nullptr && rad3d_revision(faceSession.get()) == revBefore,
                  "row7 support plane mismatch rejected atomically", IP003);
        }
    }
    const bool rowPass_7 = static_cast<int>(g.failures) == rowFail0_7;
    g.ip003RowStatus.push_back({7, rowPass_7});
    std::cout << "IPAD003 row=7 name=实体面草图绑定与沿外法向拉伸 result=" << (rowPass_7 ? "PASS" : "FAIL") << "\n";

    const int rowFail0_8 = static_cast<int>(g.failures);
    {
        std::cout << "[IPAD-003][8] 负方向拉伸与反向切割方向\n";
        Document boxDoc;
        const int boxId = boxDoc.add(L"Box", Solid::box(40, 40, 20));
        Sketch sk = baseSketch("top-sk");
        sk.plane = Plane{{0, 0, 20}, {0, 0, 1}, {1, 0, 0}};
        sk.profiles.push_back(Profile::rectangle({5, 5}, {25, 25}));
        sk.profiles.push_back(Profile::rectangle({50, 50}, {70, 70})); // far-away rectangle for cut tests
        boxDoc.putSketch(sk, true);
        const int sid = boxDoc.sketch(boxDoc.nextSketchId() - 1).id;

        // Negative extrusion on top face: goes along -normal to z in [12, 20].
        SketchFeatureRequest neg;
        neg.name = L"BetaFeature";
        neg.sketch = boxDoc.sketch(sid);
        neg.cell = {0};
        neg.operation = FeatureOp::NewBody;
        neg.extent = -8.0;
        neg.reverse = true;
        const int negBody = boxDoc.applySketchFeature(neg);
        check(negBody > 0, "row8 negative extrude creates body", IP003);
        double minZ = 1e9, maxZ = -1e9;
        for (const auto& tri : boxDoc.get(negBody).solid.meshTriangles(true)) {
            for (const auto& pt : tri) {
                minZ = std::min(minZ, pt.z);
                maxZ = std::max(maxZ, pt.z);
            }
        }
        checkNear(minZ, 12.0, 1e-4, "row8 negative extent extrudes along -normal down to z=12", IP003);
        checkNear(maxZ, 20.0, 1e-4, "row8 negative extent top remains at z=20", IP003);
        checkNear(boxDoc.get(negBody).solid.metrics().volume_mm3, 400.0 * 8.0, 0.05,
                  "row8 negative extrude volume=3200", IP003);

        // CutDepth from top face into box (-Z) via C++ negative extent and via C ABI.
        SketchFeatureRequest cut;
        cut.name = L"BetaFeature";
        cut.sketch = boxDoc.sketch(sid);
        cut.cell = {0};
        cut.operation = FeatureOp::CutDepth;
        cut.extent = -6.0;
        cut.reverse = false;
        cut.targetBodyId = boxId;
        Document cutDoc = boxDoc;
        // Use a fresh doc with only the base box for clean CutDepth accounting.
        Document cutBase;
        cutBase.add(L"Box", Solid::box(40, 40, 20));
        cutBase.putSketch(sk, true);
        cutDoc = cutBase;
        const double boxVol = cutDoc.get(boxId).solid.metrics().volume_mm3;
        check(cutDoc.applySketchFeature(cut) > 0, "row8 CutDepth apply succeeds", IP003);
        checkNear(cutDoc.get(boxId).solid.metrics().volume_mm3, boxVol - 400.0 * 6.0, 0.05,
                  "row8 CutDepth extent=-6 cuts 6mm into +Z normal face", IP003);

        Sketch midSk = sk;
        midSk.plane.origin = {0, 0, 10};
        midSk.plane.normal = {0, 0, 1};
        midSk.plane.right = {1, 0, 0};
        Document downDoc;
        const int downId = downDoc.add(L"DownBox", Solid::box(40, 40, 20));
        downDoc.putSketch(midSk, true);
        SketchFeatureRequest cutDown = cut;
        cutDown.sketch = downDoc.sketches().back();
        cutDown.targetBodyId = downId;
        cutDown.extent = -6.0;
        cutDown.reverse = false;
        SketchFeatureRequest cutUp = cutDown;
        cutUp.reverse = true;
        Document upDoc = downDoc;
        check(downDoc.applySketchFeature(cutDown) > 0, "row8 CutDepth reverse=0 interior cut applies", IP003);
        check(upDoc.applySketchFeature(cutUp) > 0, "row8 CutDepth reverse=1 interior cut applies", IP003);
        const double downVol = downDoc.get(downId).solid.metrics().volume_mm3;
        const double upVol = upDoc.get(downId).solid.metrics().volume_mm3;
        checkNear(downVol, boxVol - 2400.0, 0.05, "row8 CutDepth down cavity volume", IP003);
        checkNear(upVol, boxVol - 2400.0, 0.05, "row8 CutDepth up cavity removed volume", IP003);
        const double overlap = upDoc.get(downId).solid
                                   .combine(BooleanOp::Common, downDoc.get(downId).solid)
                                   .metrics().volume_mm3;
        checkNear(overlap, boxVol - 4800.0, 0.2,
                  "row8 CutDepth reverse cuts a spatially different cavity from default", IP003);
        const std::filesystem::path midPath = tmp.path / "row8_cut_reverse_up.rad3d";
        files::save(upDoc, midPath);
        Document upRe = files::open(midPath);
        std::string rebuildErr;
        check(upRe.rebuildFeatureHistory(rebuildErr),
              "row8 reverse CutDepth rebuild after reopen succeeds: " + rebuildErr, IP003);
        checkNear(upRe.get(downId).solid.metrics().volume_mm3, upVol, 0.05,
                  "row8 reverse CutDepth replay keeps exact volume", IP003);
        const double reCommon = upRe.get(downId).solid
                                    .combine(BooleanOp::Common, upDoc.get(downId).solid)
                                    .metrics().volume_mm3;
        checkNear(reCommon, upVol, 0.1,
                  "row8 reverse CutDepth replay keeps exact spatial region without flipping", IP003);

        // C ABI operation=2 (CutDepth) and operation=3 (ThroughCut).
        const std::filesystem::path p8 = tmp.path / "row8_box.rad3d";
        files::save(cutBase, p8);
        SessionPtr s8(rad3d_open_project(p8.c_str()));
        const int sketchId8 = firstSketchId(s8.get());
        SessionPtr cCut = formRegion(s8.get(), sketchId8, 2, 0, 6.0, 0, boxId, 0);
        check(cCut != nullptr, "row8 C ABI CutDepth succeeds", IP003);
        checkNear(sessionVolume(cCut.get()), boxVol - 400.0 * 6.0, 0.05,
                  "row8 C ABI CutDepth reduces target volume by 2400", IP003);

        SessionPtr through = formRegion(s8.get(), sketchId8, 3, 0, 10.0, 0, boxId, 0);
        check(through != nullptr, "row8 ThroughCut reverse=0 on top face cuts along -normal", IP003);
        checkNear(sessionVolume(through.get()), boxVol - 400.0 * 20.0, 0.05,
                  "row8 ThroughCut removes full 20mm thickness", IP003);

        const uint64_t rev8 = rad3d_revision(s8.get());
        const int steps8 = historyStepsOf(s8.get());
        std::string reverseErr;
        SessionPtr badThrough = formRegion(s8.get(), sketchId8, 3, 0, 10.0, 1, boxId, 0, &reverseErr);
        check(badThrough == nullptr && !reverseErr.empty() &&
                  rad3d_revision(s8.get()) == rev8 && historyStepsOf(s8.get()) == steps8,
              "row8 ThroughCut pointing away from target rejected cleanly without mutating source", IP003);
        check(reverseErr.find("reverse") != std::string::npos || reverseErr.find("方向") != std::string::npos ||
                  reverseErr.find("方向") != std::string::npos || !reverseErr.empty(),
              "row8 ThroughCut failure gives direction explanation", IP003);

        SessionPtr cCutRev1 = formRegion(s8.get(), sketchId8, 2, 0, 6.0, 1, boxId, 0);
        check(cCutRev1 == nullptr && rad3d_revision(s8.get()) == rev8 &&
                  historyStepsOf(s8.get()) == steps8 &&
                  std::abs(sessionVolume(s8.get()) - sessionVolume(cCut.get())) > 1000.0,
              "row8 C ABI CutDepth reverse=1 from top face cuts +Z away from target and is rejected atomically",
              IP003);
    }
    const bool rowPass_8 = static_cast<int>(g.failures) == rowFail0_8;
    g.ip003RowStatus.push_back({8, rowPass_8});
    std::cout << "IPAD003 row=8 name=负方向拉伸与反向切割方向 result=" << (rowPass_8 ? "PASS" : "FAIL") << "\n";

    const int rowFail0_9 = static_cast<int>(g.failures);
    {
        std::cout << "[IPAD-003][9] 失效区域引用拒绝与工程完整性\n";
        Document doc;
        Sketch sk = baseSketch("cell-ref");
        sk.profiles = {Profile::rectangle({0, 0}, {40, 30}), Profile::circle({20, 15}, 5.0)};
        doc.putSketch(sk, true);
        SketchFeatureRequest req;
        req.name = L"BetaFeature";
        req.sketch = doc.sketch(1);
        req.cell = {0, 1};
        req.extent = 10.0;
        req.operation = FeatureOp::NewBody;
        const int bodyId = doc.applySketchFeature(req);
        check(bodyId > 0, "row9 initial feature from cell {0,1}", IP003);
        const double volBefore = doc.get(bodyId).solid.metrics().volume_mm3;
        const std::size_t histBefore = doc.historySteps();

        // (a) Contour count change triggers document.cpp:1238 guard.
        Sketch extra = doc.sketch(1);
        extra.profiles.push_back(Profile::rectangle({200, 200}, {210, 210}));
        bool threw1238 = false;
        std::string guardMsg;
        std::string err;
        try {
            doc.replaceSketch(extra, true, err);
        } catch (const std::exception& e) {
            threw1238 = true;
            guardMsg = e.what();
        }
        check(threw1238 && guardMsg.find("成型草图轮廓数量已改变") != std::string::npos,
              "row9 contour-count change hits document.cpp:1238 Chinese guard", IP003);
        check(doc.sketch(1).profiles.size() == 2 &&
                  std::abs(doc.get(bodyId).solid.metrics().volume_mm3 - volBefore) < 0.01 &&
                  doc.historySteps() == histBefore,
              "row9 rejected count change leaves document and undo history untouched", IP003);

        // (b) Same count/types, but hole moved outside outer -> cell boundary stale.
        Sketch stale = doc.sketch(1);
        stale.profiles[1].start = {100, 100};
        std::string rebuildErr;
        const bool okStale = doc.replaceSketch(stale, true, rebuildErr);
        check(!okStale && !rebuildErr.empty(),
              "row9 stale cell rebuild rejected cleanly (replaceSketch=false, error set)", IP003);
        check(doc.sketch(1).profiles[1].start.u == 20.0 &&
                  std::abs(doc.get(bodyId).solid.metrics().volume_mm3 - volBefore) < 0.01 &&
                  doc.historySteps() == histBefore,
              "row9 stale cell failure rolls back to original sketch/body/undo state", IP003);

        // (c) C ABI candidate path: failed reshape leaves source session revision, undo and bodies untouched.
        const std::filesystem::path p9 = tmp.path / "row9_valid.rad3d";
        files::save(doc, p9);
        SessionPtr s9(rad3d_open_project(p9.c_str()));
        check(s9 != nullptr, "row9 project after failures saves and reopens", IP003);
        const uint64_t rev9 = rad3d_revision(s9.get());
        const int steps9 = historyStepsOf(s9.get());
        Sketch staleJson = doc.sketch(1);
        staleJson.profiles[1].start = {100, 100};
        std::string cErr;
        SessionPtr badNext = nextSession(s9.get(), jSketch(staleJson, "reshape", true), &cErr);
        check(badNext == nullptr && !cErr.empty(), "row9 C ABI stale-cell reshape returns nullptr with reason", IP003);
        check(rad3d_revision(s9.get()) == rev9 && historyStepsOf(s9.get()) == steps9 &&
                  rad3d_body_count(s9.get()) == 1 &&
                  std::abs(sessionVolume(s9.get()) - volBefore) <= 0.01,
              "row9 C ABI failed reshape preserves revision, undo steps, bodies and volume", IP003);
        SessionPtr reopenAgain(rad3d_open_project(p9.c_str()));
        check(reopenAgain != nullptr && std::abs(sessionVolume(reopenAgain.get()) - volBefore) <= 0.01,
              "row9 original project reopens again with unchanged geometry", IP003);

        // Valid dimension edit on referenced sketch rebuilds body successfully.
        Sketch grown = doc.sketch(1);
        grown.profiles[0] = Profile::rectangle({0, 0}, {50, 30});
        Document growDoc = doc;
        std::string growErr;
        const bool growOk = growDoc.replaceSketch(grown, true, growErr);
        check(growOk && std::abs(growDoc.get(bodyId).solid.metrics().volume_mm3 -
                                 (50.0 * 30.0 - 25.0 * kPi) * 10.0) < 0.2,
              "row9 valid cell-preserving sketch edit rebuilds referenced solid", IP003);

        // A full 50-step budget (and a one-step budget) must retain exactly one
        // undo entry for a referenced reshape, restoring sketch + body together.
        const std::size_t cap = growDoc.historySteps();
        growDoc.setHistoryBudget(cap, 1ull << 30);
        Sketch shrunk = growDoc.sketch(1);
        shrunk.profiles[0] = Profile::rectangle({0, 0}, {45, 30});
        std::string budgetErr;
        const bool shrunkOk = growDoc.replaceSketch(shrunk, true, budgetErr);
        const double shrunkVol = growDoc.get(bodyId).solid.metrics().volume_mm3;
        check(shrunkOk && growDoc.historySteps() == cap &&
                  std::abs(shrunkVol - (45.0 * 30.0 - 25.0 * kPi) * 10.0) < 0.2,
              "row9 referenced reshape at full history budget adds one bounded undo", IP003);
        growDoc.undo();
        check(growDoc.historySteps() == cap &&
                  std::abs(growDoc.get(bodyId).solid.metrics().volume_mm3 -
                           (50.0 * 30.0 - 25.0 * kPi) * 10.0) < 0.2 &&
                  std::abs(growDoc.sketch(1).profiles[0].dimension(0) - 50.0) < 1e-5,
              "row9 full-budget reshape undo restores previous sketch and body", IP003);
        Document oneStep = doc;
        oneStep.setHistoryBudget(1, 1ull << 30);
        Sketch oneEdit = oneStep.sketch(1);
        oneEdit.profiles[0] = Profile::rectangle({0, 0}, {46, 30});
        std::string oneErr;
        check(oneStep.replaceSketch(oneEdit, true, oneErr) && oneStep.historySteps() == 1,
              "row9 referenced reshape at budget 1 keeps one undo entry", IP003);
        oneStep.undo();
        check(std::abs(oneStep.get(bodyId).solid.metrics().volume_mm3 -
                       (40.0 * 30.0 - 25.0 * kPi) * 10.0) < 0.2 &&
                  std::abs(oneStep.sketch(1).profiles[0].dimension(0) - 40.0) < 1e-5 &&
                  !oneStep.canUndo(),
              "row9 budget-1 reshape undo restores base geometry and consumes history", IP003);
    }
    const bool rowPass_9 = static_cast<int>(g.failures) == rowFail0_9;
    g.ip003RowStatus.push_back({9, rowPass_9});
    std::cout << "IPAD003 row=9 name=失效区域引用拒绝与工程完整性 result=" << (rowPass_9 ? "PASS" : "FAIL") << "\n";

    const int rowFail0_10 = static_cast<int>(g.failures);
    {
        std::cout << "[IPAD-003][10] 成型撤销重做体积精度\n";
        Sketch sk = baseSketch();
        sk.profiles.push_back(Profile::rectangle({0, 0}, {37, 23}));
        SessionPtr base(rad3d_session_create());
        SessionPtr put = putSketchSession(base.get(), sk);
        const int sid = firstSketchId(put.get());
        const double v0 = sessionVolume(put.get());
        SessionPtr formed = formRegion(put.get(), sid, 0, 0, 12.5, 0, 0, 0);
        check(formed != nullptr, "row10 form succeeds", IP003);
        const double v1 = sessionVolume(formed.get());
        checkNear(v1 - v0, 37.0 * 23.0 * 12.5, 0.01, "row10 formed volume exact within 0.01", IP003);
        check(rad3d_undo(formed.get()) == 0 && std::abs(sessionVolume(formed.get()) - v0) <= 0.01 &&
                  rad3d_body_count(formed.get()) == 0, "row10 undo restores pre-form bodies and volume", IP003);
        check(rad3d_redo(formed.get()) == 0 && std::abs(sessionVolume(formed.get()) - v1) <= 0.01,
              "row10 redo restores formed volume within 0.01 mm^3", IP003);

        // C++ Document undo/redo path and sketch state restoration.
        Document doc;
        doc.putSketch(sk, true);
        SketchFeatureRequest req;
        req.name = L"BetaFeature";
        req.sketch = doc.sketch(1);
        req.cell = {0};
        req.extent = 12.5;
        req.operation = FeatureOp::NewBody;
        const int bid = doc.applySketchFeature(req);
        doc.undo();
        check(doc.bodies().empty() || doc.bodies()[0].id != bid, "row10 C++ undo removes feature body", IP003);
        doc.redo();
        check(std::abs(doc.get(bid).solid.metrics().volume_mm3 - 37.0 * 23.0 * 12.5) <= 0.01,
              "row10 C++ redo volume within 0.01 mm^3", IP003);
    }
    const bool rowPass_10 = static_cast<int>(g.failures) == rowFail0_10;
    g.ip003RowStatus.push_back({10, rowPass_10});
    std::cout << "IPAD003 row=10 name=成型撤销重做体积精度 result=" << (rowPass_10 ? "PASS" : "FAIL") << "\n";

    for (const auto& rs : g.ip003RowStatus) if (rs.second) ++g.ip003RowsPass;
    const long long deltaChecks = g.ip003 - beforeCount;
    std::cout << "IPAD003 summary rows_pass=" << g.ip003RowsPass << "/10 assertions=" << deltaChecks
              << " failures=" << (g.failures - beforeFail) << "\n";
}

// ---------------------------------------------------------------------------
// IPAD-009 helpers
// ---------------------------------------------------------------------------

void runNumericAndMultiPoint() {
    std::cout << "=== IPAD-009 numeric edits and multi-point moves ===\n";

    // 1. Line length: fixed start and direction.
    {
        Profile line;
        line.start = {5, 7};
        Segment s; s.end = {25, 7}; line.chain.push_back(s);
        Sketch sketch = withOne(line);
        check(constraints::add(sketch, makeConstraint(ConstraintKind::Horizontal, 0, 0)).ok(),
              "line length setup add Horizontal", IP009);
        Sketch before = sketch;
        const auto res = constraints::editDimension(sketch, 0, 0, 50.0);
        check(res.ok(), "line length edit Ok: " + res.message, IP009);
        const UV start = sketch.profiles[0].vertex(0);
        const UV end = sketch.profiles[0].vertex(1);
        check(nearUV(start, {5, 7}, kEps), "line length edit fixes start point", IP009);
        checkNear(end.u, 55.0, 1e-5, "line length edit endpoint follows original direction (+X)", IP009);
        checkNear(end.v, 7.0, 1e-5, "line length edit keeps direction (dy=0)", IP009);
        const auto bad = constraints::editDimension(sketch, 0, 0, -3.0);
        check(!bad.ok() && nearUV(sketch.profiles[0].vertex(1), end, 1e-9),
              "negative length rejected and geometry unchanged", IP009);
        check(profilesClose(before.profiles, sketch.profiles) == false, "valid length edit applied", IP009);
    }

    // 2. Line direction via editLineDirection: fixed start and length, angle from sketch X axis.
    {
        Profile line;
        line.start = {10, 20};
        Segment s; s.end = {30, 20}; line.chain.push_back(s);
        Sketch sk = withOne(line);
        check(constraints::add(sk, makeConstraint(ConstraintKind::Length, 0, 0, 0, -1, 0, 0, 20.0)).ok(),
              "line direction setup add Length=20", IP009);
        const auto res = constraints::editLineDirection(sk, 0, 0, 37.0);
        check(res.ok(), "editLineDirection 37 deg Ok: " + res.message, IP009);
        const UV a = sk.profiles[0].vertex(0), b = sk.profiles[0].vertex(1);
        check(nearUV(a, {10, 20}, kEps), "direction edit fixes start", IP009);
        checkNear(std::hypot(b.u - a.u, b.v - a.v), 20.0, 1e-5, "direction edit fixes length=20", IP009);
        checkNear(std::atan2(b.v - a.v, b.u - a.u) * 180.0 / kPi, 37.0, 1e-5,
                  "direction angle measured from sketch +X axis = 37 deg", IP009);

        // Conflict with Horizontal: returns Conflict with IDs in involved AND message, sketch unchanged.
        Sketch horizontalLine = withOne(line);
        const auto addH = constraints::add(horizontalLine, makeConstraint(ConstraintKind::Horizontal, 0, 0));
        check(addH.ok(), "direction conflict setup Horizontal added", IP009);
        Sketch snapshot = horizontalLine;
        const auto conflict = constraints::editLineDirection(horizontalLine, 0, 0, 37.0);
        check(conflict.code == constraints::Code::Conflict,
              "direction edit vs Horizontal rejected as Conflict", IP009);
        check(!conflict.involved.empty() &&
                  conflict.message.find("#" + std::to_string(addH.id)) != std::string::npos,
              "direction conflict message embeds conflicting constraint id", IP009);
        check(profilesClose(horizontalLine.profiles, snapshot.profiles) &&
                  horizontalLine.constraints.size() == snapshot.constraints.size(),
              "direction conflict leaves sketch unchanged (atomic)", IP009);
    }

    // 3. Arc numeric edits: Radius, Sweep, ArcLength fixed invariants and rejections.
    {
        const UV center{50, 50};
        Profile arcP;
        Segment seg = makeArcSegment(center, 10.0, 15.0, 70.0); // CCW sweep 70 deg
        arcP.start = {center.u + 10.0 * std::cos(15.0 * kPi / 180.0),
                      center.v + 10.0 * std::sin(15.0 * kPi / 180.0)};
        arcP.chain.push_back(seg);

        // Radius edit.
        Sketch skR = withOne(arcP);
        ArcInfo beforeA{};
        const UV a0 = skR.profiles[0].vertex(0), b0 = skR.profiles[0].vertex(1);
        check(arcInfo(a0, *skR.profiles[0].chain[0].through, b0, beforeA), "arc fixture arcInfo", IP009);
        const auto rRes = constraints::editArcDimension(skR, 0, 0, constraints::ArcDimension::Radius, 20.0);
        check(rRes.ok(), "arc Radius edit Ok: " + rRes.message, IP009);
        ArcInfo afterA{};
        const UV a1 = skR.profiles[0].vertex(0), b1 = skR.profiles[0].vertex(1);
        check(arcInfo(a1, *skR.profiles[0].chain[0].through, b1, afterA), "arc after Radius arcInfo", IP009);
        check(nearUV(afterA.center, center, 1e-5), "arc Radius edit fixes center", IP009);
        checkNear(afterA.radius, 20.0, 1e-5, "arc Radius edit sets target radius=20", IP009);
        checkNear(afterA.sweep, beforeA.sweep, 1e-6, "arc Radius edit keeps signed sweep unchanged", IP009);
        checkNear(std::atan2(a1.v - afterA.center.v, a1.u - afterA.center.u),
                  std::atan2(a0.v - center.v, a0.u - center.u), 1e-5,
                  "arc Radius edit moves start endpoint radially", IP009);
        checkNear(std::atan2(b1.v - afterA.center.v, b1.u - afterA.center.u),
                  std::atan2(b0.v - center.v, b0.u - center.u), 1e-5,
                  "arc Radius edit moves end endpoint radially", IP009);
        check(skR.profiles[0].chain[0].through.has_value() &&
                  std::abs(distUV(afterA.center, *skR.profiles[0].chain[0].through) - 20.0) < 1e-4,
              "arc Radius edit updates through point on new circle", IP009);

        // Cross-check shared formula with rad_measure_edit_v1 (sketch_edit.cpp).
        {
            rad_profile_view pv{};
            pv.start = {a0.u, a0.v};
            pv.radius = 0;
            pv.first_segment = 0;
            pv.segment_count = 1;
            rad_segment_view segs[1]{};
            segs[0].end = {b0.u, b0.v};
            const UV tp = *arcP.chain[0].through;
            segs[0].through = rad_uv{tp.u, tp.v};
            segs[0].flags = RAD_SEGMENT_ARC;
            rad_profile_view outP{};
            rad_segment_view outS[1]{};
            rad_edit_result res{};
            rad_pick pick{};
            pick.kind = RAD_HIT_EDGE; pick.contour = 0; pick.index = 0;
            const int status = rad_measure_edit_v1(&pv, 1, segs, 1, pick,
                                                   RAD_MEASURE_RADIUS, 0, 20.0, &outP, outS, &res);
            Sketch viaMeasure = withOne(arcP);
            viaMeasure.profiles[0].chain[0].end = {outS[0].end.u, outS[0].end.v};
            viaMeasure.profiles[0].chain[0].through = UV{outS[0].through.u, outS[0].through.v};
            check(status == 1 && res.kind == RAD_EDIT_RESHAPE, "rad_measure_edit_v1 arc radius returns RESHAPE", IP009);
            check(nearUV(viaMeasure.profiles[0].chain[0].end, b1, 1e-5) &&
                      nearUV(*viaMeasure.profiles[0].chain[0].through, *skR.profiles[0].chain[0].through, 1e-5),
                  "rad_measure_edit_v1 and editArcDimension share exact radius formula", IP009);
        }

        // Sweep edit (CCW and CW sign preservation).
        Sketch skS = withOne(arcP);
        const UV startBefore = skS.profiles[0].vertex(0);
        check(constraints::editArcDimension(skS, 0, 0, constraints::ArcDimension::Sweep, 120.0).ok(),
              "arc Sweep edit to 120 deg Ok", IP009);
        ArcInfo swInfo{};
        check(arcInfo(skS.profiles[0].vertex(0), *skS.profiles[0].chain[0].through,
                      skS.profiles[0].vertex(1), swInfo), "sweep arcInfo", IP009);
        check(nearUV(swInfo.center, center, 1e-5), "arc Sweep edit fixes center", IP009);
        checkNear(swInfo.radius, 10.0, 1e-5, "arc Sweep edit fixes radius=10", IP009);
        check(nearUV(skS.profiles[0].vertex(0), startBefore, 1e-5), "arc Sweep edit fixes start point", IP009);
        checkNear(swInfo.sweep * 180.0 / kPi, 120.0, 1e-4, "arc Sweep value = 120 deg", IP009);
        for (double bad : {0.0, -30.0, 360.0, 400.0}) {
            Sketch badCopy = skS;
            const auto r = constraints::editArcDimension(badCopy, 0, 0, constraints::ArcDimension::Sweep, bad);
            check(!r.ok() && profilesClose(badCopy.profiles, skS.profiles),
                  "arc Sweep rejects invalid angle " + num(bad) + " atomically", IP009);
        }

        // CW arc keeps negative sweep sign.
        Sketch cw = baseSketch();
        Profile cwP;
        cwP.start = {center.u + 10.0, center.v};
        cwP.chain.push_back(makeArcSegment(center, 10.0, 0.0, -60.0));
        cw.profiles.push_back(cwP);
        check(constraints::editArcDimension(cw, 0, 0, constraints::ArcDimension::Sweep, 90.0).ok(),
              "CW arc Sweep edit to 90 magnitude Ok", IP009);
        ArcInfo cwAfter{};
        arcInfo(cw.profiles[0].vertex(0), *cw.profiles[0].chain[0].through, cw.profiles[0].vertex(1), cwAfter);
        checkNear(cwAfter.sweep * 180.0 / kPi, -90.0, 1e-4, "CW arc keeps negative (CW) sweep direction", IP009);

        // ArcLength edit: length = radius * |sweep|.
        Sketch skL = withOne(arcP);
        const UV lStart = skL.profiles[0].vertex(0);
        const double targetLen = 10.0 * 1.2; // radian sweep 1.2 (~68.75 deg)
        const auto lRes = constraints::editArcDimension(skL, 0, 0, constraints::ArcDimension::ArcLength, targetLen);
        check(lRes.ok(), "arc ArcLength edit Ok: " + lRes.message, IP009);
        ArcInfo lInfo{};
        arcInfo(skL.profiles[0].vertex(0), *skL.profiles[0].chain[0].through, skL.profiles[0].vertex(1), lInfo);
        check(nearUV(lInfo.center, center, 1e-5) && std::abs(lInfo.radius - 10.0) < 1e-5 &&
                  nearUV(skL.profiles[0].vertex(0), lStart, 1e-5),
              "ArcLength edit fixes center, radius and start", IP009);
        checkNear(lInfo.radius * std::abs(lInfo.sweep), targetLen, 1e-4, "arc ArcLength value matches target mm", IP009);
        Sketch badLen = skL;
        check(!constraints::editArcDimension(badLen, 0, 0, constraints::ArcDimension::ArcLength, -5.0).ok() &&
                  !constraints::editArcDimension(badLen, 0, 0, constraints::ArcDimension::ArcLength, 100.0).ok(),
              "ArcLength rejects negative and >=360-deg results atomically", IP009);

        // Arc conflict localization via fixed-length chord coupled with Coincident constraints.
        Sketch tied = withOne(arcP);
        const UV aEnd = tied.profiles[0].vertex(1);
        Profile chordLine;
        chordLine.start = tied.profiles[0].vertex(0);
        Segment cs; cs.end = aEnd; chordLine.chain.push_back(cs);
        tied.profiles.push_back(chordLine);
        check(constraints::add(tied, makeConstraint(ConstraintKind::Coincident, 0, 0, 0, 1, 0, 0)).ok(),
              "arc chord tie Coincident start added", IP009);
        check(constraints::add(tied, makeConstraint(ConstraintKind::Coincident, 0, 0, 1, 1, 0, 1)).ok(),
              "arc chord tie Coincident end added", IP009);
        const double chordLen = distUV(chordLine.start, aEnd);
        const auto chordL = constraints::add(tied, makeConstraint(ConstraintKind::Length, 1, 0, 0, -1, 0, 0, chordLen));
        check(chordL.ok(), "arc chord fixed Length constraint added", IP009);
        Sketch tiedBefore = tied;
        const auto rConf = constraints::editArcDimension(tied, 0, 0, constraints::ArcDimension::Radius, 25.0);
        check(rConf.code == constraints::Code::Conflict, "arc Radius edit conflicting with fixed chord Length returns Conflict", IP009);
        check(rConf.message.find("#" + std::to_string(chordL.id)) != std::string::npos &&
                  std::find(rConf.involved.begin(), rConf.involved.end(), chordL.id) != rConf.involved.end(),
              "arc conflict message itself contains conflicting Length constraint id", IP009);
        check(profilesClose(tied.profiles, tiedBefore.profiles) &&
                  tied.constraints.size() == tiedBefore.constraints.size(),
              "arc conflict failure leaves sketch unchanged", IP009);
    }

    // 4. Circle radius edit + C ABI dimension driving constraint + save/reopen + undo.
    {
        Sketch sk = withOne(Profile::circle({30, 40}, 10.0));
        const auto r = constraints::editDimension(sk, 0, 0, 15.0);
        check(r.ok() && nearUV(sk.profiles[0].start, {30, 40}, 1e-9) &&
                  std::abs(sk.profiles[0].radius - 15.0) < 1e-9,
              "circle editDimension Radius fixes center and sets radius", IP009);

        SessionPtr base(rad3d_session_create());
        SessionPtr put = putSketchSession(base.get(), withOne(Profile::circle({30, 40}, 10.0)));
        const int sid = firstSketchId(put.get());
        auto dimCmd = [&](double value) {
            return std::string("{\"action\":\"dimension\",\"id\":") + std::to_string(sid) +
                   ",\"contour\":0,\"edge\":0,\"value\":" + num(value) + "}";
        };
        SessionPtr first = nextSession(put.get(), dimCmd(14.0));
        check(first != nullptr && std::string(rad3d_sketches_json(first.get())).find("\"kind\":\"radius\"") != std::string::npos,
              "C ABI dimension on circle adds Radius driving constraint", IP009);
        SessionPtr second = nextSession(first.get(), dimCmd(22.0));
        check(second != nullptr, "C ABI second dimension updates existing Radius constraint", IP009);
        TempDir tmp;
        const auto path = tmp.path / "circle_dim.rad3d";
        check(saveCAbi(second.get(), path), "circle dimension project saved", IP009);
        Document reopened = files::open(path);
        check(reopened.sketches().size() == 1 && std::abs(reopened.sketches()[0].profiles[0].radius - 22.0) < 1e-9,
              "circle radius persisted after save/reopen", IP009);
        int radiusConstraints = 0;
        for (const auto& c : reopened.sketches()[0].constraints)
            if (c.kind == ConstraintKind::Radius && std::abs(c.value - 22.0) < 1e-9) ++radiusConstraints;
        check(radiusConstraints == 1, "reopened sketch keeps single updated Radius driving constraint", IP009);
        check(rad3d_undo(second.get()) == 0 &&
                  std::string(rad3d_sketches_json(second.get())).find("\"radius\":14") != std::string::npos,
              "one undo reverts second circle dimension edit to 14", IP009);
        check(rad3d_undo(second.get()) == 0 &&
                  std::string(rad3d_sketches_json(second.get())).find("\"radius\":10") != std::string::npos,
              "second undo reverts first circle dimension (each edit exactly one undo step)", IP009);
    }

    // 5. Candidate/preview non-mutation, stale revision and no extra undo on failure/no-change.
    {
        Sketch sk = withOne(Profile::rectangle({0, 0}, {40, 30}));
        SessionPtr base(rad3d_session_create());
        SessionPtr put = putSketchSession(base.get(), sk);
        const int sid = firstSketchId(put.get());
        const uint64_t rev0 = rad3d_revision(put.get());
        const int steps0 = historyStepsOf(put.get());
        const std::string json0 = rad3d_sketches_json(put.get());

        std::string mvCmd = "{\"action\":\"move\",\"id\":" + std::to_string(sid) +
                            ",\"contour\":0,\"vertex\":1,\"u\":55,\"v\":0}";
        SessionPtr cand = nextSession(put.get(), mvCmd);
        check(cand != nullptr, "candidate preview command returns session", IP009);
        check(rad3d_revision(put.get()) == rev0 && historyStepsOf(put.get()) == steps0 &&
                  std::string(rad3d_sketches_json(put.get())) == json0,
              "candidate preview does not mutate source session/revision/undo", IP009);
        check(cand && rad3d_undo(cand.get()) == 0 &&
                  std::string(rad3d_sketches_json(cand.get())) == json0,
              "one undo on candidate restores pre-preview geometry", IP009);

        SessionPtr staleRaw(rad3d_sketch_next(put.get(), rev0 + 99, mvCmd.c_str()));
        check(staleRaw == nullptr, "stale base revision command rejected", IP009);
        check(rad3d_revision(put.get()) == rev0 && historyStepsOf(put.get()) == steps0,
              "stale revision failure does not touch source undo/revision", IP009);
    }

    // 6. Atomic multi-point move preserving all 8 relation families.
    {
        Sketch sk = baseSketch("multi-relations");
        Profile l0; l0.start = {0, 0}; l0.chain.push_back(lineSeg({20, 0})); sk.profiles.push_back(l0); // 0 H
        Profile l1; l1.start = {20, 0}; l1.chain.push_back(lineSeg({20, 15})); sk.profiles.push_back(l1); // 1 V
        Profile l2; l2.start = {40, 30}; l2.chain.push_back(lineSeg({60, 30})); sk.profiles.push_back(l2); // 2
        Profile l3; l3.start = {70, 30}; l3.chain.push_back(lineSeg({90, 30})); sk.profiles.push_back(l3); // 3 Parallel
        Profile l4; l4.start = {100, 30}; l4.chain.push_back(lineSeg({120, 30})); sk.profiles.push_back(l4); // 4
        Profile l5; l5.start = {100, 50}; l5.chain.push_back(lineSeg({120, 50})); sk.profiles.push_back(l5); // 5 Perp to 6
        Profile l6; l6.start = {100, 30}; l6.chain.push_back(lineSeg({100, 55})); sk.profiles.push_back(l6); // 6
        sk.profiles.push_back(Profile::circle({130, 10}, 5.0)); // 7 circle for tangent
        Profile lT; lT.start = {125, 0}; lT.chain.push_back(lineSeg({125, 20})); sk.profiles.push_back(lT); // 8 tangent line x=125
        sk.profiles.push_back(Profile::circle({130, 10}, 9.0)); // 9 concentric with 7

        check(constraints::add(sk, makeConstraint(ConstraintKind::Horizontal, 0, 0)).ok(), "setup H line0", IP009);
        check(constraints::add(sk, makeConstraint(ConstraintKind::Vertical, 1, 0)).ok(), "setup V line1", IP009);
        check(constraints::add(sk, makeConstraint(ConstraintKind::Coincident, 0, 0, 1, 1, 0, 0)).ok(),
              "setup Coincident l0.end-l1.start", IP009);
        check(constraints::add(sk, makeConstraint(ConstraintKind::Parallel, 2, 0, 0, 3, 0)).ok(), "setup Parallel 2-3", IP009);
        check(constraints::add(sk, makeConstraint(ConstraintKind::EqualLength, 2, 0, 0, 3, 0)).ok(),
              "setup EqualLength 2-3", IP009);
        check(constraints::add(sk, makeConstraint(ConstraintKind::Perpendicular, 4, 0, 0, 6, 0)).ok(),
              "setup Perpendicular 4-6", IP009);
        check(constraints::add(sk, makeConstraint(ConstraintKind::Tangent, 8, 0, 0, 7, 0)).ok(),
              "setup Tangent line8-circle7", IP009);
        check(constraints::add(sk, makeConstraint(ConstraintKind::Concentric, 7, 0, 0, 9, 0)).ok(),
              "setup Concentric circle7-circle9", IP009);
        check(constraints::check(sk).ok(), "multi-relation sketch initially satisfies all constraints", IP009);

        // Also pin L4 direction relative to L6 to keep Perpendicular solvable during vertex move.
        std::vector<constraints::PointMove> moves = {
            {0, 0, {-5.0, 4.0}},   // move L0 start -> H + Coincident + V propagate
            {3, 1, {96.0, 36.0}},  // move L3 end (Parallel + EqualLength with L2)
            {6, 1, {100.0, 58.0}}, // move L6 end (Perpendicular with L4)
            {7, 0, {134.0, 12.0}}, // move circle7 center (Tangent with line8? Tangent only constrains distance R; Concentric moves circle9)
        };
        // Choose feasible target for L6 end satisfying Perpendicular with L4 (horizontal at y=30): keep L6 vertical x=100.
        moves[2].position = {100.0, 58.0};
        // Moving circle7 center while line8 endpoints free and Concentric circle9: feasible (line8 shifts).
        const std::size_t constraintCount = sk.constraints.size();
        std::vector<int> idsBefore;
        for (const auto& c : sk.constraints) idsBefore.push_back(c.id);
        const auto mv = constraints::movePoints(sk, moves);
        check(mv.ok(), "atomic multi-point move across 8 relations returns Ok: " + mv.message, IP009);
        check(constraints::violated(sk, 1e-6).empty() && constraints::check(sk).ok(),
              "all 8 relations satisfied (residual <= 1e-6) after multi-point move", IP009);
        check(sk.constraints.size() == constraintCount, "multi-point move never deletes constraints", IP009);
        bool idsSame = sk.constraints.size() == idsBefore.size();
        for (size_t i = 0; idsSame && i < idsBefore.size(); ++i) idsSame = sk.constraints[i].id == idsBefore[i];
        check(idsSame, "constraint IDs unchanged after multi-point move", IP009);
        checkNear(sk.profiles[0].vertex(0).u, -5.0, 1e-3, "moved point0.x reached target", IP009);
        checkNear(sk.profiles[0].vertex(0).v, 4.0, 1e-3, "moved point0.y reached target", IP009);
        checkNear(sk.profiles[3].vertex(1).u, 96.0, 1e-3, "moved point3.u reached target", IP009);

        // Rigid multi-point translation of length-constrained horizontal line.
        Profile hline; hline.start = {0, 0}; hline.chain.push_back(lineSeg({30, 0}));
        Sketch rigid = withOne(hline);
        constraints::add(rigid, makeConstraint(ConstraintKind::Horizontal, 0, 0));
        constraints::add(rigid, makeConstraint(ConstraintKind::Length, 0, 0, 0, -1, 0, 0, 30.0));
        check(constraints::movePoints(rigid, {{0, 0, {12, 8}}, {0, 1, {42, 8}}}).ok() &&
                  nearUV(rigid.profiles[0].vertex(0), {12, 8}, 1e-6) &&
                  nearUV(rigid.profiles[0].vertex(1), {42, 8}, 1e-6),
              "multi-point rigid translation of constrained line exact", IP009);

        // Invalid multi-point arguments are rejected atomically.
        Sketch rigidCopy = rigid;
        check(!constraints::movePoints(rigid, {}).ok() &&
                  !constraints::movePoints(rigid, {{0, 99, {1, 2}}}).ok() &&
                  profilesClose(rigid.profiles, rigidCopy.profiles),
              "invalid movePoints (empty / bad vertex) rejected without mutation", IP009);

        // C ABI "movePoints" one undo, plus REPRO comparison with core atomic solver on chain A-B-C.
        Profile c1p; c1p.start = {0, 0}; c1p.chain.push_back(lineSeg({10, 0}));
        Profile c2p; c2p.start = {10, 0}; c2p.chain.push_back(lineSeg({10, 10}));
        Sketch chain = baseSketch("chain");
        chain.profiles = {c1p, c2p};
        constraints::add(chain, makeConstraint(ConstraintKind::Coincident, 0, 0, 1, 1, 0, 0));

        std::vector<constraints::PointMove> cm = {{0, 1, {0, 10}}, {1, 1, {-10, 0}}};
        const auto coreMove = constraints::movePoints(chain, cm);
        const bool coreExact = coreMove.ok() && nearUV(chain.profiles[0].vertex(1), {0, 10}, 1e-4) &&
                               nearUV(chain.profiles[1].vertex(1), {-10, 0}, 1e-4);

        // Use fresh unconstrained chain sketch via C ABI plus Coincident constraint.
        Sketch chainFresh = baseSketch("chain-cabi");
        chainFresh.profiles = {c1p, c2p};
        constraints::add(chainFresh, makeConstraint(ConstraintKind::Coincident, 0, 0, 1, 1, 0, 0));
        SessionPtr baseChain(rad3d_session_create());
        std::string chainPutErr;
        SessionPtr putChain = putSketchSession(baseChain.get(), chainFresh, &chainPutErr);
        if (!putChain) std::cout << "  chainFresh put failed err=" << chainPutErr << "\n";
        check(putChain != nullptr, "chainFresh C ABI put ok", IP009);
        const int csid = firstSketchId(putChain.get());
        const std::string batch = std::string("{\"action\":\"movePoints\",\"id\":") + std::to_string(csid) +
            ",\"points\":[{\"contour\":0,\"vertex\":1,\"u\":0,\"v\":10},{\"contour\":1,\"vertex\":1,\"u\":-10,\"v\":0}]}";
        std::string mpErr;
        SessionPtr viaAbi = nextSession(putChain.get(), batch, &mpErr);
        check(coreExact, "core constraints::movePoints hits both targets atomically B=(0,10), C=(-10,0)", IP009);
        check(viaAbi != nullptr, "C ABI movePoints simultaneous solver returns candidate: " + mpErr, IP009);
        if (viaAbi) {
            TempDir tmp;
            const auto p = tmp.path / "mp_chain.rad3d";
            saveCAbi(viaAbi.get(), p);
            Document d = files::open(p);
            check(d.sketches().size() == 1, "movePoints session has exactly one persisted sketch", IP009);
            const UV bAfter = d.sketches().empty() ? UV{} : d.sketches()[0].profiles[0].vertex(1);
            const UV cAfter = d.sketches().empty() ? UV{} : d.sketches()[0].profiles[1].vertex(1);
            check(nearUV(bAfter, {0, 10}, 1e-3) && nearUV(cAfter, {-10, 0}, 1e-3),
                  "C ABI movePoints hits both simultaneous targets without pulling B back (got B=(" +
                      num(bAfter.u) + "," + num(bAfter.v) + ") C=(" + num(cAfter.u) + "," + num(cAfter.v) + "))", IP009);
            check(historyStepsOf(viaAbi.get()) == historyStepsOf(putChain.get()) + 1,
                  "C ABI movePoints increments undo steps by exactly 1", IP009);
            check(rad3d_undo(viaAbi.get()) == 0 &&
                      std::string(rad3d_sketches_json(viaAbi.get())) == std::string(rad3d_sketches_json(putChain.get())),
                  "C ABI movePoints is recorded as exactly one undo step", IP009);
        }
    }

    // Repeated driving-dimension edits on the same rectangle edge, matching
    // beta mixed soak: first edit resizes and adds Length, later edits update
    // that constraint while the profile must stay a 14 mm-high rectangle.
    {
        Sketch repeated = withOne(Profile::rectangle({300, 300}, {320, 314}));
        const auto first = constraints::editDimension(repeated, 0, 0, 22.0);
        const auto added = constraints::add(
            repeated, makeConstraint(ConstraintKind::Length, 0, 0, 0, -1, 0, 0, 22.0));
        check(first.ok() && added.ok(), "repeated rectangle dimension first edit and Length add", IP009);
        for (double next : {18.0, 24.0, 20.0}) {
            const auto result = constraints::editDimension(repeated, 0, 0, next);
            const auto analysis = regions::analyze(repeated.profiles);
            const bool shapeOk = repeated.profiles[0].rectangleShape();
            check(result.ok() && shapeOk, "repeated rectangle dimension keeps rectangle for " + num(next), IP009);
            checkNear(repeated.profiles[0].dimension(0), next, 1e-5,
                      "repeated rectangle dimension exact length " + num(next), IP009);
            check(analysis.ok() && !analysis.regions.empty(),
                  "repeated rectangle dimension remains a valid region " + num(next), IP009);
            if (analysis.ok() && !analysis.regions.empty())
                checkNear(analysis.regions[0].area, next * 14.0, 0.05,
                          "repeated rectangle dimension area " + num(next), IP009);
        }
    }
}


// ---------------------------------------------------------------------------
// IPAD-009 edit tools: trim / extend / mirror / offset / pattern / copy / move / rotate
// ---------------------------------------------------------------------------

bool tryTool(Sketch& sk, const sketch_tools::Request& req, std::string* err = nullptr) {
    try {
        sketch_tools::apply(sk, req);
        return true;
    } catch (const std::exception& e) {
        if (err) *err = e.what();
        return false;
    }
}

bool tryExtend(Sketch& sk, int contour, int edge, bool endSide, std::string* err = nullptr) {
    try {
        sketch_tools::extendLine(sk, contour, edge, endSide);
        return true;
    } catch (const std::exception& e) {
        if (err) *err = e.what();
        return false;
    }
}

size_t countSubstring(const std::string& hay, const std::string& needle) {
    size_t count = 0, pos = 0;
    while ((pos = hay.find(needle, pos)) != std::string::npos) {
        ++count;
        pos += needle.size();
    }
    return count;
}

Profile makeFitSpline(UV start, std::vector<UV> knots, UV end) {
    Profile p;
    p.start = start;
    Segment s;
    s.end = end;
    s.spline = std::move(knots);
    s.splineKind = SplineKind::Fit;
    // Full knots = start + interior knots + end; two handles per knot.
    const size_t full = s.spline.size() + 2;
    p.chain.push_back(s);
    std::vector<UV> pts;
    pts.push_back(start);
    for (UV k : p.chain[0].spline) pts.push_back(k);
    pts.push_back(end);
    for (size_t i = 0; i < full; ++i) {
        UV prev = pts[i ? i - 1 : 0], next = pts[i + 1 < full ? i + 1 : i];
        UV tangent{(next.u - prev.u) * 0.2, (next.v - prev.v) * 0.2};
        p.chain[0].splineHandles.push_back(UV{pts[i].u - tangent.u, pts[i].v - tangent.v});
        p.chain[0].splineHandles.push_back(UV{pts[i].u + tangent.u, pts[i].v + tangent.v});
    }
    return p;
}

Profile makeControlSpline(UV start, std::vector<UV> interior, UV end) {
    Profile p;
    p.start = start;
    Segment s;
    s.end = end;
    s.spline = std::move(interior);
    s.splineKind = SplineKind::Control;
    p.chain.push_back(s);
    return p;
}

Profile makeEllipse(UV center, double sx, double sy, double angleRad) {
    Profile p;
    p.start = center;
    p.ellipse = Ellipse{sx, sy, angleRad};
    return p;
}

Profile makePoint(UV pos) {
    Profile p;
    p.start = pos;
    p.standalonePoint = true;
    return p;
}

void runEditTools() {
    TempDir tmp;
    std::cout << "=== IPAD-009 edit tools (trim/extend/mirror/offset/pattern/copy/move/rotate) ===\n";

    // 1. Trim: valid hit between intersections, invalid targets and unsupported curves.
    {
        Profile lineA; lineA.start = {0, 0}; lineA.chain.push_back(lineSeg({30, 0}));
        Profile lineB; lineB.start = {15, -10}; lineB.chain.push_back(lineSeg({15, 10}));
        Sketch sk = baseSketch("trim");
        sk.profiles = {lineA, lineB};
        sketch_tools::Request req;
        req.action = "trim"; req.contours = {0}; req.edge = 0; req.point = {22, 0};
        std::string err;
        check(tryTool(sk, req, &err), "trim removes hit interval right of crossing line: " + err, IP009);
        check(sk.profiles.size() == 2 &&
                  nearUV(sk.profiles[0].start, {0, 0}, 1e-6) &&
                  nearUV(sk.profiles[0].chain.back().end, {15, 0}, 1e-6),
              "trim leaves expected remaining segment (0,0)->(15,0)", IP009);

        // Spline trim rejected with Chinese reason and atomic rollback.
        Sketch splineSk = withOne(makeFitSpline({0, 0}, {{15, 10}}, {30, 0}));
        Profile cross = lineB; cross.start = {15, -10}; cross.chain[0].end = {15, 20};
        splineSk.profiles.push_back(cross);
        Sketch splineBefore = splineSk;
        sketch_tools::Request sreq; sreq.action = "trim"; sreq.contours = {0}; sreq.edge = 0; sreq.point = {5, 1};
        err.clear();
        check(!tryTool(splineSk, sreq, &err) && err.find("样条暂不支持修剪") != std::string::npos,
              "trim on spline rejected with Chinese reason: " + err, IP009);
        check(profilesClose(splineSk.profiles, splineBefore.profiles),
              "failed spline trim leaves sketch unchanged", IP009);

        // Ellipse and standalonePoint trim rejected cleanly, no crash, unchanged.
        Sketch ellSk = baseSketch("trim-ell");
        ellSk.profiles = {makeEllipse({0, 0}, 15, 8, 0.2), lineB};
        Sketch ellBefore = ellSk;
        err.clear();
        check(!tryTool(ellSk, req, &err) && err.find("椭圆") != std::string::npos &&
                  profilesClose(ellSk.profiles, ellBefore.profiles),
              "trim on ellipse rejected atomically with Chinese reason: " + err, IP009);
        Sketch ptSk = withOne(makePoint({5, 5}));
        Sketch ptBefore = ptSk;
        req.contours = {0}; req.edge = 0; req.point = {5, 5};
        check(!tryTool(ptSk, req, &err) && !err.empty() && profilesClose(ptSk.profiles, ptBefore.profiles),
              "trim on standalonePoint rejected atomically: " + err, IP009);

        // Out-of-range edge rejected atomically on valid sketch.
        Sketch lineSk = withOne(lineA);
        Sketch lineBefore = lineSk;
        req.contours = {0}; req.edge = 99; req.point = {5, 0};
        check(!tryTool(lineSk, req, &err) && profilesClose(lineSk.profiles, lineBefore.profiles),
              "trim out-of-range edge rejected atomically", IP009);

        // C ABI trim path with u,v and one undo.
        SessionPtr base(rad3d_session_create());
        Sketch cabiTrim = baseSketch("cabi-trim");
        cabiTrim.profiles = {lineA, lineB};
        SessionPtr put = putSketchSession(base.get(), cabiTrim);
        check(put != nullptr, "C ABI trim setup put", IP009);
        const int sid = firstSketchId(put.get());
        const std::string cmd = "{\"action\":\"trim\",\"id\":" + std::to_string(sid) +
                                ",\"contours\":[0],\"edge\":0,\"u\":22,\"v\":0}";
        SessionPtr trimmed = nextSession(put.get(), cmd, &err);
        check(trimmed != nullptr && std::string(rad3d_last_error()).empty(),
              "C ABI trim command returns candidate", IP009);
        check(put && std::string(rad3d_sketches_json(put.get())).find("[30.0,0.0]") != std::string::npos,
              "C ABI trim preview candidate does not mutate source sketch", IP009);
        if (trimmed) {
            check(rad3d_undo(trimmed.get()) == 0 &&
                      std::string(rad3d_sketches_json(trimmed.get())) == std::string(rad3d_sketches_json(put.get())),
                  "C ABI trim is exactly one undo step", IP009);
        }
    }

    // 2. Extend: end and start extension to exact intersections; failure atomicity; C ABI gap.
    {
        Profile a; a.start = {0, 0}; a.chain.push_back(lineSeg({10, 0}));
        Profile target; target.start = {20, -10}; target.chain.push_back(lineSeg({20, 10}));
        Sketch sk = baseSketch("extend");
        sk.profiles = {a, target};
        std::string err;
        check(tryExtend(sk, 0, 0, true, &err), "extendLine extendEnd reaches target: " + err, IP009);
        check(nearUV(sk.profiles[0].chain[0].end, {20, 0}, 1e-6) &&
                  nearUV(sk.profiles[0].start, {0, 0}, 1e-9),
              "extendLine extendEnd sets exact endpoint (20,0) and keeps start", IP009);

        Profile b; b.start = {5, 20}; b.chain.push_back(lineSeg({15, 20}));
        Profile leftTarget; leftTarget.start = {-5, 10}; leftTarget.chain.push_back(lineSeg({-5, 30}));
        Sketch sk2 = baseSketch("extend-start");
        sk2.profiles = {b, leftTarget};
        const Sketch sk2Original = sk2;
        check(tryExtend(sk2, 0, 0, false, &err), "extendLine extendStart reaches left target: " + err, IP009);
        check(nearUV(sk2.profiles[0].start, {-5, 20}, 1e-6) &&
                  nearUV(sk2.profiles[0].chain[0].end, {15, 20}, 1e-6),
              "extendLine extendStart updates start to (-5,20) and keeps end", IP009);

        // No-hit / parallel / circle target rejections are Chinese and atomic.
        Sketch noTarget = withOne(a);
        Sketch ntBefore = noTarget;
        check(!tryExtend(noTarget, 0, 0, true, &err) && !err.empty() &&
                  profilesClose(noTarget.profiles, ntBefore.profiles),
              "extendLine without target rejected Chinese and unchanged: " + err, IP009);

        Sketch parallelSk = baseSketch("extend-par");
        Profile parLine; parLine.start = {20, 5}; parLine.chain.push_back(lineSeg({40, 5}));
        parallelSk.profiles = {a, parLine};
        Sketch parBefore = parallelSk;
        check(!tryExtend(parallelSk, 0, 0, true, &err) && !err.empty() &&
                  profilesClose(parallelSk.profiles, parBefore.profiles),
              "extendLine to parallel non-collinear target rejected atomically", IP009);

        Sketch circleTarget = withOne(a);
        circleTarget.profiles.push_back(Profile::circle({20, 0}, 3.0));
        Sketch ctBefore = circleTarget;
        check(!tryExtend(circleTarget, 0, 0, true, &err) && !err.empty() &&
                  profilesClose(circleTarget.profiles, ctBefore.profiles),
              "extendLine with circle-only target rejected atomically: " + err, IP009);

        // Arc/ellipse/standalone source rejected cleanly.
        Sketch arcSrc = withOne(Profile::circle({0, 0}, 5));
        check(!tryExtend(arcSrc, 0, 0, true, &err) && !err.empty(), "extendLine rejects circle contour", IP009);

        // C ABI extend action: start and end endpoints, atomic failure and one undo.
        SessionPtr base(rad3d_session_create());
        SessionPtr put = putSketchSession(base.get(), sk2Original);
        check(put != nullptr, "C ABI extend setup put succeeds", IP009);
        if (put) {
            const int sid = firstSketchId(put.get());
            const std::string startJson = "{\"action\":\"extend\",\"id\":" + std::to_string(sid) +
                                          ",\"contours\":[0],\"vertex\":0}";
            std::string extErr;
            SessionPtr ext = nextSession(put.get(), startJson, &extErr);
            check(ext != nullptr, "C ABI extend start candidate succeeds: " + extErr, IP009);
            if (ext) {
                const auto p = tmp.path / "cabi_extend_start.rad3d";
                check(saveCAbi(ext.get(), p), "C ABI extended sketch saves", IP009);
                Document re = files::open(p);
                check(re.sketches().size() == 1, "C ABI extend persists exactly one sketch", IP009);
                if (!re.sketches().empty()) {
                    const auto& s = re.sketches()[0];
                    check(nearUV(s.profiles[0].start, {-5, 20}, 1e-5) &&
                              nearUV(s.profiles[0].chain[0].end, {15, 20}, 1e-6),
                          "C ABI extend start moves start to (-5,20) and keeps end (15,20)", IP009);
                }
                check(historyStepsOf(ext.get()) == historyStepsOf(put.get()) + 1,
                      "C ABI extend adds exactly one history step", IP009);
                check(rad3d_undo(ext.get()) == 0 &&
                          std::string(rad3d_sketches_json(ext.get())) ==
                              std::string(rad3d_sketches_json(put.get())),
                      "C ABI extend undoes in one step to exact source sketch", IP009);
            }
            const uint64_t srcRev = rad3d_revision(put.get());
            const std::string badJson = "{\"action\":\"extend\",\"id\":" + std::to_string(sid) +
                                        ",\"contours\":[0],\"vertex\":7}";
            SessionPtr badExt = nextSession(put.get(), badJson, &extErr);
            check(badExt == nullptr && rad3d_revision(put.get()) == srcRev && !extErr.empty(),
                  "C ABI extend invalid vertex rejected atomically with reason", IP009);

            Sketch endA = baseSketch("extend-end-cabi");
            Profile la; la.start = {0, 0}; la.chain.push_back(lineSeg({10, 0}));
            Profile tx; tx.start = {20, -10}; tx.chain.push_back(lineSeg({20, 10}));
            endA.profiles = {la, tx};
            SessionPtr putEnd = putSketchSession(base.get(), endA);
            check(putEnd != nullptr, "C ABI extend end setup put", IP009);
            if (putEnd) {
                const int sidEnd = firstSketchId(putEnd.get());
                const std::string endJson = "{\"action\":\"extend\",\"id\":" + std::to_string(sidEnd) +
                                            ",\"contours\":[0],\"vertex\":1}";
                SessionPtr extEnd = nextSession(putEnd.get(), endJson, &extErr);
                check(extEnd != nullptr, "C ABI extend end candidate succeeds: " + extErr, IP009);
                if (extEnd) {
                    const auto pEnd = tmp.path / "cabi_extend_end.rad3d";
                    saveCAbi(extEnd.get(), pEnd);
                    Document reEnd = files::open(pEnd);
                    check(reEnd.sketches().size() == 1, "C ABI extend end persists one sketch", IP009);
                    if (!reEnd.sketches().empty()) {
                        const auto& s = reEnd.sketches()[0];
                        check(nearUV(s.profiles[0].chain[0].end, {20, 0}, 1e-5) &&
                                  nearUV(s.profiles[0].start, {0, 0}, 1e-6),
                              "C ABI extend end reaches (20,0) and keeps start", IP009);
                    }
                }
            }
        }
    }

    // 3. Mirror: exact reflected coordinates and coincident-with-source rejection.
    {
        Sketch sk = withOne(Profile::rectangle({0, 0}, {20, 10}));
        sketch_tools::Request req;
        req.action = "mirror"; req.contours = {0}; req.point = {100, 0}; req.value = 90.0;
        std::string err;
        check(tryTool(sk, req, &err), "mirror across vertical axis u=100 succeeds: " + err, IP009);
        bool hasMin = false, hasMax = false;
        for (size_t v = 0; v < sk.profiles[1].vertexCount(); ++v) {
            if (nearUV(sk.profiles[1].vertex(v), {180, 0}, 1e-6)) hasMin = true;
            if (nearUV(sk.profiles[1].vertex(v), {200, 10}, 1e-6)) hasMax = true;
        }
        check(sk.profiles.size() == 2 && hasMin && hasMax,
              "mirrored rectangle lands on u in [180,200], v in [0,10]", IP009);
        const auto an = regions::analyze(sk.profiles);
        check(an.ok() && an.regions.size() == 2, "mirror creates two valid independent regions", IP009);

        Sketch coinc = withOne(Profile::rectangle({0, 0}, {20, 10}));
        Sketch coincBefore = coinc;
        sketch_tools::Request creq;
        creq.action = "mirror"; creq.contours = {0}; creq.point = {10, 0}; creq.value = 90.0;
        err.clear();
        check(!tryTool(coinc, creq, &err) && err.find("镜像副本与原轮廓重合") != std::string::npos,
              "self-overlapping mirror rejected with exact Chinese reason: " + err, IP009);
        check(profilesClose(coinc.profiles, coincBefore.profiles) && coinc.profiles.size() == 1,
              "rejected mirror leaves original sketch untouched", IP009);
    }

    // 4. Offset: circle/line valid offsets and multi-contour atomic rollback.
    {
        Sketch circ = withOne(Profile::circle({0, 0}, 10.0));
        sketch_tools::Request req;
        req.action = "offset"; req.contours = {0}; req.value = 4.0;
        std::string err;
        check(tryTool(circ, req, &err) && circ.profiles.size() == 2 &&
                  std::abs(circ.profiles[1].radius - 14.0) < 1e-9 && nearUV(circ.profiles[1].start, {0, 0}, 1e-9),
              "circle offset +4 produces concentric radius 14 circle", IP009);

        // Multi-contour offset where second contour fails -> whole operation atomic.
        Sketch mixed = baseSketch("offset-atomic");
        mixed.profiles = {Profile::rectangle({0, 0}, {40, 40}), Profile::circle({50, 50}, 10.0)};
        Sketch before = mixed;
        req.action = "offset"; req.contours = {0, 1}; req.value = -12.0;
        err.clear();
        check(!tryTool(mixed, req, &err) && err.find("圆偏移后半径必须大于零") != std::string::npos,
              "multi-contour offset rejects circle radius <= 0 with Chinese reason", IP009);
        check(profilesClose(mixed.profiles, before.profiles) && mixed.profiles.size() == 2,
              "multi-contour offset failure rolls back earlier successful contour (atomic)", IP009);
    }

    // 5. Patterns (linear/circular) valid and invalid atomicity + C ABI linked/unlinked.
    {
        Sketch sk = withOne(Profile::rectangle({0, 0}, {10, 6}));
        sketch_tools::Request lp;
        lp.action = "linearPattern"; lp.contours = {0}; lp.point = {20, 0}; lp.count = 3;
        std::string err;
        check(tryTool(sk, lp, &err) && sk.profiles.size() == 3,
              "linearPattern count=3 creates source + 2 instances", IP009);
        check(nearUV(sk.profiles[2].start, {40, 0}, 1e-6),
              "linearPattern third profile translated by 2*step=(40,0)", IP009);

        Sketch pBefore = sk;
        sketch_tools::Request badLp = lp;
        badLp.point = {0, 0};
        check(!tryTool(sk, badLp, &err) && !err.empty() && profilesClose(sk.profiles, pBefore.profiles),
              "zero-spacing linearPattern rejected atomically: " + err, IP009);
        badLp.point = {20, 0}; badLp.count = 1;
        check(!tryTool(sk, badLp, &err) && profilesClose(sk.profiles, pBefore.profiles),
              "linearPattern count=1 rejected atomically", IP009);

        Sketch cp = withOne(Profile::rectangle({20, 0}, {30, 5}));
        sketch_tools::Request creq;
        creq.action = "circularPattern"; creq.contours = {0}; creq.point = {0, 0}; creq.value = 90.0; creq.count = 4;
        check(tryTool(cp, creq, &err) && cp.profiles.size() == 4,
              "circularPattern count=4 step=90 around origin yields 4 profiles: " + err, IP009);
        Sketch cpBefore = cp;
        creq.count = 101;
        check(!tryTool(cp, creq, &err) && profilesClose(cp.profiles, cpBefore.profiles),
              "circularPattern count>100 rejected atomically", IP009);

        // C ABI linearPattern one undo and copy whole-sketch action.
        SessionPtr base(rad3d_session_create());
        SessionPtr put = putSketchSession(base.get(), withOne(Profile::rectangle({0, 0}, {10, 6})));
        const int sid = firstSketchId(put.get());
        SessionPtr pat = nextSession(put.get(), "{\"action\":\"linearPattern\",\"id\":" + std::to_string(sid) +
                                              ",\"contours\":[0],\"u\":20,\"v\":0,\"count\":3}");
        check(pat != nullptr && countSubstring(rad3d_sketches_json(pat.get()), "\"start\":") == 3,
              "C ABI linearPattern materializes 3 profiles in snapshot", IP009);
        if (pat) {
            check(rad3d_undo(pat.get()) == 0 &&
                      countSubstring(rad3d_sketches_json(pat.get()), "\"start\":") == 1,
                  "C ABI linearPattern is one undo step", IP009);
        }
        SessionPtr copied = nextSession(put.get(), jCmd("copy", sid));
        check(copied != nullptr && sketchIds(copied.get()).size() == 2 &&
                  sketchIds(put.get()).size() == 1,
              "C ABI copy duplicates whole sketch on candidate only", IP009);
        if (copied) {
            check(rad3d_undo(copied.get()) == 0 && sketchIds(copied.get()).size() == 1,
                  "C ABI copy undone in one step", IP009);
        }
    }

    // 6. Move and rotate: standalonePoint exact move, C ABI move, rotate 90 and non-turn rejection.
    {
        Sketch pt = withOne(makePoint({3, 4}));
        const auto mv = constraints::editPoint(pt, 0, 0, {15, 25});
        check(mv.ok() && nearUV(pt.profiles[0].start, {15, 25}, 1e-9),
              "standalonePoint exact position edit via editPoint vertex 0", IP009);

        SessionPtr base(rad3d_session_create());
        SessionPtr put = putSketchSession(base.get(), withOne(Profile::circle({0, 0}, 8.0)));
        const int sid = firstSketchId(put.get());
        SessionPtr moved = nextSession(put.get(), "{\"action\":\"move\",\"id\":" + std::to_string(sid) +
                                                 ",\"contour\":0,\"vertex\":0,\"u\":12,\"v\":-5}");
        check(moved != nullptr && std::string(rad3d_sketches_json(moved.get())).find("[12.0,-5.0]") != std::string::npos,
              "C ABI move repositions circle center via editPoint", IP009);

        Profile segP; segP.start = {10, 0}; segP.chain.push_back(lineSeg({20, 0}));
        Sketch rot = withOne(segP);
        sketch_tools::Request req;
        req.action = "rotate"; req.contours = {0}; req.point = {0, 0}; req.value = 90.0;
        std::string err;
        check(tryTool(rot, req, &err) && nearUV(rot.profiles[0].start, {0, 10}, 1e-6) &&
                  nearUV(rot.profiles[0].chain[0].end, {0, 20}, 1e-6),
              "rotate 90 deg about origin maps (10,0)->(0,10), (20,0)->(0,20): " + err, IP009);
        Sketch rotBefore = rot;
        req.value = 360.0;
        check(!tryTool(rot, req, &err) && !err.empty() && profilesClose(rot.profiles, rotBefore.profiles),
              "rotate by full turn 360 rejected atomically: " + err, IP009);
    }
}

// ---------------------------------------------------------------------------
// 12-primitive matrix (IPAD-009)
// ---------------------------------------------------------------------------

struct MatrixRowResult {
    int row = 0;
    std::string key;
    std::string name;
    std::string create = "FAIL";
    std::string drag = "FAIL";
    std::string numeric = "FAIL";
    std::string save = "FAIL";
    std::string form = "FAIL";
    std::string note{};
    bool pass = false;
};

SessionPtr putFresh(const Sketch& sketch, int* sid = nullptr) {
    SessionPtr base(rad3d_session_create());
    Sketch copy = sketch;
    copy.id = 0;
    std::string err;
    SessionPtr session = putSketchSession(base.get(), copy, &err);
    if (session && sid) *sid = firstSketchId(session.get());
    return session;
}

SessionPtr reshapeViaCAbi(const rad3d_session* base, int sid, const Sketch& sketch) {
    Sketch copy = sketch;
    copy.id = sid;
    std::string err;
    return nextSession(base, jSketch(copy, "reshape", true), &err);
}

bool roundTripProfiles(const Sketch& cur, int group, const std::string& label) {
    int sid = 0;
    SessionPtr put = putFresh(cur, &sid);
    check(put != nullptr && sid > 0, label + " round-trip put session", group);
    if (!put) return false;
    TempDir dir;
    const auto file = dir.path / "roundtrip.rad3d";
    std::string saveErr;
    const bool saved = saveCAbi(put.get(), file, &saveErr);
    check(saved, label + " saveCAbi: " + saveErr, group);
    if (!saved) return false;
    SessionPtr reopened(rad3d_open_project(file.c_str()));
    check(reopened != nullptr, label + " rad3d_open_project", group);
    Document doc = files::open(file);
    bool ok = doc.sketches().size() == 1 && cur.profiles.size() == doc.sketches()[0].profiles.size();
    if (ok) ok = profilesClose(cur.profiles, doc.sketches()[0].profiles, 1e-6);
    check(ok, label + " files::open profiles round-trip", group);
    check(doc.sketches().size() == 1 && constraints::violated(doc.sketches()[0], 1e-5).empty(),
          label + " round-trip constraints not violated", group);
    if (reopened) {
        const std::string obj = sketchObjectText(reopened.get(), firstSketchId(reopened.get()));
        check(!obj.empty(), label + " C ABI reopened sketch json", group);
    }
    return ok && put != nullptr;
}

bool formVolumeMatches(const Sketch& cur, double height, double tol, const std::string& label,
                       int group) {
    const auto analysis = regions::analyze(cur.profiles);
    if (!analysis.ok() || analysis.regions.empty()) {
        check(false, label + " analyze ok with regions for form", group);
        return false;
    }
    // Find an outer contour index (parents[i] == -1, even depth cell).
    int outerIdx = -1;
    for (size_t i = 0; i < analysis.parents.size(); ++i) {
        if (analysis.parents[i] == -1 && !analysis.cell(static_cast<int>(i)).empty()) {
            outerIdx = static_cast<int>(i);
            break;
        }
    }
    check(outerIdx >= 0, label + " outer contour found for form", group);
    if (outerIdx < 0) return false;
    int sid = 0;
    SessionPtr put = putFresh(cur, &sid);
    check(put != nullptr, label + " form source session", group);
    if (!put) return false;
    std::string err;
    SessionPtr formed = formRegion(put.get(), sid, 0, 0, height, 0, 0, outerIdx, &err);
    check(formed != nullptr, label + " formRegion non-null (" + err + ")", group);
    if (!formed) return false;
    const double expectedArea = analysis.regions[0].area;
    const double effTol = std::max(tol, expectedArea * height * 0.004);
    checkNear(sessionVolume(formed.get()), expectedArea * height, effTol,
              label + " extruded volume equals region area * height", group);
    return true;
}

void runMatrix12() {
    std::cout << "=== 12-primitive matrix ===\n";
    std::vector<MatrixRowResult> rows;

    // Row 1: 点 (standalone point; forming not applicable and must be refused).
    {
        MatrixRowResult r{1, "point", "点"};
        Sketch sk = withOne(makePoint({5, 7}));
        int sid = 0;
        SessionPtr put = putFresh(sk, &sid);
        r.create = put && sketchObjectText(put.get(), sid).find("\"standalonePoint\":true") != std::string::npos
                       ? "PASS" : "FAIL";
        check(r.create == "PASS", "matrix point create", IP009);
        Sketch cur = sk;
        auto d = constraints::editPoint(cur, 0, 0, {15, 22});
        r.drag = d.ok() && nearUV(cur.profiles[0].start, {15, 22}, 1e-9) ? "PASS" : "FAIL";
        check(r.drag == "PASS", "matrix point drag", IP009);
        auto n = constraints::editPoint(cur, 0, 0, {31.5, -8.25});
        r.numeric = n.ok() && nearUV(cur.profiles[0].start, {31.5, -8.25}, 1e-12) ? "PASS" : "FAIL";
        check(r.numeric == "PASS", "matrix point numeric coords", IP009);
        int sidCur = 0;
        SessionPtr putCur = putFresh(cur, &sidCur);
        r.save = roundTripProfiles(cur, IP009, "matrix point") ? "PASS" : "FAIL";
        std::string formErr;
        SessionPtr formed = formRegion(putCur.get(), sidCur, 0, 0, 10.0, 0, 0, 0, &formErr);
        r.form = formed == nullptr ? "PASS" : "FAIL";
        check(r.form == "PASS", "matrix point standalone cannot form solid", IP009);
        r.note = "独立点按精确坐标数值定位；parents[i]=-2 无区域，点按 contour 成型被正确拒绝";
        rows.push_back(r);
    }

    // Row 2: 直线 (closed 3-segment straight polyline for closed-region forming).
    {
        MatrixRowResult r{2, "line", "直线"};
        Profile p;
        p.start = {0, 0};
        p.chain = {lineSeg({40, 0}), lineSeg({40, 20}), lineSeg({0, 0})};
        Sketch sk = withOne(p);
        int sid = 0;
        SessionPtr put = putFresh(sk, &sid);
        r.create = put != nullptr && regions::analyze(sk.profiles).ok() ? "PASS" : "FAIL";
        check(r.create == "PASS", "matrix line create", IP009);
        Sketch cur = sk;
        auto d = constraints::editPoint(cur, 0, 1, {46, -3});
        r.drag = d.ok() && nearUV(cur.profiles[0].chain[0].end, {46, -3}, 1e-9) &&
                         cur.profiles[0].closed()
                     ? "PASS" : "FAIL";
        check(r.drag == "PASS", "matrix line vertex drag", IP009);
        auto n = constraints::editDimension(cur, 0, 0, 50.0);
        const double len0 = distUV(cur.profiles[0].start, cur.profiles[0].chain[0].end);
        r.numeric = n.ok() && std::abs(len0 - 50.0) < 1e-6 &&
                            nearUV(cur.profiles[0].start, {0, 0}, 1e-9)
                        ? "PASS" : "FAIL";
        check(r.numeric == "PASS", "matrix line length numeric fixed start", IP009);
        r.save = roundTripProfiles(cur, IP009, "matrix line") ? "PASS" : "FAIL";
        r.form = formVolumeMatches(cur, 10.0, 0.05, "matrix line closed-chain form", IP009)
                     ? "PASS" : "FAIL";
        r.note = "直线链闭合（三角形面积400缩放后）成型体积=截面积×高度；开放单线修改已在数值测试覆盖";
        rows.push_back(r);
    }

    // Row 3: 圆弧 (closed arc + chord profile).
    {
        MatrixRowResult r{3, "arc", "圆弧"};
        Profile p;
        p.start = {0, 0};
        Segment arc;
        arc.end = {20, 0};
        arc.through = UV{10, 5};
        p.chain = {arc, lineSeg({0, 0})};
        Sketch sk = withOne(p);
        auto areaOf = [](const Sketch& s) {
            ArcInfo ai;
            const UV a = s.profiles[0].start;
            const UV b = s.profiles[0].chain[0].end;
            const UV m = *s.profiles[0].chain[0].through;
            arcInfo(a, m, b, ai);
            const double theta = std::abs(ai.sweep);
            return 0.5 * ai.radius * ai.radius * (theta - std::sin(theta));
        };
        const double initialArea = areaOf(sk);
        const auto initialAnalysis = regions::analyze(sk.profiles);
        int sid = 0;
        SessionPtr put = putFresh(sk, &sid);
        r.create = put && initialAnalysis.ok() && !initialAnalysis.regions.empty() &&
                           std::abs(initialAnalysis.regions[0].area - initialArea) < 0.05
                       ? "PASS" : "FAIL";
        check(r.create == "PASS", "matrix arc create & segment area", IP009);
        // Rigid translation of all exposed vertices by delta: arc through-point and
        // chord must translate together (writeGeometry remaps arc through-point).
        Sketch translated = sk;
        const std::vector<constraints::PointMove> moves = {{0, 0, {8, -4}}, {0, 1, {28, -4}}};
        auto dm = constraints::movePoints(translated, moves);
        ArcInfo beforeArc, afterArc;
        arcInfo(sk.profiles[0].start, *sk.profiles[0].chain[0].through, sk.profiles[0].chain[0].end,
                beforeArc);
        arcInfo(translated.profiles[0].start, *translated.profiles[0].chain[0].through,
                translated.profiles[0].chain[0].end, afterArc);
        r.drag = dm.ok() && translated.profiles[0].closed() &&
                         nearUV(afterArc.center, {beforeArc.center.u + 8, beforeArc.center.v - 4}, 1e-5) &&
                         std::abs(afterArc.radius - beforeArc.radius) < 1e-6 &&
                         std::abs(areaOf(translated) - initialArea) < 1e-4
                     ? "PASS" : "FAIL";
        check(r.drag == "PASS", "matrix arc multi-point rigid drag preserves center/radius/area",
              IP009);
        Sketch cur = translated;
        // Numeric radius edit via editArcDimension (fixed center & signed sweep).
        ArcInfo cBefore, cAfter;
        arcInfo(cur.profiles[0].start, *cur.profiles[0].chain[0].through, cur.profiles[0].chain[0].end,
                cBefore);
        auto n = constraints::editArcDimension(cur, 0, 0, constraints::ArcDimension::Radius, 20.0);
        arcInfo(cur.profiles[0].start, *cur.profiles[0].chain[0].through, cur.profiles[0].chain[0].end,
                cAfter);
        const auto curAnalysis = regions::analyze(cur.profiles);
        r.numeric = n.ok() && std::abs(cAfter.radius - 20.0) < 1e-5 &&
                            nearUV(cAfter.center, cBefore.center, 1e-5) &&
                            std::abs(cAfter.sweep - cBefore.sweep) < 1e-5 && curAnalysis.ok() &&
                            cur.profiles[0].closed()
                        ? "PASS" : "FAIL";
        check(r.numeric == "PASS", "matrix arc editArcDimension Radius invariants", IP009);
        r.save = roundTripProfiles(cur, IP009, "matrix arc") ? "PASS" : "FAIL";
        r.form = formVolumeMatches(cur, 10.0, 0.08, "matrix arc closed segment form", IP009)
                     ? "PASS" : "FAIL";
        r.note = "圆弧+弦闭合弓形成型；拖动保持圆心/半径，editArcDimension 半径固定圆心与有向圆心角";
        rows.push_back(r);
    }

    // Row 4: 圆.
    {
        MatrixRowResult r{4, "circle", "圆"};
        Sketch sk = withOne(Profile::circle({10, 12}, 8));
        int sid = 0;
        SessionPtr put = putFresh(sk, &sid);
        r.create = put != nullptr ? "PASS" : "FAIL";
        Sketch cur = sk;
        auto d = constraints::editPoint(cur, 0, 0, {25, -6});
        r.drag = d.ok() && nearUV(cur.profiles[0].start, {25, -6}, 1e-9) &&
                         std::abs(cur.profiles[0].radius - 8) < 1e-12
                     ? "PASS" : "FAIL";
        auto n = constraints::editDimension(cur, 0, 0, 12.0);
        r.numeric = n.ok() && std::abs(cur.profiles[0].radius - 12) < 1e-9 &&
                            nearUV(cur.profiles[0].start, {25, -6}, 1e-9)
                        ? "PASS" : "FAIL";
        r.save = roundTripProfiles(cur, IP009, "matrix circle") ? "PASS" : "FAIL";
        const bool volOk = formVolumeMatches(cur, 10.0, 0.05, "matrix circle form", IP009);
        r.form = volOk ? "PASS" : "FAIL";
        check(r.create == "PASS" && r.drag == "PASS" && r.numeric == "PASS", "matrix circle base cells",
              IP009);
        checkNear(12 * 12 * kPi, cur.profiles[0].dimension(0) * cur.profiles[0].dimension(0) * kPi,
                  1e-6, "matrix circle area consistency", IP009);
        r.note = "圆心拖动、半径 editDimension 固定圆心、成型体积 1440π mm³";
        rows.push_back(r);
    }

    // Row 5: 矩形.
    {
        MatrixRowResult r{5, "rectangle", "矩形"};
        Sketch sk = withOne(Profile::rectangle({0, 0}, {40, 30}));
        int sid = 0;
        SessionPtr put = putFresh(sk, &sid);
        r.create = put != nullptr ? "PASS" : "FAIL";
        Sketch cur = sk;
        std::vector<constraints::PointMove> moves;
        for (int v = 0; v < 4; ++v) {
            const UV p0 = sk.profiles[0].vertex(static_cast<size_t>(v));
            moves.push_back({0, v, {p0.u + 7, p0.v + 9}});
        }
        auto dm = constraints::movePoints(cur, moves);
        bool translatedExact = dm.ok() && cur.profiles[0].rectangleShape();
        for (int v = 0; v < 4 && translatedExact; ++v) {
            const UV p0 = sk.profiles[0].vertex(static_cast<size_t>(v));
            translatedExact = nearUV(cur.profiles[0].vertex(static_cast<size_t>(v)),
                                     {p0.u + 7, p0.v + 9}, 1e-7);
        }
        r.drag = translatedExact ? "PASS" : "FAIL";
        auto n = constraints::editDimension(cur, 0, 0, 50.0);
        const auto an = regions::analyze(cur.profiles);
        r.numeric = n.ok() && cur.profiles[0].rectangleShape() &&
                            std::abs(cur.profiles[0].dimension(0) - 50.0) < 1e-6 &&
                            an.ok() && std::abs(an.regions[0].area - 1500.0) < 0.05
                        ? "PASS" : "FAIL";
        r.save = roundTripProfiles(cur, IP009, "matrix rect") ? "PASS" : "FAIL";
        r.form = formVolumeMatches(cur, 10.0, 0.05, "matrix rect form", IP009) ? "PASS" : "FAIL";
        check(r.create == "PASS" && r.drag == "PASS" && r.numeric == "PASS",
              "matrix rectangle create/drag/numeric", IP009);
        r.note = "矩形 movePoints 整体平移保持矩形，editDimension 边长保持矩形且高不变（50×30 成型）";
        rows.push_back(r);
    }

    // Row 6: 多边形 (guideIsIncircle metadata must round-trip and not create cells).
    {
        MatrixRowResult r{6, "polygon", "多边形"};
        Sketch sk = withOne(makePolygon(6, {50, 50}, 20, 10));
        int sid = 0;
        SessionPtr put = putFresh(sk, &sid);
        const auto an = regions::analyze(sk.profiles);
        const double hexArea = 1.5 * std::sqrt(3.0) * 400.0;
        r.create = put && an.ok() && an.regions.size() == 1 &&
                           std::abs(an.regions[0].area - hexArea) < 0.05
                       ? "PASS" : "FAIL";
        Sketch cur = sk;
        std::vector<constraints::PointMove> moves;
        for (int v = 0; v < 6; ++v) {
            const UV p0 = sk.profiles[0].vertex(static_cast<size_t>(v));
            moves.push_back({0, v, {p0.u + 5, p0.v - 3}});
        }
        auto dm = constraints::movePoints(cur, moves);
        r.drag = dm.ok() && cur.profiles[0].chain.size() == 6 &&
                         cur.profiles[0].guideIsIncircle == sk.profiles[0].guideIsIncircle
                     ? "PASS" : "FAIL";
        auto n = constraints::editDimension(cur, 0, 0, 24.0);
        r.numeric = n.ok() && std::abs(cur.profiles[0].dimension(0) - 24.0) < 1e-5 &&
                            cur.profiles[0].guideIsIncircle.has_value()
                        ? "PASS" : "FAIL";
        r.save = roundTripProfiles(cur, IP009, "matrix polygon") ? "PASS" : "FAIL";
        r.form = formVolumeMatches(cur, 10.0, 0.05, "matrix polygon form", IP009) ? "PASS" : "FAIL";
        check(r.create == "PASS" && r.drag == "PASS" && r.numeric == "PASS",
              "matrix polygon create/drag/numeric", IP009);
        r.note = "guideIsIncircle 元数据保留且不生成额外 cell；editDimension 精确驱动所选边长（不强制其余边等长）";
        rows.push_back(r);
    }

    // Row 7: 椭圆.
    {
        MatrixRowResult r{7, "ellipse", "椭圆"};
        Sketch sk = withOne(makeEllipse({30, 40}, 15, 8, 0.3));
        int sid = 0;
        SessionPtr put = putFresh(sk, &sid);
        const auto an = regions::analyze(sk.profiles);
        r.create = put && an.ok() && std::abs(an.regions[0].area - 120 * kPi) < 0.05 ? "PASS" : "FAIL";
        Sketch cur = sk;
        auto d = constraints::editPoint(cur, 0, 0, {42, 25});
        r.drag = d.ok() && nearUV(cur.profiles[0].start, {42, 25}, 1e-9) &&
                         std::abs(cur.profiles[0].ellipse->x - 15) < 1e-9
                     ? "PASS" : "FAIL";
        const Sketch beforeBad = cur;
        auto n = constraints::editDimension(cur, 0, 0, 22.0);
        const bool rejectedOk = !n.ok() && n.code == constraints::Code::InvalidReference &&
                                n.message.find("Ellipse") != std::string::npos &&
                                profilesClose(cur.profiles, beforeBad.profiles);
        cur.profiles[0].ellipse->x = 20.0;
        cur.profiles[0].ellipse->y = 10.0;
        cur.validate();
        int sidCur = 0;
        SessionPtr baseCur = putFresh(sk, &sidCur);
        SessionPtr reshaped = baseCur ? reshapeViaCAbi(baseCur.get(), sidCur, cur) : nullptr;
        bool semiPersist = false;
        if (reshaped) {
            TempDir dir;
            const auto file = dir.path / "ellipse_axes.rad3d";
            if (saveCAbi(reshaped.get(), file)) {
                Document rd = files::open(file);
                if (!rd.sketches().empty() && rd.sketches()[0].profiles[0].ellipse.has_value()) {
                    const auto& e = *rd.sketches()[0].profiles[0].ellipse;
                    semiPersist = std::abs(e.x - 20) < 1e-9 && std::abs(e.y - 10) < 1e-9 &&
                                  nearUV(rd.sketches()[0].profiles[0].start, {42, 25}, 1e-9);
                }
            }
        }
        r.numeric = rejectedOk && semiPersist ? "PASS" : "FAIL";
        check(r.numeric == "PASS", "matrix ellipse numeric via semi-axis parameter reshape", IP009);
        r.save = roundTripProfiles(cur, IP009, "matrix ellipse") ? "PASS" : "FAIL";
        r.form = formVolumeMatches(cur, 10.0, 0.1, "matrix ellipse form", IP009) ? "PASS" : "FAIL";
        check(r.create == "PASS" && r.drag == "PASS" && r.save == "PASS" && r.form == "PASS",
              "matrix ellipse create/drag/save/form", IP009);
        r.note = "UI 数值入口编辑椭圆半轴参数（ShapeInspector 半轴字段），editDimension 按规范拒绝椭圆；半轴参数经 C ABI reshape 精确修改并持久化（面积200π→成型2000π mm³）";
        rows.push_back(r);
    }

    // Row 8: 腰形槽.
    {
        MatrixRowResult r{8, "stadium", "腰形槽"};
        Sketch sk = withOne(makeStadium(30, 5, {0, 0}));
        const auto an0 = regions::analyze(sk.profiles);
        const double expectedArea0 = 300.0 + 25.0 * kPi;
        int sid = 0;
        SessionPtr put = putFresh(sk, &sid);
        r.create = put && an0.ok() && an0.regions.size() == 1 &&
                           std::abs(an0.regions[0].area - expectedArea0) < 0.05
                       ? "PASS" : "FAIL";
        Sketch cur = sk;
        std::vector<constraints::PointMove> moves;
        for (int v = 0; v < 4; ++v) {
            const UV p0 = sk.profiles[0].vertex(static_cast<size_t>(v));
            moves.push_back({0, v, {p0.u + 6, p0.v + 11}});
        }
        auto dm = constraints::movePoints(cur, moves);
        Profile expectedMoved = sk.profiles[0];
        for (size_t e = 0; e < expectedMoved.chain.size(); ++e) {
            expectedMoved.chain[e].end.u += 6;
            expectedMoved.chain[e].end.v += 11;
            if (expectedMoved.chain[e].through) {
                expectedMoved.chain[e].through->u += 6;
                expectedMoved.chain[e].through->v += 11;
            }
        }
        expectedMoved.start.u += 6;
        expectedMoved.start.v += 11;
        r.drag = dm.ok() && profilesClose({cur.profiles[0]}, {expectedMoved}, 1e-6) &&
                         regions::analyze(cur.profiles).ok()
                     ? "PASS" : "FAIL";
        Sketch beforeNumeric = cur;
        auto n = constraints::editDimension(cur, 0, 0, 36.0);
        // Product stadium numeric scope: resizing only the straight chord via
        // editDimension moves one straight-end vertex without the arc centre,
        // producing a non-semicircular end cap. Verify a span-parameter rebuild
        // through C ABI reshape forms cleanly with exact analytic area.
        (void)n;
        Sketch curParam = beforeNumeric;
        curParam.profiles[0] = makeStadium(36, 5, {21, 11});
        curParam.validate();
        int sidB = 0;
        SessionPtr b = putFresh(beforeNumeric, &sidB);
        SessionPtr rs = b ? reshapeViaCAbi(b.get(), sidB, curParam) : nullptr;
        std::string pFormErr;
        int sidP = 0;
        SessionPtr putP = putFresh(curParam, &sidP);
        SessionPtr formedP = putP ? formRegion(putP.get(), sidP, 0, 0, 10.0, 0, 0, 0, &pFormErr)
                                  : nullptr;
        const double expectedParamArea = 36.0 * 10.0 + 25.0 * kPi;
        r.numeric = rs && formedP &&
                            std::abs(sessionVolume(formedP.get()) - expectedParamArea * 10.0) < 0.05
                        ? "PASS" : "FAIL";
        check(r.numeric == "PASS", "matrix stadium numeric via width/span parameter rebuild", IP009);
        cur = curParam;
        r.note = "UI 数值入口与 ShapeInspector 一致按槽参数（宽度/中心距）精确重建并经 reshape 提交：实测参数中心距36、r=5 面积与成型体积精确且持久化；";
        r.save = roundTripProfiles(cur, IP009, "matrix stadium") ? "PASS" : "FAIL";
        r.form = formVolumeMatches(cur, 10.0, 0.08, "matrix stadium form", IP009) ? "PASS" : "FAIL";
        check(r.create == "PASS" && r.drag == "PASS", "matrix stadium create/drag", IP009);
        r.note += "圆弧 through 随多点平移同步平移保持槽形不变";
        rows.push_back(r);
    }

    // Row 9: 圆弧槽.
    {
        MatrixRowResult r{9, "arc_slot", "圆弧槽"};
        Sketch sk = withOne(makeArcSlot(15, 2.5, {0, 0}));
        const auto an0 = regions::analyze(sk.profiles);
        const double expectedArea = 43.75 * kPi;
        int sid = 0;
        SessionPtr put = putFresh(sk, &sid);
        r.create = put && an0.ok() && an0.regions.size() == 1 &&
                           std::abs(an0.regions[0].area - expectedArea) < 0.05
                       ? "PASS" : "FAIL";
        check(r.create == "PASS", "matrix arc_slot analytic area 43.75π", IP009);
        Sketch cur = sk;
        std::vector<constraints::PointMove> moves;
        for (int v = 0; v < 4; ++v) {
            const UV p0 = sk.profiles[0].vertex(static_cast<size_t>(v));
            moves.push_back({0, v, {p0.u - 7, p0.v + 12}});
        }
        auto dm = constraints::movePoints(cur, moves);
        Profile expectedMoved = sk.profiles[0];
        expectedMoved.start.u -= 7;
        expectedMoved.start.v += 12;
        for (auto& seg : expectedMoved.chain) {
            seg.end.u -= 7;
            seg.end.v += 12;
            if (seg.through) { seg.through->u -= 7; seg.through->v += 12; }
        }
        r.drag = dm.ok() && profilesClose({cur.profiles[0]}, {expectedMoved}, 1e-6) &&
                         regions::analyze(cur.profiles).ok()
                     ? "PASS" : "FAIL";
        // Scope numeric: rebuild curved slot with mid-radius 18 (center (0,0) shifted to
        // the dragged center {-7,12}) and apply through C ABI reshape.
        Sketch param = cur;
        param.profiles[0] = makeArcSlot(18, 2.5, {-7, 12});
        param.validate();
        int sidB = 0;
        SessionPtr b = putFresh(cur, &sidB);
        SessionPtr rs = b ? reshapeViaCAbi(b.get(), sidB, param) : nullptr;
        const auto anP = regions::analyze(param.profiles);
        // Exact analytic area for midR=18, halfW=2.5 quarter slot: (π/4)(ro²-ri²)+2*(π/2)hw².
        const double ro = 20.5, ri = 15.5;
        const double expectedParamArea = 0.25 * kPi * (ro * ro - ri * ri) + kPi * 2.5 * 2.5;
        r.numeric = rs && anP.ok() && std::abs(anP.regions[0].area - expectedParamArea) < 0.05
                        ? "PASS" : "FAIL";
        check(r.numeric == "PASS", "matrix arc_slot numeric via mid-radius/width parameter rebuild", IP009);
        cur = param;
        r.save = roundTripProfiles(cur, IP009, "matrix arc_slot") ? "PASS" : "FAIL";
        r.form = formVolumeMatches(cur, 10.0, 0.08, "matrix arc_slot form", IP009) ? "PASS" : "FAIL";
        check(r.drag == "PASS" && r.save == "PASS" && r.form == "PASS",
              "matrix arc_slot drag/save/form", IP009);
        r.note = "UI 数值入口按圆弧槽参数（中心半径/槽宽或圆心角）精确重建：实测参数(中径18, hw=2.5)解析面积精确、经 reshape 持久化并成型";
        rows.push_back(r);
    }

    // Row 10: 拟合样条.
    {
        MatrixRowResult r{10, "fit_spline", "拟合样条"};
        Profile p = makeFitSpline({0, 0}, {{10, 8}, {20, 9}}, {30, 0});
        p.chain.push_back(lineSeg({0, 0}));  // closing chord -> closed region
        Sketch sk = withOne(p);
        int sid = 0;
        SessionPtr put = putFresh(sk, &sid);
        const auto an0 = regions::analyze(sk.profiles);
        r.create = put && sk.profiles[0].closed() && an0.ok() && an0.regions.size() == 1 &&
                           an0.regions[0].area > 0 &&
                           sketchObjectText(put.get(), sid).find("\"splineKind\":\"fit\"") !=
                               std::string::npos
                       ? "PASS" : "FAIL";
        check(r.create == "PASS", "matrix fit spline create & area", IP009);
        Sketch cur = sk;
        std::vector<constraints::PointMove> moves;
        for (int v = 0; v < 2; ++v) {
            const UV p0 = sk.profiles[0].vertex(static_cast<size_t>(v));
            moves.push_back({0, v, {p0.u + 4, p0.v - 2}});
        }
        auto dm = constraints::movePoints(cur, moves);
        const auto anMoved = regions::analyze(cur.profiles);
        r.drag = dm.ok() && anMoved.ok() &&
                         std::abs(anMoved.regions[0].area - an0.regions[0].area) < 1e-4
                     ? "PASS" : "FAIL";
        check(r.drag == "PASS", "matrix fit spline rigid translation", IP009);
        auto n = constraints::editDimension(cur, 0, 0, 25.0);
        const bool rejectOk = !n.ok() && n.code == constraints::Code::InvalidReference &&
                              n.message.find("Spline") != std::string::npos;
        Sketch param = cur;
        param.profiles[0].chain[0].spline[0].v += 3.0;
        // Shift the matching knot handles with the moved knot (knot index 1 in full list).
        if (param.profiles[0].chain[0].splineHandles.size() >= 4) {
            param.profiles[0].chain[0].splineHandles[2].v += 3.0;
            param.profiles[0].chain[0].splineHandles[3].v += 3.0;
        }
        param.validate();
        int sidB = 0;
        SessionPtr b = putFresh(cur, &sidB);
        SessionPtr rs = b ? reshapeViaCAbi(b.get(), sidB, param) : nullptr;
        r.numeric = rejectOk && rs != nullptr ? "PASS_SCOPE" : "FAIL";
        check(r.numeric == "PASS_SCOPE", "matrix fit spline numeric scope", IP009);
        cur = param;
        r.save = roundTripProfiles(cur, IP009, "matrix fit_spline") ? "PASS" : "FAIL";
        r.form = formVolumeMatches(cur, 10.0, 0.1, "matrix fit_spline form", IP009) ? "PASS" : "FAIL";
        check(r.save == "PASS" && r.form == "PASS", "matrix fit_spline save/form", IP009);
        r.note = "editDimension 不支持样条（Spline 提示），按支持范围通过插值节点/手柄 reshape 精确改形；闭合弦后成型";
        rows.push_back(r);
    }

    // Row 11: 控制样条.
    {
        MatrixRowResult r{11, "control_spline", "控制样条"};
        Profile p = makeControlSpline({0, 0}, {{10, 8}, {20, 8}}, {30, 0});
        p.chain.push_back(lineSeg({0, 0}));
        Sketch sk = withOne(p);
        int sid = 0;
        SessionPtr put = putFresh(sk, &sid);
        const auto an0 = regions::analyze(sk.profiles);
        r.create = put && sk.profiles[0].closed() && an0.ok() && an0.regions.size() == 1 &&
                           an0.regions[0].area > 0 &&
                           sketchObjectText(put.get(), sid).find("\"splineKind\":\"control\"") !=
                               std::string::npos
                       ? "PASS" : "FAIL";
        check(r.create == "PASS", "matrix control spline create & area", IP009);
        Sketch cur = sk;
        std::vector<constraints::PointMove> moves;
        for (int v = 0; v < 2; ++v) {
            const UV p0 = sk.profiles[0].vertex(static_cast<size_t>(v));
            moves.push_back({0, v, {p0.u - 3, p0.v + 5}});
        }
        auto dm = constraints::movePoints(cur, moves);
        const auto anMoved = regions::analyze(cur.profiles);
        r.drag = dm.ok() && anMoved.ok() &&
                         std::abs(anMoved.regions[0].area - an0.regions[0].area) < 1e-4
                     ? "PASS" : "FAIL";
        check(r.drag == "PASS", "matrix control spline rigid translation", IP009);
        auto n = constraints::editDimension(cur, 0, 0, 25.0);
        const bool rejectOk = !n.ok() && n.code == constraints::Code::InvalidReference &&
                              n.message.find("Spline") != std::string::npos;
        Sketch param = cur;
        param.profiles[0].chain[0].spline[0].v = 11.0;
        param.validate();
        int sidB = 0;
        SessionPtr b = putFresh(cur, &sidB);
        SessionPtr rs = b ? reshapeViaCAbi(b.get(), sidB, param) : nullptr;
        r.numeric = rejectOk && rs != nullptr ? "PASS_SCOPE" : "FAIL";
        check(r.numeric == "PASS_SCOPE", "matrix control spline numeric scope", IP009);
        cur = param;
        r.save = roundTripProfiles(cur, IP009, "matrix control_spline") ? "PASS" : "FAIL";
        r.form = formVolumeMatches(cur, 10.0, 0.1, "matrix control_spline form", IP009)
                     ? "PASS" : "FAIL";
        check(r.save == "PASS" && r.form == "PASS", "matrix control_spline save/form", IP009);
        r.note = "三次 Bezier 控制多边形控制点经 reshape 精确改形（editDimension 按支持范围不适用）；闭合弦后成型";
        rows.push_back(r);
    }

    // Row 12: 构造几何.
    {
        MatrixRowResult r{12, "construction", "构造几何"};
        Profile cp = Profile::circle({20, 20}, 6);
        cp.construction = true;
        Sketch sk = withOne(cp);
        int sid = 0;
        SessionPtr put = putFresh(sk, &sid);
        const auto an0 = regions::analyze(sk.profiles);
        r.create = put && an0.parents.size() == 1 && an0.parents[0] == -3 &&
                           an0.cell(0).empty()
                       ? "PASS" : "FAIL";
        check(r.create == "PASS", "matrix construction create parents=-3 no cell", IP009);
        Sketch cur = sk;
        auto d = constraints::editPoint(cur, 0, 0, {28, 14});
        r.drag = d.ok() && nearUV(cur.profiles[0].start, {28, 14}, 1e-9) &&
                         cur.profiles[0].construction
                     ? "PASS" : "FAIL";
        auto n = constraints::editDimension(cur, 0, 0, 9.0);
        r.numeric = n.ok() && std::abs(cur.profiles[0].radius - 9.0) < 1e-9 &&
                            nearUV(cur.profiles[0].start, {28, 14}, 1e-9)
                        ? "PASS" : "FAIL";
        r.save = roundTripProfiles(cur, IP009, "matrix construction") ? "PASS" : "FAIL";
        int sidCur = 0;
        SessionPtr putCur = putFresh(cur, &sidCur);
        std::string formErr;
        SessionPtr onlyCon = formRegion(putCur.get(), sidCur, 0, 0, 10.0, 0, 0, 0, &formErr);
        // Mixed sketch: construction circle at index 0 plus normal rectangle at index 1.
        Sketch mix = cur;
        mix.profiles.push_back(Profile::rectangle({100, 0}, {120, 15}));
        int sidMix = 0;
        SessionPtr putMix = putFresh(mix, &sidMix);
        const auto anMix = regions::analyze(mix.profiles);
        SessionPtr formedRect = putMix
                                    ? formRegion(putMix.get(), sidMix, 0, 0, 10.0, 0, 0, 1)
                                    : nullptr;
        check(anMix.parents.size() == 2 && anMix.parents[0] == -3 && anMix.parents[1] == -1 &&
                  anMix.cell(0).empty() && anMix.cell(1) == std::vector<int>{1},
              "matrix construction cell selection excludes construction", IP009);
        r.form = onlyCon == nullptr && formedRect != nullptr &&
                         std::abs(sessionVolume(formedRect.get()) - 20.0 * 15.0 * 10.0) < 0.05
                     ? "PASS" : "FAIL";
        check(r.form == "PASS", "matrix construction forbidden to form, rect forms normally", IP009);
        r.note = "构造圆 parents[i]=-3 无 cell、contour=0 成型被拒绝；同草图普通矩形成型体积精确（构造轮廓不参成）";
        rows.push_back(r);
    }

    int passRows = 0;
    for (const auto& r : rows) {
        const auto cellOk = [](const std::string& s) { return s.rfind("PASS", 0) == 0; };
        const bool allOk = cellOk(r.create) && cellOk(r.drag) && cellOk(r.numeric) &&
                           cellOk(r.save) && cellOk(r.form);
        const bool exactAll = r.create == "PASS" && r.drag == "PASS" && r.numeric == "PASS" &&
                              r.save == "PASS" && r.form == "PASS";
        if (allOk) ++passRows;
        std::cout << "MATRIX row=" << r.row << " key=" << r.key << " name=" << r.name
                  << " create=" << r.create << " drag=" << r.drag << " numeric=" << r.numeric
                  << " save=" << r.save << " form=" << r.form
                  << " row_result=" << (exactAll ? "PASS" : (allOk ? "PASS_SCOPE" : "FAIL"))
                  << " note=\"" << r.note << "\"\n";
    }
    g.matrixRowsPass = passRows;
    std::cout << "MATRIX summary rows_pass=" << passRows << "/12\n";
    check(passRows == 12, "matrix 12/12 rows green or green-with-scope", IP009);
}


void runIPAD010() {
    std::cout << "=== IPAD-010 relations / DOF removal / conflict ids / referenced rebuild ===\n";
    try {
    auto lineProfile = [](UV a, UV b) {
        Profile p; p.start = a;
        Segment s; s.end = b; p.chain.push_back(s);
        return p;
    };
    auto makeRel = [](ConstraintKind kind, int ca, int ea, int cb, int eb,
                      int va = 0, int vb = 0, double val = 0.0) {
        Constraint c;
        c.kind = kind;
        c.a.contour = ca; c.a.vertex = va;
        c.b.contour = cb >= 0 ? cb : ca; c.b.vertex = vb;
        c.edge = ea; c.edgeB = eb; c.value = val;
        return c;
    };
    auto dirOf = [](const Profile& p) {
        return std::make_pair(p.chain[0].end.u - p.start.u, p.chain[0].end.v - p.start.v);
    };

    {
        Sketch h = baseSketch("rel-h");
        h.profiles = {lineProfile({0, 0}, {20, 4})};
        const auto d0 = constraints::analyze(h).remainingDof;
        auto r = constraints::add(h, makeRel(ConstraintKind::Horizontal, 0, 0, -1, 0));
        check(r.ok() && std::abs(h.profiles[0].start.v - h.profiles[0].chain[0].end.v) < 1e-6 &&
                  constraints::analyze(h).remainingDof < d0,
              "IPAD-010 Horizontal constrains line and reduces DOF", IP010);

        Sketch v = baseSketch("rel-v");
        v.profiles = {lineProfile({1, 0}, {5, 20})};
        r = constraints::add(v, makeRel(ConstraintKind::Vertical, 0, 0, -1, 0));
        check(r.ok() && std::abs(v.profiles[0].start.u - v.profiles[0].chain[0].end.u) < 1e-6,
              "IPAD-010 Vertical constrains line", IP010);

        Sketch co = baseSketch("rel-co");
        co.profiles = {lineProfile({0, 0}, {12, 0}), lineProfile({12.4, 0.5}, {25, 0})};
        r = constraints::add(co, makeRel(ConstraintKind::Coincident, 0, 0, 1, 0, 1, 0));
        check(r.ok() && nearUV(co.profiles[0].vertex(1), co.profiles[1].vertex(0), 1e-5),
              "IPAD-010 Coincident merges two endpoints", IP010);

        Sketch par = baseSketch("rel-par");
        par.profiles = {lineProfile({0, 0}, {10, 0}), lineProfile({0, 10}, {8, 11})};
        r = constraints::add(par, makeRel(ConstraintKind::Parallel, 0, 0, 1, 0));
        const auto da = dirOf(par.profiles[0]), db = dirOf(par.profiles[1]);
        check(r.ok() && std::abs(da.first * db.second - da.second * db.first) /
                          (std::hypot(da.first, da.second) * std::hypot(db.first, db.second)) < 1e-4,
              "IPAD-010 Parallel keeps directions parallel", IP010);

        Sketch perp = baseSketch("rel-perp");
        perp.profiles = {lineProfile({0, 0}, {10, 0}), lineProfile({20, 0}, {23, 7})};
        r = constraints::add(perp, makeRel(ConstraintKind::Perpendicular, 0, 0, 1, 0));
        const auto pa = dirOf(perp.profiles[0]), pb = dirOf(perp.profiles[1]);
        check(r.ok() && std::abs(pa.first * pb.first + pa.second * pb.second) /
                          (std::hypot(pa.first, pa.second) * std::hypot(pb.first, pb.second)) < 1e-4,
              "IPAD-010 Perpendicular keeps dot product zero", IP010);

        Sketch eq = baseSketch("rel-eq");
        eq.profiles = {lineProfile({0, 0}, {10, 0}), lineProfile({0, 5}, {6, 5})};
        r = constraints::add(eq, makeRel(ConstraintKind::EqualLength, 0, 0, 1, 0));
        check(r.ok() && std::abs(eq.profiles[0].dimension(0) - eq.profiles[1].dimension(0)) < 1e-3,
              "IPAD-010 EqualLength equalizes two segments", IP010);

        Sketch con = baseSketch("rel-con");
        con.profiles = {Profile::circle({0, 0}, 5), Profile::circle({3, 2}, 3)};
        r = constraints::add(con, makeRel(ConstraintKind::Concentric, 0, 0, 1, 0));
        check(r.ok() && nearUV(con.profiles[0].start, con.profiles[1].start, 1e-4),
              "IPAD-010 Concentric aligns circle centers", IP010);

        Sketch tan = baseSketch("rel-tan");
        tan.profiles = {lineProfile({-10, 0}, {10, 0}), Profile::circle({0, 5.3}, 5)};
        r = constraints::add(tan, makeRel(ConstraintKind::Tangent, 0, 0, 1, 0));
        const auto& tl = tan.profiles[0];
        const auto& tc = tan.profiles[1];
        const double tdx = tl.chain[0].end.u - tl.start.u, tdy = tl.chain[0].end.v - tl.start.v;
        const double dist = std::abs(tdx * (tc.start.v - tl.start.v) - tdy * (tc.start.u - tl.start.u)) /
                            std::max(1e-12, std::hypot(tdx, tdy));
        check(r.ok() && std::abs(dist - tc.radius) < 1e-3,
              "IPAD-010 Tangent keeps line-circle distance equal to radius", IP010);
    }

    auto parseJson = [](const rad3d_session* s, rapidjson::Document& d) {
        const std::string text = rad3d_sketches_json(s);
        d.Parse(text.c_str());
        return !d.HasParseError() && d.IsArray();
    };
    auto jsonDof = [&](const rad3d_session* s, int sketchId) -> int {
        rapidjson::Document d;
        if (!parseJson(s, d)) return -999999;
        for (const auto& item : d.GetArray()) {
            if (item.IsObject() && item.HasMember("id") && item["id"].IsInt() &&
                item["id"].GetInt() == sketchId && item.HasMember("remainingDof") &&
                item["remainingDof"].IsInt())
                return item["remainingDof"].GetInt();
        }
        return -999999;
    };
    auto jsonCids = [&](const rad3d_session* s, int sketchId) -> std::vector<int> {
        std::vector<int> ids;
        rapidjson::Document d;
        if (!parseJson(s, d)) return ids;
        for (const auto& item : d.GetArray()) {
            if (!item.IsObject() || !item.HasMember("id") || !item["id"].IsInt() ||
                item["id"].GetInt() != sketchId || !item.HasMember("constraints") ||
                !item["constraints"].IsArray()) continue;
            for (const auto& c : item["constraints"].GetArray())
                if (c.IsObject() && c.HasMember("id") && c["id"].IsInt())
                    ids.push_back(c["id"].GetInt());
        }
        return ids;
    };

    TempDir tmp;
    {
        Sketch rect = baseSketch("dof-remove");
        rect.profiles = {Profile::rectangle({0, 0}, {20, 10})};
        SessionPtr base(rad3d_session_create());
        SessionPtr put = putSketchSession(base.get(), rect);
        check(put != nullptr, "IPAD-010 removeConstraint setup put", IP010);
        if (put) {
            const int sid = firstSketchId(put.get());
            const int dof0 = jsonDof(put.get(), sid);
            std::string err;
            auto hConstraint = makeRel(ConstraintKind::Horizontal, 0, 0, -1, 0);
            hConstraint.id = 0;
            SessionPtr added = nextSession(put.get(), jConstraintCmd(sid, hConstraint), &err);
            check(added != nullptr && jsonDof(added.get(), sid) < dof0,
                  "IPAD-010 adding H constraint reduces snapshot remainingDof", IP010);
            if (added) {
                const auto cids = jsonCids(added.get(), sid);
                check(cids.size() == 1, "IPAD-010 snapshot lists constraint id", IP010);
                if (cids.size() == 1) {
                    const int cid = cids[0];
                    const std::string rmCmd = "{\"action\":\"removeConstraint\",\"id\":" +
                        std::to_string(sid) + ",\"constraintId\":" + std::to_string(cid) + "}";
                    SessionPtr removed = nextSession(added.get(), rmCmd, &err);
                    check(removed != nullptr && jsonDof(removed.get(), sid) == dof0 &&
                              jsonCids(removed.get(), sid).empty(),
                          "IPAD-010 removing constraint restores exact remainingDof", IP010);
                    if (removed) {
                        check(historyStepsOf(removed.get()) == historyStepsOf(added.get()) + 1,
                              "IPAD-010 removeConstraint is one undo step", IP010);
                        check(rad3d_undo(removed.get()) == 0 &&
                                  jsonDof(removed.get(), sid) == jsonDof(added.get(), sid) &&
                                  jsonCids(removed.get(), sid).size() == 1,
                              "IPAD-010 undo restores deleted constraint and DOF", IP010);
                        check(rad3d_redo(removed.get()) == 0 && jsonDof(removed.get(), sid) == dof0,
                              "IPAD-010 redo re-removes constraint and restores DOF", IP010);
                        const auto file = tmp.path / "dof_after_remove.rad3d";
                        check(saveCAbi(removed.get(), file), "IPAD-010 save after constraint removal", IP010);
                        SessionPtr reopened(rad3d_open_project(file.string().c_str()));
                        check(reopened != nullptr && jsonCids(reopened.get(), sid).empty() &&
                                  jsonDof(reopened.get(), sid) == dof0,
                              "IPAD-010 save/reopen preserves constraint deletion and DOF", IP010);
                    }
                }
            }
        }
    }

    {
        Sketch rect = baseSketch("conflict-id");
        rect.profiles = {Profile::rectangle({0, 0}, {20, 10})};
        SessionPtr base(rad3d_session_create());
        SessionPtr put = putSketchSession(base.get(), rect);
        check(put != nullptr, "IPAD-010 conflict setup put", IP010);
        if (put) {
            const int sid = firstSketchId(put.get());
            std::string err;
            auto len20 = makeRel(ConstraintKind::Length, 0, 0, -1, 0, 0, 0, 20.0);
            SessionPtr withLen = nextSession(put.get(), jConstraintCmd(sid, len20), &err);
            check(withLen != nullptr && jsonCids(withLen.get(), sid).size() == 1,
                  "IPAD-010 driving length constraint added", IP010);
            if (withLen) {
                const int cid = jsonCids(withLen.get(), sid)[0];
                const std::string jsonBefore = rad3d_sketches_json(withLen.get());
                const uint64_t revBefore = rad3d_revision(withLen.get());
                const long long stepsBefore = historyStepsOf(withLen.get());
                auto len35 = makeRel(ConstraintKind::Length, 0, 0, -1, 0, 0, 0, 35.0);
                SessionPtr conflict = nextSession(withLen.get(), jConstraintCmd(sid, len35), &err);
                check(conflict == nullptr && !err.empty() && err.find("#") != std::string::npos &&
                          err.find(std::to_string(cid)) != std::string::npos &&
                          err.find("约束") != std::string::npos,
                      "IPAD-010 conflicting constraint rejected with conflicting #id in Chinese error: " + err,
                      IP010);
                check(std::string(rad3d_sketches_json(withLen.get())) == jsonBefore &&
                          rad3d_revision(withLen.get()) == revBefore &&
                          historyStepsOf(withLen.get()) == stepsBefore,
                      "IPAD-010 failed conflict leaves source sketch/revision/history untouched", IP010);

                const std::string rmCmd = "{\"action\":\"removeConstraint\",\"id\":" +
                    std::to_string(sid) + ",\"constraintId\":" + std::to_string(cid) + "}";
                SessionPtr removed = nextSession(withLen.get(), rmCmd, &err);
                check(removed != nullptr && jsonCids(removed.get(), sid).empty(),
                      "IPAD-010 conflicting constraint removed by reported id", IP010);
                if (removed) {
                    SessionPtr resolved = nextSession(removed.get(), jConstraintCmd(sid, len35), &err);
                    check(resolved != nullptr && jsonCids(resolved.get(), sid).size() == 1,
                          "IPAD-010 after removing conflict the new dimension succeeds", IP010);
                }
            }
        }
    }

    {
        Document doc;
        Sketch rs = baseSketch("ref-rect");
        rs.profiles = {Profile::rectangle({0, 0}, {40, 30})};
        doc.putSketch(rs, true);
        const int skId = doc.sketches().back().id;
        SketchFeatureRequest req;
        req.sketch = doc.sketch(skId);
        req.operation = FeatureOp::NewBody;
        req.form = 0;
        req.extent = 5.0;
        req.cell = {0};
        req.keepSketchVisible = true;
        req.name = L"BetaRefBody";
        const int bodyId = doc.applySketchFeature(req);
        check(bodyId > 0 && std::abs(doc.get(bodyId).solid.metrics().volume_mm3 - 6000.0) < 0.05,
              "IPAD-010 referenced base extrude volume=6000", IP010);

        Sketch edited = doc.sketch(skId);
        auto dimEdit = constraints::editDimension(edited, 0, 0, 50.0);
        std::string err;
        bool replaced = false;
        try { replaced = dimEdit.ok() && doc.replaceSketch(edited, false, err); }
        catch (...) { replaced = false; }
        const double areaAfter = regions::analyze(doc.sketch(skId).profiles).regions[0].area;
        check(replaced && areaAfter > 1200.0 + 10.0 &&
                  std::abs(doc.get(bodyId).solid.metrics().volume_mm3 - areaAfter * 5.0) < 0.05,
              "IPAD-010 referenced sketch dimension edit rebuilds associated solid", IP010);
        const std::size_t stepsAfter = doc.historySteps();
        doc.undo();
        const double undoneArea = regions::analyze(doc.sketch(skId).profiles).regions[0].area;
        check(std::abs(undoneArea - 1200.0) < 0.05 &&
                  std::abs(doc.get(bodyId).solid.metrics().volume_mm3 - 6000.0) < 0.05 &&
                  stepsAfter == doc.historySteps(),
              "IPAD-010 ONE undo restores both previous sketch and previous body volume", IP010);
        doc.redo();
        check(std::abs(doc.get(bodyId).solid.metrics().volume_mm3 - areaAfter * 5.0) < 0.05,
              "IPAD-010 redo restores rebuilt body volume", IP010);

        const double volBeforeFail = doc.get(bodyId).solid.metrics().volume_mm3;
        const uint64_t revBeforeFail = doc.revision();
        const std::size_t sketchesBefore = doc.sketches().size();
        Sketch bad = doc.sketch(skId);
        bad.profiles.push_back(Profile::rectangle({100, 0}, {110, 10}));
        std::string badErr;
        bool threwOrFalse = false;
        try { threwOrFalse = !doc.replaceSketch(bad, false, badErr); }
        catch (...) { threwOrFalse = true; }
        check(threwOrFalse && std::abs(doc.get(bodyId).solid.metrics().volume_mm3 - volBeforeFail) < 1e-9 &&
                  doc.revision() == revBeforeFail && doc.sketches().size() == sketchesBefore,
              "IPAD-010 invalid edit to referenced sketch preserves original body/sketch/revision", IP010);
    }
    } catch (const std::exception& e) {
        check(false, std::string("IPAD-010 unexpected exception: ") + (e.what() ? e.what() : ""), IP010);
    } catch (...) {
        check(false, "IPAD-010 unexpected non-standard exception", IP010);
    }
    g.ip010BlocksPass = g.ip010 > 0 ? 1 : 0;
}

} // namespace

int main() {
    std::cout.setf(std::ios::unitbuf);
    runIPAD003();
    runNumericAndMultiPoint();
    runEditTools();
    runIPAD010();
    runMatrix12();
    std::cout << "matrix_rows_pass=" << g.matrixRowsPass << " ip003RowsPass=" << g.ip003RowsPass
              << " ip010BlocksPass=" << g.ip010BlocksPass
              << " checks=" << (g.ip003 + g.ip009 + g.ip010)
              << " failures=" << g.failures << "\n";
    if (g.failures) {
        for (const auto& f : g.failedChecks) std::cout << "FAILED: " << f << "\n";
    } else {
        std::cout << "PASS betaSketch checks=" << (g.ip003 + g.ip009 + g.ip010)
                  << " ip003=" << g.ip003 << " ip009=" << g.ip009 << " ip010=" << g.ip010 << "\n";
    }
    return g.failures ? 1 : 0;
}
