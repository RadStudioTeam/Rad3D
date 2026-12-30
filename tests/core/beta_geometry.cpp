// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
// IPAD-008 geometry failure atomicity and IPAD-011 core modeling tool matrix tests.
// Self-contained C++20 test executable (not registered in CMakeLists in this wave).
// Uses only public rad3d APIs and removes all temporary files via RAII.

#include <rad3d/advanced.hpp>
#include <rad3d/constraints.hpp>
#include <rad3d/document.hpp>
#include <rad3d/files.hpp>
#include <rad3d/regions.hpp>
#include <rad3d/sketch.hpp>
#include <rad3d/solid.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <limits>
#include <map>
#include <numbers>
#include <random>
#include <ranges>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace rad3d;

namespace {
namespace fs = std::filesystem;

constexpr double kPi = std::numbers::pi;

bool containsText(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

bool hasChinese(const std::string& text) {
    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        std::uint32_t cp = 0;
        std::size_t len = 1;
        if (c < 0x80) { cp = c; len = 1; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < text.size()) { cp = c & 0x1F; len = 2; }
        else if ((c & 0xF0) == 0xE0 && i + 2 < text.size()) { cp = c & 0x0F; len = 3; }
        else if ((c & 0xF8) == 0xF0 && i + 3 < text.size()) { cp = c & 0x07; len = 4; }
        else { ++i; continue; }
        if (len > 1) {
            for (std::size_t k = 1; k < len; ++k)
                cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
        }
        if (cp >= 0x4E00 && cp <= 0x9FFF) return true;
        i += len;
    }
    return false;
}

bool nearAbs(double a, double b, double eps) {
    return std::isfinite(a) && std::isfinite(b) && std::abs(a - b) <= eps;
}

bool nearRel(double a, double b, double rel, double absFloor = 1e-4) {
    return std::isfinite(a) && std::isfinite(b) &&
           std::abs(a - b) <= std::max(absFloor, std::abs(b) * rel);
}

bool nearPoint(Point a, Point b, double eps = 1e-3) {
    return std::hypot(a.x - b.x, std::hypot(a.y - b.y, a.z - b.z)) <= eps;
}

struct TempDir {
    fs::path path;
    explicit TempDir(const std::string& tag) {
        static std::atomic<int> counter{0};
        std::random_device rd;
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const std::string name = "rad3d-beta-geo-" + tag + "-" +
            std::to_string(stamp % 1000000000LL) + "-" + std::to_string(rd() % 100000) +
            "-" + std::to_string(counter++);
        path = fs::temp_directory_path() / name;
        std::error_code ec;
        fs::create_directories(path, ec);
        if (ec) throw std::runtime_error("Cannot create temp dir: " + ec.message());
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

struct ThrowInfo {
    bool threw = false;
    bool invalidArg = false;
    bool runtimeErr = false;
    bool nonStd = false;
    std::string message;
};

template <class F>
ThrowInfo captureThrow(F&& fn) {
    ThrowInfo out;
    try {
        fn();
    } catch (const std::invalid_argument& e) {
        out.threw = true; out.invalidArg = true;
        out.message = e.what() ? e.what() : "";
    } catch (const std::runtime_error& e) {
        out.threw = true; out.runtimeErr = true;
        out.message = e.what() ? e.what() : "";
    } catch (const std::exception& e) {
        out.threw = true;
        out.message = e.what() ? e.what() : "";
    } catch (...) {
        out.threw = true; out.nonStd = true;
        out.message = "<non-std exception>";
    }
    return out;
}

struct BodySnapshot {
    int id = 0;
    bool visible = true;
    double volume = 0;
    int solidCount = 0;
    std::array<double, 3> size{};
    Point center{};
};

struct DocSnapshot {
    std::uint64_t rev = 0;
    std::size_t historySteps = 0;
    bool canUndo = false, canRedo = false;
    int nextBodyId = 0, nextSketchId = 0;
    bool detached = false, needsRebuild = false;
    std::size_t featureCount = 0;
    std::vector<bool> featureBroken;
    std::vector<BodySnapshot> bodies;
    std::vector<int> sketchIds;
};

DocSnapshot snap(const Document& doc) {
    DocSnapshot s;
    s.rev = doc.revision();
    s.historySteps = doc.historySteps();
    s.canUndo = doc.canUndo();
    s.canRedo = doc.canRedo();
    s.nextBodyId = doc.nextBodyId();
    s.nextSketchId = doc.nextSketchId();
    s.detached = doc.featureHistory().detached;
    s.needsRebuild = doc.featureHistory().needsRebuild;
    s.featureCount = doc.featureHistory().list.size();
    for (const auto& f : doc.featureHistory().list) s.featureBroken.push_back(f.broken);
    for (const auto& b : doc.bodies()) {
        BodySnapshot bs;
        bs.id = b.id;
        bs.visible = b.visible;
        if (!b.solid.isMesh()) {
            const auto m = b.solid.metrics();
            bs.volume = m.volume_mm3;
            bs.solidCount = m.solid_count;
            bs.size = m.size_mm;
            bs.center = b.solid.center();
        }
        s.bodies.push_back(bs);
    }
    for (const auto& sk : doc.sketches()) s.sketchIds.push_back(sk.id);
    return s;
}

bool sameGeometry(const DocSnapshot& a, const DocSnapshot& b, std::string* why = nullptr) {
    auto fail = [&](const std::string& msg) {
        if (why) *why = msg;
        return false;
    };
    if (a.bodies.size() != b.bodies.size())
        return fail("body count " + std::to_string(a.bodies.size()) + " != " + std::to_string(b.bodies.size()));
    if (a.sketchIds != b.sketchIds) return fail("sketch ids/order differ");
    for (std::size_t i = 0; i < a.bodies.size(); ++i) {
        const auto& x = a.bodies[i];
        const auto& y = b.bodies[i];
        if (x.id != y.id || x.visible != y.visible || x.solidCount != y.solidCount)
            return fail("body identity/visibility/solidCount differ at " + std::to_string(i));
        if (!nearRel(x.volume, y.volume, 1e-6, 1e-3))
            return fail("body volume " + std::to_string(x.volume) + " != " + std::to_string(y.volume));
        for (int k = 0; k < 3; ++k)
            if (!nearAbs(x.size[k], y.size[k], 0.01))
                return fail("body bbox size differs");
        if (!nearPoint(x.center, y.center, 1e-3))
            return fail("body center differs");
    }
    return true;
}

bool sameUnchanged(const DocSnapshot& a, const DocSnapshot& b, std::string* why = nullptr) {
    std::string geoWhy;
    if (!sameGeometry(a, b, &geoWhy)) {
        if (why) *why = "geometry: " + geoWhy;
        return false;
    }
    if (a.rev != b.rev) {
        if (why) *why = "revision changed " + std::to_string(a.rev) + "->" + std::to_string(b.rev);
        return false;
    }
    if (a.historySteps != b.historySteps || a.canUndo != b.canUndo || a.canRedo != b.canRedo) {
        if (why) *why = "undo/redo state changed (steps " + std::to_string(a.historySteps) + "->" +
                        std::to_string(b.historySteps) + ")";
        return false;
    }
    if (a.nextBodyId != b.nextBodyId || a.nextSketchId != b.nextSketchId ||
        a.featureCount != b.featureCount || a.featureBroken != b.featureBroken ||
        a.detached != b.detached || a.needsRebuild != b.needsRebuild) {
        if (why) *why = "document id/feature counters or flags changed";
        return false;
    }
    return true;
}

struct Runner {
    int failures = 0;
    int assertions = 0;
    int cases = 0;
    std::string category = "GENERAL";
    std::string group;
    std::string name;
    std::map<std::string, int> catCases, catFailures, catAssertions;
    std::map<std::string, std::map<char, int>> toolCells;

    void begin(const std::string& cat, const std::string& grp, const std::string& nm) {
        category = cat; group = grp; name = nm;
        ++cases;
        ++catCases[cat];
    }
    void toolCase(const std::string& tool, char cell, const std::string& sub) {
        ++toolCells[tool][cell];
        begin("IPAD-011", tool, std::string(1, cell) + "-" + sub);
    }
    void check(bool ok, const std::string& detail, int line) {
        ++assertions;
        ++catAssertions[category];
        if (!ok) {
            ++failures;
            ++catFailures[category];
            std::cout << "[FAIL] " << category << "/" << group << "/" << name
                      << " @" << line << ": " << detail << "\n" << std::flush;
        }
    }
    int cellCount(const std::string& tool, char c) const {
        auto it = toolCells.find(tool);
        if (it == toolCells.end()) return 0;
        auto jt = it->second.find(c);
        return jt == it->second.end() ? 0 : jt->second;
    }
};

Runner g;

#define CHECK(cond) g.check(static_cast<bool>(cond), #cond, __LINE__)
#define CHECKM(cond, msg) g.check(static_cast<bool>(cond), (msg), __LINE__)

void requireThrowsStd(const ThrowInfo& info, const std::string& label, bool chinese, int line) {
    g.check(info.threw && !info.nonStd, label + " must throw std::exception; got=" +
            std::string(info.nonStd ? "non-std" : (info.threw ? info.message : "<none>")), line);
    if (info.threw) {
        g.check(!info.message.empty(), label + " non-empty message", line);
        if (chinese)
            g.check(hasChinese(info.message), label + " message must carry Chinese reason: " + info.message, line);
    }
}

// validFn must be a single-commit Document operation (advances revision by exactly 1).
template <class Failing, class Valid, class VerifyValid>
void atomicProtocol(Document& doc, const std::string& label,
                    Failing failing, Valid valid, VerifyValid verifyValid,
                    bool chinese = true) {
    const DocSnapshot before = snap(doc);
    const ThrowInfo info = captureThrow(failing);
    requireThrowsStd(info, label + " reject", chinese, __LINE__);
    std::string why;
    const DocSnapshot afterFail = snap(doc);
    CHECKM(sameUnchanged(before, afterFail, &why), label + " unchanged after failure: " + why);

    const ThrowInfo validInfo = captureThrow(valid);
    g.check(!validInfo.threw && !validInfo.nonStd,
            label + " subsequent valid op must succeed, got: " + validInfo.message, __LINE__);
    if (validInfo.threw) return;
    try {
        verifyValid();
    } catch (const std::exception& e) {
        CHECKM(false, std::string(label + " verifyValid threw: ") + e.what());
        return;
    }
    const DocSnapshot afterValid = snap(doc);
    g.check(afterValid.rev == before.rev + 1, label + " valid op advances rev by exactly 1", __LINE__);

    const ThrowInfo undoInfo = captureThrow([&] { doc.undo(); });
    g.check(!undoInfo.threw, label + " undo after valid op succeeds", __LINE__);
    const DocSnapshot afterUndo = snap(doc);
    std::string undoWhy;
    g.check(sameGeometry(before, afterUndo, &undoWhy),
            label + " single undo returns exactly to initial geometry: " + undoWhy, __LINE__);
    g.check(afterUndo.rev == before.rev + 2,
            label + " failure produced no undo/rev step (expected rev before+2, got " +
            std::to_string(afterUndo.rev) + ")", __LINE__);
    g.check(afterUndo.canUndo == before.canUndo && afterUndo.canRedo &&
            afterUndo.featureCount == before.featureCount,
            label + " single undo restores undo/feature boundary", __LINE__);
}

// Bool-returning rebuild APIs (updateFeature / updateFeatureSketch / rebuildFeatureHistory):
// either throw a std exception or return false; in both cases geometry/rev/undo stay put.
template <class FailingBool, class Valid>
void boolRebuildAtomicity(Document& doc, const std::string& label,
                          FailingBool failingBool, const std::string& errKeyword,
                          Valid validAfter) {
    // failingBool(std::string& err) returns the API's boolean result.
    const DocSnapshot before = snap(doc);
    bool rejected = false;
    std::string errorText;
    bool nonStd = false;
    try {
        const bool ok = failingBool(errorText);
        rejected = !ok;
    } catch (const std::invalid_argument& e) {
        rejected = true;
        errorText = e.what() ? e.what() : "";
    } catch (const std::runtime_error& e) {
        rejected = true;
        errorText = e.what() ? e.what() : "";
    } catch (const std::exception& e) {
        rejected = true;
        errorText = e.what() ? e.what() : "";
    } catch (...) {
        nonStd = true;
    }
    CHECKM(!nonStd, label + " failure must never throw non-std exception");
    CHECKM(rejected, label + " failing rebuild must be rejected");
    CHECKM(!errorText.empty(), label + " error string/message non-empty");
    if (!errKeyword.empty())
        CHECKM(containsText(errorText, errKeyword), label + " error contains '" + errKeyword + "': " + errorText);
    std::string why;
    CHECKM(sameGeometry(before, snap(doc), &why), label + " failure keeps last valid geometry: " + why);
    const DocSnapshot now = snap(doc);
    CHECKM(now.rev == before.rev && now.historySteps == before.historySteps &&
           now.canUndo == before.canUndo, label + " failure preserves revision and undo stack");
    const ThrowInfo vi = captureThrow(validAfter);
    CHECKM(!vi.threw, label + " subsequent valid operation succeeds: " + vi.message);
    doc.undo();
    const DocSnapshot afterUndo = snap(doc);
    CHECKM(sameGeometry(before, afterUndo), label + " one undo after subsequent valid op restores initial geometry");
    CHECKM(afterUndo.rev == before.rev + 2, label + " failed rebuild recorded no revision/undo step");
}

Plane xyPlane(double z = 0) {
    return Plane{{0, 0, z}, {0, 0, 1}, {1, 0, 0}};
}

Sketch rectSketch(UV a, UV b, double z = 0, const wchar_t* name = L"草图") {
    Sketch s;
    s.name = name;
    s.plane = xyPlane(z);
    s.profiles = {Profile::rectangle(a, b)};
    s.visible = true;
    return s;
}

Sketch circleSketch(UV c, double r, double z = 0, const wchar_t* name = L"圆草图") {
    Sketch s;
    s.name = name;
    s.plane = xyPlane(z);
    s.profiles = {Profile::circle(c, r)};
    s.visible = true;
    return s;
}

SketchFeatureRequest formReq(Sketch sk, FeatureOp op, double extent, int target = 0,
                             bool reverse = false, int form = 0, const wchar_t* name = L"成型") {
    SketchFeatureRequest req;
    req.sketch = std::move(sk);
    req.operation = op;
    req.form = form;
    req.extent = extent;
    req.reverse = reverse;
    req.targetBodyId = target;
    req.name = name;
    return req;
}

ToolParams toolOf(ToolKind kind, double value = 0, std::vector<int> elements = {},
                  Point vec = {}, int axis = 2, int count = 2, bool keep = false) {
    ToolParams p;
    p.kind = kind;
    p.value = value;
    p.elements = std::move(elements);
    p.vector = vec;
    p.axis = axis;
    p.count = count;
    p.keep = keep;
    return p;
}

int verticalEdge(const Solid& s, double x, double y) {
    for (int i = 1; i <= s.edgeCount(); ++i) {
        const auto fp = s.edgeFingerprint(i);
        if (!fp.straight) continue;
        if (std::abs(fp.start.x - fp.end.x) > 1e-3 || std::abs(fp.start.y - fp.end.y) > 1e-3) continue;
        if (std::abs((fp.start.x + fp.end.x) * 0.5 - x) < 1e-3 &&
            std::abs((fp.start.y + fp.end.y) * 0.5 - y) < 1e-3) return i;
    }
    return 0;
}

int planarFaceAt(const Solid& s, Point normal, double planeCoord) {
    for (const auto& f : s.planarFaceFingerprints()) {
        const double nd = f.normal.x * normal.x + f.normal.y * normal.y + f.normal.z * normal.z;
        const double d = f.planeOrigin.x * normal.x + f.planeOrigin.y * normal.y + f.planeOrigin.z * normal.z;
        if (nd > 0.99 && std::abs(d - planeCoord) < 1e-3) return f.index;
    }
    return 0;
}

double slabVolume(const Solid& s, Point corner, double lx, double ly, double lz) {
    try {
        auto common = s.combine(BooleanOp::Common, Solid::box(lx, ly, lz, corner));
        return common.metrics().volume_mm3;
    } catch (const std::runtime_error&) {
        return 0.0;
    }
}

bool sameSketchGeometry(const Sketch& a, const Sketch& b) {
    if (a.profiles.size() != b.profiles.size() || a.constraints.size() != b.constraints.size()) return false;
    for (std::size_t i = 0; i < a.profiles.size(); ++i) {
        const auto& x = a.profiles[i];
        const auto& y = b.profiles[i];
        if (x.radius != y.radius || x.chain.size() != y.chain.size() ||
            x.start.u != y.start.u || x.start.v != y.start.v) return false;
        for (std::size_t k = 0; k < x.chain.size(); ++k) {
            if (x.chain[k].end.u != y.chain[k].end.u || x.chain[k].end.v != y.chain[k].end.v) return false;
        }
    }
    return true;
}

void verifyRoundTripFile(const Document& doc, const fs::path& file, const std::string& label) {
    files::SaveOptions opts;
    opts.backup = false;
    files::save(doc, file, opts);
    Document opened = files::open(file);
    CHECKM(!opened.canUndo() && !opened.canRedo(), label + " reopen has empty undo/redo stack");
    CHECKM(opened.revision() == doc.revision(), label + " reopen preserves document revision");
    std::string why;
    CHECKM(sameGeometry(snap(doc), snap(opened), &why), label + " reopen geometry matches: " + why);
    const auto& fBefore = doc.featureHistory().list;
    const auto& fAfter = opened.featureHistory().list;
    CHECKM(fBefore.size() == fAfter.size(), label + " reopen feature count matches");
    const std::size_t count = std::min(fBefore.size(), fAfter.size());
    for (std::size_t i = 0; i < count; ++i) {
        const Feature& a = fBefore[i];
        const Feature& b = fAfter[i];
        bool same = a.id == b.id && a.kind == b.kind && a.name == b.name &&
                    a.sketchId == b.sketchId && a.form == b.form && a.operation == b.operation &&
                    nearAbs(a.extent, b.extent, 1e-9) && a.reverse == b.reverse &&
                    a.targetBodyId == b.targetBodyId && a.resultBodyId == b.resultBodyId &&
                    a.regions == b.regions;
        if (a.kind == FeatureKind::ToolApply) {
            same = same && a.tool.kind == b.tool.kind && a.tool.axis == b.tool.axis &&
                   a.tool.count == b.tool.count && a.tool.keep == b.tool.keep &&
                   nearAbs(a.tool.value, b.tool.value, 1e-9) &&
                   nearPoint(a.tool.vector, b.tool.vector, 1e-9) &&
                   a.tool.elements == b.tool.elements;
        }
        if (a.kind == FeatureKind::Loft || a.kind == FeatureKind::Sweep)
            same = same && a.sketchIdB == b.sketchIdB && a.profileA == b.profileA && a.profileB == b.profileB;
        CHECKM(same, label + " reopen feature parameters match at index " + std::to_string(i));
    }
}

// ===========================================================================
// A. IPAD-008 (12 items)
// ===========================================================================

void runA01_A04() {
    g.begin("IPAD-008", "A01-zero-length-line", "reject-atomic-recover");
    {
        Sketch s = rectSketch({0, 0}, {10, 10});
        Profile line;
        line.start = {0, 0};
        line.chain.push_back({{0, 0}, {}, {}});
        s.profiles = {line};
        requireThrowsStd(captureThrow([&] { s.validate(); }), "zero line validate", false, __LINE__);
        const auto chk = constraints::check(s);
        CHECK(!chk.ok() && chk.code == constraints::Code::InvalidGeometry && !chk.message.empty());

        Document doc;
        doc.add(L"底座", Solid::box(20, 20, 10));
        atomicProtocol(doc, "A01 putSketch zero-length line",
                       [&] { doc.putSketch(s); },
                       [&] { (void)doc.putSketch(circleSketch({5, 5}, 3, 0, L"有效圆")); },
                       [&] { CHECK(doc.sketches().size() == 1); }, false);
        CHECK(doc.sketches().empty());
    }

    g.begin("IPAD-008", "A02-zero-radius-circle", "reject-atomic-recover");
    {
        CHECK(captureThrow([&] { Profile::circle({0, 0}, 0); }).invalidArg);
        CHECK(captureThrow([&] { Profile::circle({0, 0}, -2); }).invalidArg);
        Sketch tiny = circleSketch({0, 0}, 1, 0);
        tiny.profiles[0].radius = 1e-9;
        requireThrowsStd(captureThrow([&] { tiny.validate(); }), "tiny circle validate", false, __LINE__);
        CHECK(!constraints::check(tiny).ok());
        Sketch zeroR = circleSketch({0, 0}, 2, 0);
        zeroR.profiles[0].radius = 0;
        CHECK(captureThrow([&] { zeroR.validate(); }).threw);

        Document doc;
        doc.add(L"底座", Solid::box(20, 20, 10));
        atomicProtocol(doc, "A02 putSketch zero radius",
                       [&] { doc.putSketch(tiny); },
                       [&] { (void)doc.putSketch(circleSketch({10, 10}, 4, 0, L"合法圆")); },
                       [&] { CHECK(doc.sketches().size() == 1 && nearAbs(doc.sketches()[0].profiles[0].radius, 4, 1e-9)); },
                       false);
        CHECK(doc.sketches().empty());
    }

    g.begin("IPAD-008", "A03-self-intersecting-form", "reject-atomic-recover");
    {
        Profile bowtie;
        bowtie.start = {0, 0};
        bowtie.chain = {{{20, 20}, {}, {}}, {{0, 20}, {}, {}}, {{20, 0}, {}, {}}, {{0, 0}, {}, {}}};
        const auto analysis = regions::analyze({bowtie});
        CHECK(!analysis.ok() && !analysis.issues.empty() &&
              analysis.issues[0].kind == regions::IssueKind::SelfIntersection &&
              !analysis.issues[0].message.empty());
        const ThrowInfo formFail = captureThrow([&] { (void)Solid::form(xyPlane(0), {bowtie}, Form::Extrude, 5); });
        requireThrowsStd(formFail, "bowtie Solid::form", false, __LINE__);
        CHECK(formFail.invalidArg);

        Document doc;
        atomicProtocol(doc, "A03 applySketchFeature self-intersecting",
                       [&] { doc.applySketchFeature(formReq(Sketch{0, L"自交", xyPlane(0), {bowtie}, {}, true},
                                                          FeatureOp::NewBody, 8)); },
                       [&] { (void)doc.applySketchFeature(formReq(rectSketch({0, 0}, {10, 10}, 0),
                                                                 FeatureOp::NewBody, 5, 0, false, 0, L"正常拉伸")); },
                       [&] { CHECK(doc.bodies().size() == 1 && nearAbs(doc.bodies()[0].solid.metrics().volume_mm3, 500, 1e-3)); });
        CHECK(doc.bodies().empty() && doc.sketches().empty());
    }

    g.begin("IPAD-008", "A04-overlapping-profiles", "reject-atomic-recover");
    {
        std::vector<Profile> dup{Profile::rectangle({0, 0}, {10, 10}), Profile::rectangle({0, 0}, {10, 10})};
        const auto analysis = regions::analyze(dup);
        CHECK(!analysis.ok() && !analysis.issues.empty() && analysis.issues[0].kind == regions::IssueKind::Overlap);
        requireThrowsStd(captureThrow([&] { (void)Solid::form(xyPlane(0), dup, Form::Extrude, 5); }),
                         "duplicate Solid::form", false, __LINE__);
        CHECK(!regions::analyze({Profile::rectangle({0, 0}, {10, 10}), Profile::rectangle({5, 5}, {15, 15})}).ok());

        Document doc;
        Sketch badSk;
        badSk.name = L"重复轮廓";
        badSk.plane = xyPlane(0);
        badSk.profiles = dup;
        atomicProtocol(doc, "A04 applySketchFeature duplicate contours",
                       [&] { doc.applySketchFeature(formReq(badSk, FeatureOp::NewBody, 5)); },
                       [&] { (void)doc.applySketchFeature(formReq(rectSketch({20, 20}, {30, 30}, 0),
                                                                 FeatureOp::NewBody, 4, 0, false, 0, L"有效体")); },
                       [&] { CHECK(doc.bodies().size() == 1); });
        CHECK(doc.bodies().empty() && doc.sketches().empty());
    }
}

void runA05_A07() {
    g.begin("IPAD-008", "A05-oversized-fillet", "reject-recover-R3-undo");
    {
        auto box = Solid::box(20, 20, 20);
        const int edge = verticalEdge(box, 0, 0);
        CHECK(edge > 0);
        for (double r : {25.0, 50.0, 1000.0}) {
            const ThrowInfo ti = captureThrow([&] { (void)box.evaluate(toolOf(ToolKind::Fillet, r, {edge})); });
            requireThrowsStd(ti, "oversized fillet evaluate", true, __LINE__);
            CHECKM(containsText(ti.message, "Fillet") || containsText(ti.message, "圆角"), "fillet reason names Fillet");
        }
        CHECK(nearAbs(box.metrics().volume_mm3, 8000, 1e-6));

        Document doc;
        int id = doc.add(L"块", Solid::box(20, 20, 20));
        atomicProtocol(doc, "A05 applyToolFeature oversized fillet then R3",
                       [&] { doc.applyToolFeature(id, toolOf(ToolKind::Fillet, 25.0, {edge})); },
                       [&] { (void)doc.applyToolFeature(id, toolOf(ToolKind::Fillet, 3.0, {edge})); },
                       [&] {
                           const double v = doc.get(id).solid.metrics().volume_mm3;
                           CHECK(v < 8000 && v > 7800);
                       });
        CHECK(nearAbs(doc.get(id).solid.metrics().volume_mm3, 8000, 1e-6));
        CHECK(doc.featureHistory().list.empty());
    }

    g.begin("IPAD-008", "A06-shell-thickness", "success-and-all-failures");
    {
        Document doc;
        int id = doc.add(L"盒", Solid::box(20, 16, 12));
        doc.apply(id, toolOf(ToolKind::Shell, 2.0, {1}));
        const double expectedShell = 3840.0 - (20 - 2) * (16 - 4) * (12 - 4);
        CHECKM(nearAbs(doc.get(id).solid.metrics().volume_mm3, expectedShell, 0.02), "Shell S wall thickness volume");
        CHECK(nearAbs(slabVolume(doc.get(id).solid, {18.5, 5, 5}, 1.2, 4, 4), 1.2 * 4 * 4, 0.05));
        CHECK(slabVolume(doc.get(id).solid, {7, 7.5, 5}, 2, 2, 2) < 1e-4);
        doc.undo();
        CHECK(nearAbs(doc.get(id).solid.metrics().volume_mm3, 3840, 1e-6));

        for (const auto& bad : std::vector<ToolParams>{
                 toolOf(ToolKind::Shell, -2.0, {1}), toolOf(ToolKind::Shell, 0.0, {1}),
                 toolOf(ToolKind::Shell, 2.0, {}), toolOf(ToolKind::Shell, 2.0, {999}),
                 toolOf(ToolKind::Shell, 2.0, {0})}) {
            const DocSnapshot before = snap(doc);
            const ThrowInfo ti = captureThrow([&] { doc.applyToolFeature(id, bad); });
            requireThrowsStd(ti, "shell parameter failure", true, __LINE__);
            CHECKM(containsText(ti.message, "Shell") || containsText(ti.message, "抽壳"), "Shell reason keyword");
            CHECK(sameUnchanged(before, snap(doc)));
        }
        for (double w : {15.0, 50.0}) {
            Document d2;
            int b2 = d2.add(L"方块", Solid::box(20, 20, 20));
            const double shell2Vol = 8000.0 - (20.0 - 2.0) * (20.0 - 4.0) * (20.0 - 4.0);
            atomicProtocol(d2, "A06 overthick shell " + std::to_string(w),
                           [&] { d2.applyToolFeature(b2, toolOf(ToolKind::Shell, w, {1})); },
                           [&] { (void)d2.applyToolFeature(b2, toolOf(ToolKind::Shell, 2, {1})); },
                           [&] { CHECK(nearAbs(d2.get(b2).solid.metrics().volume_mm3, shell2Vol, 0.05)); });
            CHECK(nearAbs(d2.get(b2).solid.metrics().volume_mm3, 8000, 1e-6));
        }
    }

    g.begin("IPAD-008", "A07-boolean-no-intersection", "cut-common-fuse-contract");
    {
        {
            Document doc;
            int a = doc.add(L"A", Solid::box(10, 10, 10));
            int b = doc.add(L"B", Solid::box(10, 10, 10, {5, 0, 0}));
            doc.add(L"Far", Solid::box(5, 5, 5, {100, 100, 100}));
            atomicProtocol(doc, "A07 cutProfile no intersection",
                           [&] { doc.cutProfile(a, Solid::box(2, 2, 2, {50, 50, 50})); },
                           [&] { doc.combine(a, b, BooleanOp::Fuse, false); },
                           [&] { CHECK(doc.bodies().size() == 2 && nearAbs(doc.get(a).solid.metrics().volume_mm3, 1500, 1e-4)); });
            CHECK(doc.bodies().size() == 3);
        }
        {
            Document doc;
            int a = doc.add(L"A", Solid::box(10, 10, 10));
            int b = doc.add(L"B", Solid::box(10, 10, 10, {5, 0, 0}));
            int far = doc.add(L"Far", Solid::box(5, 5, 5, {100, 100, 100}));
            const DocSnapshot before = snap(doc);
            const ThrowInfo ti = captureThrow([&] { doc.combine(a, far, BooleanOp::Cut, false); });
            requireThrowsStd(ti, "combine Cut disjoint", true, __LINE__);
            CHECK(ti.runtimeErr && containsText(ti.message, "Nothing removed"));
            CHECK(sameUnchanged(before, snap(doc)));

            atomicProtocol(doc, "A07 combine Common disjoint",
                           [&] { doc.combine(a, far, BooleanOp::Common, false); },
                           [&] { doc.combine(a, b, BooleanOp::Cut, false); },
                           [&] { CHECK(nearAbs(doc.get(a).solid.metrics().volume_mm3, 500, 1e-5)); });
            CHECK(nearAbs(doc.get(a).solid.metrics().volume_mm3, 1000, 1e-5));
        }
        {
            Document doc;
            int a = doc.add(L"A", Solid::box(10, 10, 10));
            int huge = doc.add(L"Huge", Solid::box(40, 40, 40, {-10, -10, -10}));
            const DocSnapshot before = snap(doc);
            const ThrowInfo emptyCut = captureThrow([&] { doc.combine(a, huge, BooleanOp::Cut, false); });
            requireThrowsStd(emptyCut, "Cut empties target", true, __LINE__);
            CHECK(sameUnchanged(before, snap(doc)));
        }
        const auto boxA = Solid::box(10, 10, 10);
        const auto farBox = Solid::box(5, 5, 5, {100, 0, 0});
        CHECK(captureThrow([&] { (void)boxA.combine(BooleanOp::Cut, farBox); }).runtimeErr);
        CHECK(captureThrow([&] { (void)boxA.combine(BooleanOp::Common, farBox); }).runtimeErr);
        const auto fused = boxA.combine(BooleanOp::Fuse, farBox);
        CHECKM(fused.metrics().solid_count == 2 && nearAbs(fused.metrics().volume_mm3, 1125, 1e-6),
               "Fuse disjoint returns 2-solid compound (multi-solid boolean contract preserved)");

        Document fuseDoc;
        int fa = fuseDoc.add(L"FA", Solid::box(10, 10, 10));
        int fb = fuseDoc.add(L"FB", Solid::box(5, 5, 5, {100, 0, 0}));
        fuseDoc.combine(fa, fb, BooleanOp::Fuse, false);
        CHECK(fuseDoc.bodies().size() == 1 && fuseDoc.get(fa).solid.metrics().solid_count == 2 &&
              nearAbs(fuseDoc.get(fa).solid.metrics().volume_mm3, 1125, 1e-6));
        fuseDoc.undo();
        CHECK(fuseDoc.bodies().size() == 2);
        std::cout << "NOTE IPAD-008 Fuse disjoint contract: Document::combine(Fuse) on disjoint bodies succeeds "
                     "and yields one Body with solid_count=2 (undo restores separate bodies).\n";
    }
}

void runA08_A10(const fs::path& temp) {
    g.begin("IPAD-008", "A08-invalid-sweep-path", "advanced-and-document-reject");
    {
        Sketch sec = circleSketch({0, 0}, 3, 0, L"截面");
        Sketch disc;
        disc.name = L"两轮廓路径";
        disc.plane = Plane{{0, 0, 0}, {0, -1, 0}, {1, 0, 0}};
        disc.profiles = {Profile{{0, 0}, {{{10, 0}, {}, {}}}}, Profile{{20, 0}, {{{30, 0}, {}, {}}}}};

        Sketch restart = disc;
        restart.name = L"断开路径";
        restart.profiles = {Profile{{0, 0}, {{{10, 0}, {}, {}}, {{20, 0}, {}, UV{15, 0}}}}};
        Sketch zeroSeg = disc;
        zeroSeg.name = L"零长路径";
        zeroSeg.profiles = {Profile{{0, 0}, {{{0, 0}, {}, {}}}}};
        Sketch emptyPath = disc;
        emptyPath.name = L"空路径";
        emptyPath.profiles = {};

        for (const auto& badPath : std::vector<Sketch>{disc, restart, zeroSeg, emptyPath}) {
            const Sketch secBefore = sec, pathBefore = badPath;
            const auto outcome = sweep(sec, badPath);
            CHECK(!outcome.ok && !outcome.solid.has_value() && !outcome.message.empty());
            CHECK(outcome.issue != AdvancedIssue::None);
            CHECK(sameSketchGeometry(sec, secBefore) && sameSketchGeometry(badPath, pathBefore));
        }
        CHECK(sweep(sec, restart).issue == AdvancedIssue::PathDiscontinuous && sweep(sec, restart).edge >= 1);
        CHECK(sweep(sec, zeroSeg).issue == AdvancedIssue::InvalidPath);

        Sketch loopPath = disc;
        loopPath.name = L"自交闭环路径";
        loopPath.plane = xyPlane(0);
        loopPath.profiles = {Profile{{0, 0}, {{{20, 20}, {}, {}}, {{0, 20}, {}, {}}, {{20, 0}, {}, {}}, {{0, 0}, {}, {}}}}};
        CHECK(!sweep(sec, loopPath).ok);

        Sketch goodPath;
        goodPath.name = L"直线路径";
        goodPath.plane = Plane{{0, 0, 0}, {0, -1, 0}, {1, 0, 0}};
        goodPath.profiles = {Profile{{0, 0}, {{{0, 30}, {}, {}}}}};
        Document doc;
        doc.putSketch(sec, true);     // id 1
        int badId = doc.putSketch(restart, true); // id 2 (selected contour 0 has restart discontinuity)
        int goodId = doc.putSketch(goodPath, true); // id 3
        atomicProtocol(doc, "A08 applySweepFeature invalid path",
                       [&] { (void)doc.applySweepFeature(1, 0, badId, 0); },
                       [&] { (void)doc.applySweepFeature(1, 0, goodId, 0); },
                       [&] { CHECK(doc.bodies().size() == 1 && doc.featureHistory().list.size() == 1); });
        CHECK(doc.bodies().empty() && doc.featureHistory().list.empty());
    }

    g.begin("IPAD-008", "A09-invalid-loft-section", "advanced-and-document-reject");
    {
        Sketch circA = circleSketch({0, 0}, 5, 0, L"下圆");
        Sketch circB = circleSketch({0, 0}, 5, 20, L"上圆");
        Sketch rectB = rectSketch({-5, -5}, {5, 5}, 20, L"方截面");
        Sketch triB = rectSketch({-5, -5}, {5, 5}, 20, L"三角");
        triB.profiles = {Profile{{0, 0}, {{{10, 0}, {}, {}}, {{0, 10}, {}, {}}, {{0, 0}, {}, {}}}}};
        Sketch openB = rectB;
        openB.name = L"开放截面";
        openB.profiles = {Profile{{0, 0}, {{{10, 0}, {}, {}}, {{10, 10}, {}, {}}}}};
        Sketch emptyB = rectB;
        emptyB.name = L"空草图";
        emptyB.profiles = {};
        Sketch tinyCircle = circleSketch({0, 0}, 0.5, 20, L"退化圆");
        tinyCircle.profiles[0].radius = 1e-10;

        for (const auto& badB : std::vector<Sketch>{rectB, triB, openB, emptyB, tinyCircle}) {
            const Sketch aBefore = circA, bBefore = badB;
            const auto outcome = loft(circA, badB);
            CHECK(!outcome.ok && !outcome.solid.has_value() && !outcome.message.empty());
            CHECK(outcome.issue != AdvancedIssue::None);
            CHECK(sameSketchGeometry(circA, aBefore) && sameSketchGeometry(badB, bBefore));
        }
        CHECK(loft(circA, rectB).issue == AdvancedIssue::InvalidSection);
        CHECK(loft(circA, triB).issue == AdvancedIssue::InvalidSection);
        CHECK(loft(circA, emptyB).issue == AdvancedIssue::EmptySketch);

        Document doc;
        int aId = doc.putSketch(circA, true);
        int rectId = doc.putSketch(rectB, true);
        int bId = doc.putSketch(circB, true);
        atomicProtocol(doc, "A09 applyLoftFeature mismatched sections",
                       [&] { (void)doc.applyLoftFeature(aId, 0, rectId, 0); },
                       [&] { (void)doc.applyLoftFeature(aId, 0, bId, 0); },
                       [&] {
                           CHECK(doc.bodies().size() == 1);
                           CHECK(nearRel(doc.bodies()[0].solid.metrics().volume_mm3, 500 * kPi, 1e-5));
                       });
        CHECK(doc.bodies().empty());

        // Lofted valid body save/open via files for good measure on C++ open path.
        int a2 = doc.putSketch(circA, true);
        int b2 = doc.putSketch(circB, true);
        doc.applyLoftFeature(a2, 0, b2, 0);
        verifyRoundTripFile(doc, temp / "a09-loft.rad3d", "A09 loft");
    }

    g.begin("IPAD-008", "A10-conflicting-constraints", "add-check-involved-atomic");
    {
        Sketch sk = rectSketch({0, 0}, {80, 50}, 0, L"约束矩形");
        Constraint c1;
        c1.kind = ConstraintKind::Length;
        c1.a = {0, 0};
        c1.edge = 0;
        c1.value = 80;
        const auto r1 = constraints::add(sk, c1);
        CHECK(r1.ok() && r1.id > 0 && sk.constraints.size() == 1);
        const int cid = r1.id;
        const Sketch beforeConflict = sk;

        Constraint c2 = c1;
        c2.id = 0;
        c2.value = 100;
        const auto r2 = constraints::add(sk, c2);
        CHECK(!r2.ok() && r2.code == constraints::Code::Conflict);
        CHECK(!r2.involved.empty() && std::ranges::find(r2.involved, cid) != r2.involved.end());
        CHECK(!r2.message.empty() && sameSketchGeometry(sk, beforeConflict));

        Sketch unsat = sk;
        unsat.constraints[0].value = 95;
        const auto chk = constraints::check(unsat);
        CHECK(!chk.ok() && chk.code == constraints::Code::Conflict &&
              std::ranges::find(chk.involved, cid) != chk.involved.end());
        CHECK(constraints::violated(unsat).size() == 1);

        // Under-defined sketches must NOT be rejected by check() or putSketch().
        Sketch under = rectSketch({0, 0}, {40, 30}, 0, L"欠定义");
        Constraint horiz;
        horiz.kind = ConstraintKind::Horizontal;
        horiz.a = {0, 0};
        horiz.edge = 0;
        CHECK(constraints::add(under, horiz).ok());
        const auto analysis = constraints::analyze(under);
        CHECK(analysis.remainingDof > 0 && !analysis.overConstrained);
        CHECKM(constraints::check(under).ok(), "constraints::check allows under-defined satisfied sketch");

        Document doc;
        const int id = doc.putSketch(under, true); // under.id in caller stays 0; doc assigns id
        CHECK(constraints::analyze(doc.sketch(id)).remainingDof > 0);
        // put stages unsatisfied geometry in session (sketch_style.cpp contract).
        Sketch tilted = doc.sketch(id);
        tilted.profiles[0] = Profile{{0, 0}, {{{40, 5}, {}, {}}, {{40, 30}, {}, {}}, {{0, 30}, {}, {}}, {{0, 0}, {}, {}}}};
        CHECK(captureThrow([&] { doc.putSketch(tilted, true); }).threw == false);
        CHECK(constraints::check(doc.sketch(id)).code == constraints::Code::Conflict);
        // Restore satisfied geometry so session stays consistent.
        Sketch restoredUnder = under; restoredUnder.id = id;
        CHECK(captureThrow([&] { doc.putSketch(restoredUnder, true); }).threw == false);
        CHECK(constraints::check(doc.sketch(id)).ok());

        Constraint badLen;
        badLen.id = 2;
        badLen.kind = ConstraintKind::Length;
        badLen.a = {0, 0};
        badLen.edge = 0;
        badLen.value = -10; // invalid Length value -> Sketch::validate rejects
        Sketch invalidConstraint = doc.sketch(id);
        invalidConstraint.constraints.push_back(badLen);
        const DocSnapshot before = snap(doc);
        requireThrowsStd(captureThrow([&] { doc.putSketch(invalidConstraint, true); }),
                         "invalid Length constraint put", false, __LINE__);
        CHECK(sameUnchanged(before, snap(doc)));

        atomicProtocol(doc, "A10 putSketch invalid constrained geometry",
                       [&] { doc.putSketch(invalidConstraint, true); },
                       [&] { (void)doc.putSketch(circleSketch({50, 50}, 4, 0, L"新圆")); },
                       [&] { CHECK(doc.sketches().size() == 2); }, false);
        CHECK(doc.sketches().size() == 1);

        // Satisfied (under-defined) constraints save/reopen identically (files::open gates on constraints::check).
        verifyRoundTripFile(doc, temp / "a10-constraints.rad3d", "A10 constraints");
        files::SaveOptions so; so.backup = false;
        files::save(doc, temp / "a10-reopen.rad3d", so);
        Document reopened = files::open(temp / "a10-reopen.rad3d");
        CHECK(reopened.sketch(id).constraints.size() == 1 &&
              constraints::check(reopened.sketch(id)).ok() &&
              constraints::analyze(reopened.sketch(id)).remainingDof == analysis.remainingDof);
        std::cout << "NOTE IPAD-008 constraint layers: constraints::check checks residuals/refs/geometry (allows under-defined). "
                     "putSketch keeps s.validate() only because C ABI put stages violated-flag geometry; reshape checks "
                     "constraints::check in c_api. files::open checks constraints::check (files.cpp:975) while save does not.\n";
    }
}

void runA11(const fs::path& temp) {
    g.begin("IPAD-008", "A11-upstream-face-reference", "PushPull-index-shift-remap");
    {
        Document doc;
        SketchFeatureRequest baseReq = formReq(rectSketch({0, 0}, {20, 20}, 0), FeatureOp::NewBody, 20, 0, false, 0, L"基体");
        int body = doc.applySketchFeature(baseReq);
        Document preF2 = doc;
        CHECK(doc.applyToolFeature(body, toolOf(ToolKind::Fillet, 3.0, {verticalEdge(preF2.get(body).solid, 0, 0)})) == body);

        const int xp = planarFaceAt(doc.get(body).solid, {1, 0, 0}, 20);
        CHECK(xp > 0);
        ToolParams push = toolOf(ToolKind::PushPull, 2.0, {xp});
        for (const auto& f : doc.get(body).solid.planarFaceFingerprints())
            if (f.index == xp) push.vector = f.normal;
        CHECK(doc.applyToolFeature(body, push) == body);

        std::vector<int> fourEdges;
        for (const auto& xy : std::vector<std::pair<double, double>>{{0, 0}, {20, 0}, {20, 20}, {0, 20}})
            fourEdges.push_back(verticalEdge(preF2.get(body).solid, xy.first, xy.second));
        Feature f2 = doc.feature(2);
        f2.tool.elements = fourEdges;
        f2.edgeRefs = preF2.captureEdgeReferences(body, fourEdges);
        f2.tool.value = 4.0;
        std::string error;
        CHECKM(doc.updateFeature(2, f2, error) && error.empty(), "PushPull face remap update: " + error);

        Document ref;
        (void)ref.applySketchFeature(baseReq);
        int refBody = ref.bodies().at(0).id;
        ref.applyToolFeature(refBody, toolOf(ToolKind::Fillet, 4.0, fourEdges));
        const int refXp = planarFaceAt(ref.get(refBody).solid, {1, 0, 0}, 20);
        ToolParams refPush = push;
        refPush.elements = {refXp};
        const double expectedVol = ref.get(refBody).solid.evaluate(refPush).at(0).metrics().volume_mm3;
        CHECKM(nearRel(doc.get(body).solid.metrics().volume_mm3, expectedVol, 1e-5, 1e-3),
               "PushPull remapped to original x=20 face after index shift");
        CHECK(doc.feature(3).tool.elements.at(0) == refXp);

        const double volBeforeOpen = doc.get(body).solid.metrics().volume_mm3;
        verifyRoundTripFile(doc, temp / "a11-push-remap.rad3d", "A11 PushPull remap");
        files::SaveOptions so;
        so.backup = false;
        files::save(doc, temp / "a11-push-rebuild.rad3d", so);
        Document reopened = files::open(temp / "a11-push-rebuild.rad3d");
        std::string rerr;
        CHECKM(reopened.rebuildFeatureHistory(rerr) &&
               nearAbs(reopened.get(body).solid.metrics().volume_mm3, volBeforeOpen, 1e-3),
               "remapped PushPull recipe rebuilds after save/open: " + rerr);
    }

    g.begin("IPAD-008", "A11-upstream-face-reference", "PushPull-slide-and-lost-face");
    {
        Document doc;
        int body = doc.applySketchFeature(formReq(rectSketch({0, 0}, {40, 40}, 0), FeatureOp::NewBody, 10, 0, false, 0, L"底板"));
        doc.applySketchFeature(formReq(rectSketch({5, 5}, {10, 10}, 10), FeatureOp::Merge, 5, body, false, 0, L"凸台"));
        int bossFace = 0;
        for (const auto& f : doc.get(body).solid.planarFaceFingerprints())
            if (f.normal.z > 0.9 && std::abs(f.anchor.x - 7.5) < 0.5 && std::abs(f.anchor.y - 7.5) < 0.5) bossFace = f.index;
        CHECK(bossFace > 0);
        doc.applyToolFeature(body, toolOf(ToolKind::PushPull, 3.0, {bossFace}, {0, 0, 1}));
        CHECK(nearAbs(doc.get(body).solid.metrics().volume_mm3, 16200, 1e-3));

        Feature f2 = doc.feature(2);
        f2.extent = 12;
        std::string error;
        CHECKM(doc.updateFeature(2, f2, error), "PushPull follows slid boss top face: " + error);
        CHECKM(nearAbs(doc.get(body).solid.metrics().volume_mm3, 16375, 1e-3), "boss height 12 + push 3 volume");

        const Sketch origBossSketch = doc.sketch(doc.feature(2).sketchId);
        Sketch movedBoss = origBossSketch;
        movedBoss.profiles = {Profile::rectangle({20, 20}, {25, 25})};
        boolRebuildAtomicity(doc, "A11 lost boss face updateFeatureSketch",
                             [&](std::string& err) { return doc.updateFeatureSketch(movedBoss, err); },
                             "面引用已失效",
                             [&] { (void)doc.applyToolFeature(body, toolOf(ToolKind::Move, 0, {}, {1, 0, 0})); });
        CHECK(nearAbs(doc.get(body).solid.metrics().volume_mm3, 16375, 1e-3));
        std::string err2;
        CHECKM(doc.updateFeatureSketch(origBossSketch, err2), "restoring boss sketch recovers PushPull: " + err2);
        CHECK(nearAbs(doc.get(body).solid.metrics().volume_mm3, 16375, 1e-3));

        Feature f3 = doc.feature(3);
        f3.tool.elements = {999999};
        const DocSnapshot before = snap(doc);
        error.clear();
        const bool okBad = doc.updateFeature(3, f3, error);
        CHECK(!okBad && containsText(error, "请重新指定") && hasChinese(error));
        CHECK(sameGeometry(before, snap(doc)));
        CHECK(snap(doc).rev == before.rev && snap(doc).historySteps == before.historySteps);
    }

    g.begin("IPAD-008", "A11-upstream-face-reference", "Shell-slide-remap-and-recovery");
    {
        Document doc;
        int body = doc.applySketchFeature(formReq(rectSketch({0, 0}, {20, 20}, 0), FeatureOp::NewBody, 20, 0, false, 0, L"块"));
        const int top = planarFaceAt(doc.get(body).solid, {0, 0, 1}, 20);
        doc.applyToolFeature(body, toolOf(ToolKind::Shell, 2.0, {top}));
        Feature f1 = doc.feature(1);
        f1.extent = 30;
        std::string error;
        CHECKM(doc.updateFeature(1, f1, error) && error.empty(), "Shell slid top remap update: " + error);
        auto box30 = Solid::box(20, 20, 30);
        const int t30 = planarFaceAt(box30, {0, 0, 1}, 30);
        const double expectedShell = box30.evaluate(toolOf(ToolKind::Shell, 2.0, {t30})).at(0).metrics().volume_mm3;
        CHECK(nearAbs(doc.get(body).solid.metrics().volume_mm3, expectedShell, 1e-3));

        const DocSnapshot healthy = snap(doc);
        Feature goodShell = doc.feature(2);
        Feature badShell = goodShell;
        badShell.tool.elements = {99999};
        error.clear();
        CHECK(!doc.updateFeature(2, badShell, error));
        CHECK(!error.empty() && hasChinese(error) && doc.feature(2).broken);
        CHECK(sameGeometry(healthy, snap(doc)) && snap(doc).rev == healthy.rev &&
              snap(doc).historySteps == healthy.historySteps);

        CHECKM(doc.updateFeature(2, goodShell, error), "Shell recovery update: " + error);
        CHECK(!doc.feature(2).broken && nearAbs(doc.get(body).solid.metrics().volume_mm3, expectedShell, 1e-3));
        // One undo after recovery returns to the broken-feature snapshot (proving failed update added no undo step).
        doc.undo();
        CHECK(doc.feature(2).broken && nearAbs(doc.get(body).solid.metrics().volume_mm3, expectedShell, 1e-3));
    }

    g.begin("IPAD-008", "A11-upstream-face-reference", "OffsetFaces-slide-remap-and-failure");
    {
        Document doc;
        int body = doc.applySketchFeature(formReq(rectSketch({0, 0}, {20, 20}, 0), FeatureOp::NewBody, 10, 0, false, 0, L"块"));
        const int top = planarFaceAt(doc.get(body).solid, {0, 0, 1}, 10);
        doc.applyToolFeature(body, toolOf(ToolKind::OffsetFaces, 1.0, {top}));
        Feature f1 = doc.feature(1);
        f1.extent = 20;
        std::string error;
        CHECKM(doc.updateFeature(1, f1, error), "OffsetFaces slid top remap update: " + error);
        const auto m = doc.get(body).solid.metrics();
        CHECK(nearAbs(m.size_mm[2], 21.0, 1e-4) && nearAbs(m.volume_mm3, 20.0 * 20.0 * 21.0, 1e-3));

        Feature bad = doc.feature(2);
        bad.tool.elements = {88888};
        const DocSnapshot before = snap(doc);
        error.clear();
        CHECK(!doc.updateFeature(2, bad, error));
        CHECK(sameGeometry(before, snap(doc)) && snap(doc).rev == before.rev && snap(doc).historySteps == before.historySteps);
    }
}

void runA12() {
    g.begin("IPAD-008", "A12-non-finite-inputs", "solid-and-tool-entry-rejection");
    {
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const double inf = std::numeric_limits<double>::infinity();
        for (double v : {nan, inf, -inf}) {
            CHECK(captureThrow([&] { (void)Solid::box(v, 10, 10); }).invalidArg);
            CHECK(captureThrow([&] { (void)Solid::box(10, v, 10); }).invalidArg);
            CHECK(captureThrow([&] { (void)Solid::box(10, 10, v); }).invalidArg);
            CHECK(captureThrow([&] { (void)Solid::box(10, 10, 10, {v, 0, 0}); }).invalidArg);
            CHECK(captureThrow([&] { (void)Solid::cylinder(v, 10); }).invalidArg);
            CHECK(captureThrow([&] { (void)Solid::cylinder(5, 10, {0, v, 0}); }).invalidArg);
            CHECK(captureThrow([&] { (void)Solid::sphere(v); }).invalidArg);
            CHECK(captureThrow([&] { (void)Solid::sphere(5, {v, 0, 0}); }).invalidArg);
            CHECK(captureThrow([&] { (void)Solid::form(xyPlane(0), Profile::circle({0, 0}, 3), Form::Extrude, v); }).invalidArg);
        }

        const auto box = Solid::box(10, 10, 10);
        for (double v : {nan, inf, -inf, 2e6, -2e6}) {
            for (ToolKind kind : {ToolKind::Move, ToolKind::Copy, ToolKind::Linear, ToolKind::Mirror}) {
                const ThrowInfo ti = captureThrow([&] { (void)box.evaluate(toolOf(kind, 1, {}, {v, 0, 0})); });
                CHECKM(ti.invalidArg, "non-finite/out-of-range vector rejected for tool");
            }
            for (ToolKind kind : {ToolKind::Rotate, ToolKind::Fillet, ToolKind::Chamfer, ToolKind::Shell,
                                  ToolKind::Scale, ToolKind::OffsetFaces, ToolKind::Circular, ToolKind::Split}) {
                const ThrowInfo ti = captureThrow([&] {
                    ToolParams p = toolOf(kind, v, {1}, {0, 0, 0});
                    (void)box.evaluate(p);
                });
                CHECKM(ti.invalidArg, "non-finite/out-of-range value rejected for tool value");
            }
            CHECK(captureThrow([&] { (void)box.evaluate(toolOf(ToolKind::PushPull, 2, {1}, {v, 0, 0})); }).invalidArg);
        }
        CHECK(nearAbs(box.metrics().volume_mm3, 1000, 1e-9));
    }

    g.begin("IPAD-008", "A12-non-finite-inputs", "document-atomic-protocol");
    {
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const double inf = std::numeric_limits<double>::infinity();
        {
            Document doc;
            int id = doc.add(L"块", Solid::box(10, 10, 10));
            atomicProtocol(doc, "A12 Move NaN vector",
                           [&] { doc.apply(id, toolOf(ToolKind::Move, 0, {}, {nan, 0, 0})); },
                           [&] { doc.apply(id, toolOf(ToolKind::Move, 0, {}, {5, 0, 0})); },
                           [&] { CHECK(nearAbs(doc.get(id).solid.center().x, 10, 1e-5)); });
            CHECK(nearAbs(doc.get(id).solid.center().x, 5, 1e-5));
        }
        {
            Document doc;
            int id = doc.add(L"块", Solid::box(10, 10, 10));
            atomicProtocol(doc, "A12 Fillet Inf value",
                           [&] { doc.applyToolFeature(id, toolOf(ToolKind::Fillet, inf, {1})); },
                           [&] { (void)doc.applyToolFeature(id, toolOf(ToolKind::Fillet, 1.0, {1})); },
                           [&] { CHECK(doc.get(id).solid.metrics().volume_mm3 < 1000); });
        }
        {
            Document doc;
            atomicProtocol(doc, "A12 Extrude NaN extent",
                           [&] { doc.applySketchFeature(formReq(rectSketch({0, 0}, {10, 10}, 0), FeatureOp::NewBody, nan)); },
                           [&] { doc.applySketchFeature(formReq(rectSketch({0, 0}, {10, 10}, 0), FeatureOp::NewBody, 5)); },
                           [&] { CHECK(nearAbs(doc.get(doc.bodies()[0].id).solid.metrics().volume_mm3, 500, 1e-5)); });
            CHECK(doc.bodies().empty());
        }
        {
            Document doc;
            int id = doc.add(L"块", Solid::box(10, 10, 10));
            atomicProtocol(doc, "A12 Linear Inf spacing",
                           [&] { doc.applyToolFeature(id, toolOf(ToolKind::Linear, 0, {}, {inf, 0, 0}, 2, 3)); },
                           [&] { (void)doc.applyToolFeature(id, toolOf(ToolKind::Linear, 0, {}, {20, 0, 0}, 2, 3)); },
                           [&] { CHECK(doc.bodies().size() == 3); });
            CHECK(doc.bodies().size() == 1);
        }
    }
}

// ===========================================================================
// B. IPAD-011 core tool matrix: S (success), F (failure), C (candidate cancel),
//    U (undo + redo), R (save/reopen via files.hpp).
// ===========================================================================

void runBChamferAndFillet(const fs::path& temp) {
    const std::string tool = "Chamfer";
    const int edge = verticalEdge(Solid::box(20, 20, 20), 0, 0);
    CHECK(edge > 0);
    const double expectedChamfer2 = 8000.0 - 0.5 * 2.0 * 2.0 * 20.0;

    g.toolCase(tool, 'S', "independent-create");
    Document dS;
    int idS = dS.add(L"块", Solid::box(20, 20, 20));
    dS.applyToolFeature(idS, toolOf(ToolKind::Chamfer, 2.0, {edge}));
    CHECK(nearAbs(dS.get(idS).solid.metrics().volume_mm3, expectedChamfer2, 1e-3));
    CHECK(dS.feature(1).kind == FeatureKind::ToolApply && dS.feature(1).tool.kind == ToolKind::Chamfer);

    g.toolCase(tool, 'F', "oversized-chamfer");
    {
        Document dF;
        int idF = dF.add(L"块", Solid::box(20, 20, 20));
        atomicProtocol(dF, "Chamfer oversized",
                       [&] { dF.applyToolFeature(idF, toolOf(ToolKind::Chamfer, 25.0, {edge})); },
                       [&] { (void)dF.applyToolFeature(idF, toolOf(ToolKind::Chamfer, 1.0, {edge})); },
                       [&] { CHECK(nearAbs(dF.get(idF).solid.metrics().volume_mm3, 8000 - 0.5 * 1.0 * 1.0 * 20.0, 1e-3)); });
        CHECK(nearAbs(dF.get(idF).solid.metrics().volume_mm3, 8000, 1e-6));
    }
    {
        const ThrowInfo ti = captureThrow([&] { (void)Solid::box(20, 20, 20).evaluate(toolOf(ToolKind::Chamfer, 50.0, {edge})); });
        requireThrowsStd(ti, "direct oversized chamfer", true, __LINE__);
        CHECKM(containsText(ti.message, "Chamfer") || containsText(ti.message, "倒角"), "Chamfer keyword kept");
    }

    g.toolCase(tool, 'C', "preview-cancel");
    {
        const DocSnapshot before = snap(dS);
        const auto cand = dS.get(idS).solid.evaluate(toolOf(ToolKind::Chamfer, 4.0, {edge}));
        CHECK(cand.size() == 1 && cand[0].metrics().volume_mm3 < expectedChamfer2);
        Document candidateDoc = dS;
        candidateDoc.apply(idS, toolOf(ToolKind::Chamfer, 4.0, {edge}));
        CHECK(candidateDoc.get(idS).solid.metrics().volume_mm3 < expectedChamfer2);
        CHECK(sameUnchanged(before, snap(dS)));
    }

    g.toolCase(tool, 'U', "undo-redo");
    {
        Document d;
        int id = d.add(L"块", Solid::box(20, 20, 20));
        d.applyToolFeature(id, toolOf(ToolKind::Chamfer, 2.0, {edge}));
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, expectedChamfer2, 1e-3));
        d.undo();
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, 8000, 1e-6) && d.featureHistory().list.empty());
        d.redo();
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, expectedChamfer2, 1e-3) && d.featureHistory().list.size() == 1);
    }

    g.toolCase(tool, 'R', "save-reopen");
    {
        verifyRoundTripFile(dS, temp / "b-chamfer.rad3d", "Chamfer");
        files::SaveOptions so; so.backup = false;
        files::save(dS, temp / "b-chamfer-rb.rad3d", so);
        Document reopened = files::open(temp / "b-chamfer-rb.rad3d");
        std::string err;
        CHECKM(reopened.rebuildFeatureHistory(err) &&
               nearAbs(reopened.get(idS).solid.metrics().volume_mm3, expectedChamfer2, 1e-3),
               "Chamfer rebuild after reopen: " + err);
    }

    // Fillet full matrix for IPAD-011 completeness.
    const std::string ft = "Fillet";
    const double fv3 = 8000.0 - (1.0 - kPi / 4.0) * 9.0 * 20.0;
    const double fv2 = 8000.0 - (1.0 - kPi / 4.0) * 4.0 * 20.0;
    g.toolCase(ft, 'S', "create");
    Document fS;
    int fIdS = fS.add(L"块", Solid::box(20, 20, 20));
    fS.applyToolFeature(fIdS, toolOf(ToolKind::Fillet, 3.0, {edge}));
    CHECK(nearAbs(fS.get(fIdS).solid.metrics().volume_mm3, fv3, 0.05));

    g.toolCase(ft, 'F', "oversized");
    {
        Document dF;
        int idF = dF.add(L"块", Solid::box(20, 20, 20));
        atomicProtocol(dF, "Fillet oversized",
                       [&] { dF.applyToolFeature(idF, toolOf(ToolKind::Fillet, 50.0, {edge})); },
                       [&] { (void)dF.applyToolFeature(idF, toolOf(ToolKind::Fillet, 2.0, {edge})); },
                       [&] { CHECK(nearAbs(dF.get(idF).solid.metrics().volume_mm3, fv2, 0.05)); });
        CHECK(nearAbs(dF.get(idF).solid.metrics().volume_mm3, 8000, 1e-6));
    }

    g.toolCase(ft, 'C', "cancel");
    {
        Document dC;
        int idC = dC.add(L"块", Solid::box(20, 20, 20));
        const DocSnapshot before = snap(dC);
        Document preview = dC;
        preview.apply(idC, toolOf(ToolKind::Fillet, 4.0, {edge}));
        CHECK(preview.get(idC).solid.metrics().volume_mm3 < 8000);
        CHECK(sameUnchanged(before, snap(dC)));
    }

    g.toolCase(ft, 'U', "undo-redo");
    {
        Document dU;
        int idU = dU.add(L"块", Solid::box(20, 20, 20));
        dU.applyToolFeature(idU, toolOf(ToolKind::Fillet, 3.0, {edge}));
        dU.undo();
        CHECK(nearAbs(dU.get(idU).solid.metrics().volume_mm3, 8000, 1e-6));
        dU.redo();
        CHECK(nearAbs(dU.get(idU).solid.metrics().volume_mm3, fv3, 0.05));
    }

    g.toolCase(ft, 'R', "reopen");
    verifyRoundTripFile(fS, temp / "b-fillet.rad3d", "Fillet");
}

void runBShell(const fs::path& temp) {
    const std::string tool = "Shell";
    g.toolCase(tool, 'S', "wall-and-volume");
    Document dS;
    int idS = dS.add(L"盒", Solid::box(20, 16, 12));
    dS.applyToolFeature(idS, toolOf(ToolKind::Shell, 2.0, {1}));
    const double v2 = 3840.0 - 18.0 * 12.0 * 8.0;
    CHECK(nearAbs(dS.get(idS).solid.metrics().volume_mm3, v2, 1e-3));

    g.toolCase(tool, 'F', "overthick-and-invalid");
    {
        Document d;
        int id = d.add(L"盒", Solid::box(20, 16, 12));
        atomicProtocol(d, "Shell overthick 50mm",
                       [&] { d.applyToolFeature(id, toolOf(ToolKind::Shell, 50.0, {1})); },
                       [&] { (void)d.applyToolFeature(id, toolOf(ToolKind::Shell, 2.0, {1})); },
                       [&] { CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, v2, 1e-3)); });
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, 3840, 1e-6));
    }

    g.toolCase(tool, 'C', "cancel-candidate");
    {
        Document dC;
        int idC = dC.add(L"盒", Solid::box(20, 16, 12));
        const DocSnapshot before = snap(dC);
        Document preview = dC;
        preview.applyToolFeature(idC, toolOf(ToolKind::Shell, 2.0, {1}));
        CHECK(nearAbs(preview.get(idC).solid.metrics().volume_mm3, v2, 1e-3));
        CHECK(sameUnchanged(before, snap(dC)));
    }

    g.toolCase(tool, 'U', "undo-redo-thickness-edit");
    {
        Document d;
        int id = d.add(L"盒", Solid::box(20, 16, 12));
        d.applyToolFeature(id, toolOf(ToolKind::Shell, 2.0, {1}));
        d.undo();
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, 3840, 1e-6));
        d.redo();
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, v2, 1e-3));
        Feature thicker = d.feature(1);
        thicker.tool.value = 3.0;
        std::string err;
        CHECKM(d.updateFeature(1, thicker, err), "Shell thickness updateFeature: " + err);
        const double v3 = d.get(id).solid.metrics().volume_mm3;
        CHECKM(v3 > v2 && v3 < 3840, "thicker shell volume in range, got " + std::to_string(v3));
        d.undo();
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, v2, 1e-3));
        d.redo();
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, v3, 1e-3));
    }

    g.toolCase(tool, 'R', "save-reopen-rebuild");
    {
        verifyRoundTripFile(dS, temp / "b-shell.rad3d", "Shell");
        files::SaveOptions so; so.backup = false;
        files::save(dS, temp / "b-shell-rb.rad3d", so);
        Document reopened = files::open(temp / "b-shell-rb.rad3d");
        std::string err;
        CHECKM(reopened.rebuildFeatureHistory(err) && nearAbs(reopened.get(idS).solid.metrics().volume_mm3, v2, 1e-3),
               "Shell rebuild after reopen: " + err);
    }
}

void runBPushPull(const fs::path& temp) {
    const std::string tool = "PushPull";
    g.toolCase(tool, 'S', "push-outward-and-cut-inward");
    {
        Document d;
        int id = d.add(L"板", Solid::box(20, 20, 10));
        const int top = planarFaceAt(d.get(id).solid, {0, 0, 1}, 10);
        d.applyToolFeature(id, toolOf(ToolKind::PushPull, 5.0, {top}, {0, 0, 1}));
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, 6000, 1e-4) && nearAbs(d.get(id).solid.metrics().size_mm[2], 15, 1e-5));
        d.undo();
        d.applyToolFeature(id, toolOf(ToolKind::PushPull, -3.0, {top}, {0, 0, 1}));
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, 2800, 1e-4) && nearAbs(d.get(id).solid.metrics().size_mm[2], 7, 1e-5));
    }

    g.toolCase(tool, 'F', "empty-normal-and-stale");
    {
        Document d;
        int id = d.add(L"板", Solid::box(20, 20, 10));
        const int top = planarFaceAt(d.get(id).solid, {0, 0, 1}, 10);
        atomicProtocol(d, "PushPull cut empties solid",
                       [&] { d.applyToolFeature(id, toolOf(ToolKind::PushPull, -20.0, {top}, {0, 0, 1})); },
                       [&] { (void)d.applyToolFeature(id, toolOf(ToolKind::PushPull, 2.0, {top}, {0, 0, 1})); },
                       [&] { CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, 4800, 1e-4)); });
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, 4000, 1e-6));
        CHECK(captureThrow([&] { d.applyToolFeature(id, toolOf(ToolKind::PushPull, 2, {top}, {1, 0, 0})); }).threw);
        CHECK(captureThrow([&] { d.applyToolFeature(id, toolOf(ToolKind::PushPull, 2, {999}, {0, 0, 1})); }).threw);
    }

    g.toolCase(tool, 'C', "cancel");
    {
        Document d;
        int id = d.add(L"板", Solid::box(20, 20, 10));
        const DocSnapshot before = snap(d);
        Document preview = d;
        const int top = planarFaceAt(d.get(id).solid, {0, 0, 1}, 10);
        preview.applyToolFeature(id, toolOf(ToolKind::PushPull, 4, {top}, {0, 0, 1}));
        CHECK(preview.get(id).solid.metrics().volume_mm3 > 4000);
        CHECK(sameUnchanged(before, snap(d)));
    }

    g.toolCase(tool, 'U', "undo-redo");
    {
        Document d;
        int id = d.add(L"板", Solid::box(20, 20, 10));
        const int top = planarFaceAt(d.get(id).solid, {0, 0, 1}, 10);
        d.applyToolFeature(id, toolOf(ToolKind::PushPull, 5.0, {top}, {0, 0, 1}));
        d.undo();
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, 4000, 1e-5));
        d.redo();
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, 6000, 1e-4));
    }

    g.toolCase(tool, 'R', "reopen");
    {
        Document d;
        int id = d.add(L"板", Solid::box(20, 20, 10));
        const int top = planarFaceAt(d.get(id).solid, {0, 0, 1}, 10);
        d.applyToolFeature(id, toolOf(ToolKind::PushPull, 5.0, {top}, {0, 0, 1}));
        verifyRoundTripFile(d, temp / "b-pushpull.rad3d", "PushPull");
    }
}

void runBMoveAndRotate(const fs::path& temp) {
    g.toolCase("Move", 'S', "real-apply-S-and-history");
    Document dm;
    const int mid = dm.add(L"块", Solid::box(10, 20, 5, {2, 3, 1}));
    const Point c0 = dm.get(mid).solid.center();
    CHECK(nearPoint(c0, {7, 13, 3.5}));
    const std::size_t steps0 = dm.historySteps();
    dm.apply(mid, toolOf(ToolKind::Move, 0, {}, {12, -7, 4}));
    CHECK(nearPoint(dm.get(mid).solid.center(), {19, 6, 7.5}) && dm.historySteps() == steps0 + 1);

    g.toolCase("Move", 'F', "zero-displacement");
    {
        Document d;
        int id = d.add(L"块", Solid::box(10, 20, 5, {2, 3, 1}));
        atomicProtocol(d, "Move zero displacement",
                       [&] { d.apply(id, toolOf(ToolKind::Move, 0, {}, {0, 0, 0})); },
                       [&] { d.apply(id, toolOf(ToolKind::Move, 0, {}, {3, 4, 0})); },
                       [&] { CHECK(nearPoint(d.get(id).solid.center(), {10, 17, 3.5})); });
        CHECK(nearPoint(d.get(id).solid.center(), c0));
        // applyToolFeature zero displacement also rejects atomically.
        Document f2;
        int id2 = f2.add(L"块", Solid::box(10, 10, 10));
        atomicProtocol(f2, "applyToolFeature Move zero",
                       [&] { f2.applyToolFeature(id2, toolOf(ToolKind::Move, 0, {}, {})); },
                       [&] { (void)f2.applyToolFeature(id2, toolOf(ToolKind::Move, 0, {}, {2, 0, 0})); },
                       [&] { CHECK(nearAbs(f2.get(id2).solid.center().x, 7, 1e-5)); });
        CHECK(nearAbs(f2.get(id2).solid.center().x, 5, 1e-5));
    }

    g.toolCase("Move", 'C', "preview-cancel");
    {
        const DocSnapshot before = snap(dm);
        Document candidate = dm;
        candidate.apply(mid, toolOf(ToolKind::Move, 0, {}, {50, 0, 0}));
        CHECK(!nearPoint(candidate.get(mid).solid.center(), dm.get(mid).solid.center()));
        const auto evalCand = dm.get(mid).solid.evaluate(toolOf(ToolKind::Move, 0, {}, {50, 0, 0}));
        CHECK(nearAbs(evalCand.at(0).center().x, dm.get(mid).solid.center().x + 50, 1e-4));
        CHECK(sameUnchanged(before, snap(dm)));
    }

    g.toolCase("Move", 'U', "undo-and-redo");
    dm.undo();
    CHECK(nearPoint(dm.get(mid).solid.center(), c0));
    dm.redo();
    CHECK(nearPoint(dm.get(mid).solid.center(), {19, 6, 7.5}));

    g.toolCase("Move", 'R', "save-reopen");
    {
        verifyRoundTripFile(dm, temp / "b-move.rad3d", "Move apply");
        Document df;
        int fid = df.add(L"块", Solid::box(10, 20, 5, {2, 3, 1}));
        df.applyToolFeature(fid, toolOf(ToolKind::Move, 0, {}, {12, -7, 4}));
        files::SaveOptions so; so.backup = false;
        files::save(df, temp / "b-move-feature.rad3d", so);
        Document reopened = files::open(temp / "b-move-feature.rad3d");
        std::string err;
        CHECK(reopened.rebuildFeatureHistory(err) && nearPoint(reopened.get(fid).solid.center(), {19, 6, 7.5}));
    }

    // Rotate
    g.toolCase("Rotate", 'S', "nonzero-angle");
    {
        Document d;
        int id = d.add(L"块", Solid::box(10, 20, 5, {2, 3, 0}));
        d.apply(id, toolOf(ToolKind::Rotate, kPi / 2, {}, {0, 0, 0}, 2));
        CHECK(nearPoint(d.get(id).solid.center(), {-13, 7, 2.5}));
        CHECK(nearAbs(d.get(id).solid.metrics().size_mm[0], 20, 1e-4) && nearAbs(d.get(id).solid.metrics().size_mm[1], 10, 1e-4));

        g.toolCase("Rotate", 'U', "undo-and-redo");
        d.undo();
        CHECK(nearPoint(d.get(id).solid.center(), {7, 13, 2.5}));
        d.redo();
        CHECK(nearPoint(d.get(id).solid.center(), {-13, 7, 2.5}));

        g.toolCase("Rotate", 'C', "cancel");
        {
            const DocSnapshot before = snap(d);
            Document preview = d;
            preview.apply(id, toolOf(ToolKind::Rotate, 0.3, {}, {0, 0, 0}, 2));
            CHECK(sameUnchanged(before, snap(d)));
        }

        g.toolCase("Rotate", 'R', "reopen");
        verifyRoundTripFile(d, temp / "b-rotate.rad3d", "Rotate");
    }
    g.toolCase("Rotate", 'F', "zero-and-full-turn");
    {
        for (double angle : {0.0, 2 * kPi, -2 * kPi, 4 * kPi}) {
            Document d;
            int id = d.add(L"块", Solid::box(10, 20, 5, {2, 3, 0}));
            const DocSnapshot before = snap(d);
            const ThrowInfo ti = captureThrow([&] { d.apply(id, toolOf(ToolKind::Rotate, angle, {}, {0, 0, 0}, 2)); });
            requireThrowsStd(ti, "Rotate zero/full-turn reject", true, __LINE__);
            CHECK(sameUnchanged(before, snap(d)));
        }
        Document d;
        int id = d.add(L"块", Solid::box(10, 20, 5, {2, 3, 0}));
        atomicProtocol(d, "Rotate zero angle then valid angle",
                       [&] { d.applyToolFeature(id, toolOf(ToolKind::Rotate, 0.0, {}, {0, 0, 0}, 2)); },
                       [&] { (void)d.applyToolFeature(id, toolOf(ToolKind::Rotate, 0.5, {}, {0, 0, 0}, 2)); },
                       [&] { CHECK(!nearPoint(d.get(id).solid.center(), {7, 13, 2.5})); });
        CHECK(nearPoint(d.get(id).solid.center(), {7, 13, 2.5}));
    }

    // RotateEdge supplemental tool.
    g.toolCase("RotateEdge", 'S', "rotate-about-edge");
    {
        Document d;
        int id = d.add(L"块", Solid::box(20, 20, 20));
        const int edge = verticalEdge(d.get(id).solid, 0, 0);
        const Point cBefore = d.get(id).solid.center();
        d.applyToolFeature(id, toolOf(ToolKind::RotateEdge, kPi / 2, {edge}));
        const Point cAfter = d.get(id).solid.center();
        CHECK(nearAbs(std::hypot(cAfter.x, cAfter.y), std::hypot(cBefore.x, cBefore.y), 1e-3) &&
              !nearPoint(cBefore, cAfter, 1.0) && nearAbs(d.get(id).solid.metrics().volume_mm3, 8000, 1e-5));
        d.undo();
        CHECK(nearPoint(d.get(id).solid.center(), cBefore));
        d.redo();
        CHECK(nearPoint(d.get(id).solid.center(), cAfter));

        g.toolCase("RotateEdge", 'F', "full-turn-or-stale");
        Document df;
        int fid = df.add(L"块", Solid::box(20, 20, 20));
        atomicProtocol(df, "RotateEdge full turn",
                       [&] { df.applyToolFeature(fid, toolOf(ToolKind::RotateEdge, 2 * kPi, {edge})); },
                       [&] { (void)df.applyToolFeature(fid, toolOf(ToolKind::RotateEdge, kPi / 2, {edge})); },
                       [&] { CHECK(!nearPoint(df.get(fid).solid.center(), {10, 10, 10}, 1.0)); });
        CHECK(nearPoint(df.get(fid).solid.center(), {10, 10, 10}));

        g.toolCase("RotateEdge", 'C', "cancel");
        {
            const DocSnapshot before = snap(df);
            Document preview = df;
            preview.apply(fid, toolOf(ToolKind::RotateEdge, 0.4, {edge}));
            CHECK(sameUnchanged(before, snap(df)));
        }
        g.toolCase("RotateEdge", 'U', "undo-redo-direct");
        df.apply(fid, toolOf(ToolKind::RotateEdge, 0.4, {edge}));
        const Point cm = df.get(fid).solid.center();
        df.undo();
        CHECK(nearPoint(df.get(fid).solid.center(), {10, 10, 10}));
        df.redo();
        CHECK(nearPoint(df.get(fid).solid.center(), cm));

        g.toolCase("RotateEdge", 'R', "reopen");
        verifyRoundTripFile(df, temp / "b-rotateedge.rad3d", "RotateEdge");
    }
}

void runBArraysCopyScaleMirror(const fs::path& temp) {
    g.toolCase("Linear", 'S', "valid-linear-array");
    {
        Document d;
        int id = d.add(L"块", Solid::box(10, 10, 10));
        d.apply(id, toolOf(ToolKind::Linear, 0, {}, {25, 0, 0}, 2, 3));
        CHECK(d.bodies().size() == 3);
        CHECK(nearPoint(d.bodies()[0].solid.center(), {5, 5, 5}) &&
              nearPoint(d.bodies()[1].solid.center(), {30, 5, 5}) &&
              nearPoint(d.bodies()[2].solid.center(), {55, 5, 5}));

        g.toolCase("Linear", 'U', "one-undo-restores-array");
        d.undo();
        CHECK(d.bodies().size() == 1);
        d.redo();
        CHECK(d.bodies().size() == 3);

        g.toolCase("Linear", 'C', "candidate-cancel-adds-no-body");
        const DocSnapshot before = snap(d);
        const auto cand = Solid::box(10, 10, 10).evaluate(toolOf(ToolKind::Linear, 0, {}, {10, 0, 0}, 2, 4));
        CHECK(cand.size() == 3 && d.bodies().size() == 3);
        Document preview = d;
        preview.apply(id, toolOf(ToolKind::Linear, 0, {}, {10, 0, 0}, 2, 4));
        CHECK(preview.bodies().size() == before.bodies.size() + 3);
        CHECK(sameUnchanged(before, snap(d)));

        g.toolCase("Linear", 'R', "reopen-array");
        verifyRoundTripFile(d, temp / "b-linear.rad3d", "Linear");

        // Negative vector component = direction along -X (valid S), documented and tested.
        Document dn;
        int nid = dn.add(L"负向", Solid::box(10, 10, 10));
        dn.apply(nid, toolOf(ToolKind::Linear, -10, {}, {-15, 0, 0}, 2, 3));
        CHECK(dn.bodies().size() == 3);
        CHECK(nearPoint(dn.bodies()[2].solid.center(), {-25, 5, 5}));
        dn.undo();
        std::cout << "NOTE IPAD-011 Linear semantics: step is ToolParams::vector; negative component means -axis "
                     "direction (valid S), zero vector is F (Zero spacing), value field is unused for step.\n";
    }
    g.toolCase("Linear", 'F', "zero-spacing-and-bad-count");
    {
        Document d;
        int id = d.add(L"块", Solid::box(10, 10, 10));
        atomicProtocol(d, "Linear count=1 reject",
                       [&] { d.apply(id, toolOf(ToolKind::Linear, 0, {}, {20, 0, 0}, 2, 1)); },
                       [&] { d.apply(id, toolOf(ToolKind::Linear, 0, {}, {20, 0, 0}, 2, 3)); },
                       [&] { CHECK(d.bodies().size() == 3); });
        CHECK(d.bodies().size() == 1);
        for (const ToolParams& bad : {
                 toolOf(ToolKind::Linear, 0, {}, {0, 0, 0}, 2, 3),     // zero spacing
                 toolOf(ToolKind::Linear, -5, {}, {0, 0, 0}, 2, 3),    // negative scalar with zero vector -> still F
                 toolOf(ToolKind::Linear, 0, {}, {20, 0, 0}, 2, 0),    // count 0
                 toolOf(ToolKind::Linear, 0, {}, {20, 0, 0}, 2, 101),  // count 101
                 toolOf(ToolKind::Linear, 0, {}, {20, 0, 0}, 2, -2)}) {
            const DocSnapshot before = snap(d);
            requireThrowsStd(captureThrow([&] { d.applyToolFeature(id, bad); }), "Linear bad param", true, __LINE__);
            CHECK(sameUnchanged(before, snap(d)));
        }
    }

    // Circular array (IPAD-011 阵列 group + solid.cpp Duplicate circular instance contract).
    g.toolCase("Circular", 'S', "polar-array");
    {
        Document d;
        int id = d.add(L"块", Solid::box(10, 10, 10, {2, 0, 0}));
        d.apply(id, toolOf(ToolKind::Circular, kPi / 2, {}, {0, 0, 0}, 2, 4));
        CHECK(d.bodies().size() == 4);
        double totalVol = 0;
        for (const auto& b : d.bodies()) totalVol += b.solid.metrics().volume_mm3;
        CHECK(nearAbs(totalVol, 4000, 1e-4));

        g.toolCase("Circular", 'U', "undo-redo");
        d.undo();
        CHECK(d.bodies().size() == 1);
        d.redo();
        CHECK(d.bodies().size() == 4);

        g.toolCase("Circular", 'C', "cancel");
        {
            const DocSnapshot before = snap(d);
            Document preview = d;
            preview.apply(id, toolOf(ToolKind::Circular, kPi / 3, {}, {0, 0, 0}, 2, 3));
            CHECK(sameUnchanged(before, snap(d)));
        }

        g.toolCase("Circular", 'R', "reopen");
        verifyRoundTripFile(d, temp / "b-circular.rad3d", "Circular");

        g.toolCase("Circular", 'F', "duplicate-instances");
        Document df;
        int fid = df.add(L"块", Solid::box(10, 10, 10, {2, 0, 0}));
        {
            const ThrowInfo ti = captureThrow([&] { df.apply(fid, toolOf(ToolKind::Circular, kPi, {}, {0, 0, 0}, 2, 3)); });
            requireThrowsStd(ti, "Circular duplicate instance", true, __LINE__);
            CHECK(containsText(ti.message, "Duplicate circular instance"));
        }
        atomicProtocol(df, "Circular zero/full-turn angle F",
                       [&] { df.apply(fid, toolOf(ToolKind::Circular, 0.0, {}, {0, 0, 0}, 2, 4)); },
                       [&] { df.apply(fid, toolOf(ToolKind::Circular, kPi / 2, {}, {0, 0, 0}, 2, 4)); },
                       [&] { CHECK(df.bodies().size() == 4); });
        CHECK(df.bodies().size() == 1);
    }

    // Copy tool.
    g.toolCase("Copy", 'S', "copy-body");
    {
        Document d;
        int id = d.add(L"块", Solid::box(10, 10, 10));
        d.apply(id, toolOf(ToolKind::Copy, 0, {}, {30, 0, 0}));
        CHECK(d.bodies().size() == 2 && nearAbs(d.bodies()[1].solid.center().x, 35, 1e-4));

        g.toolCase("Copy", 'U', "undo-redo");
        d.undo();
        CHECK(d.bodies().size() == 1);
        d.redo();
        CHECK(d.bodies().size() == 2);

        g.toolCase("Copy", 'C', "cancel");
        {
            const DocSnapshot before = snap(d);
            Document preview = d;
            preview.apply(id, toolOf(ToolKind::Copy, 0, {}, {60, 0, 0}));
            CHECK(sameUnchanged(before, snap(d)));
        }

        g.toolCase("Copy", 'R', "reopen");
        verifyRoundTripFile(d, temp / "b-copy.rad3d", "Copy");

        g.toolCase("Copy", 'F', "invalid-axis");
        atomicProtocol(d, "Copy invalid axis",
                       [&] { d.apply(id, toolOf(ToolKind::Copy, 0, {}, {20, 0, 0}, 7, 2)); },
                       [&] { d.apply(id, toolOf(ToolKind::Copy, 0, {}, {20, 0, 0}, 2, 2)); },
                       [&] { CHECK(d.bodies().size() == 3); });
        CHECK(d.bodies().size() == 2);
    }

    // Scale tool.
    g.toolCase("Scale", 'S', "uniform-and-per-axis");
    {
        Document d;
        int id = d.add(L"块", Solid::box(10, 10, 10));
        d.applyToolFeature(id, toolOf(ToolKind::Scale, 2.0));
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, 8000, 1e-3));
        Document d2;
        int id2 = d2.add(L"块", Solid::box(10, 10, 10));
        d2.apply(id2, toolOf(ToolKind::Scale, 0, {}, {2, 1, 1}));
        CHECK(nearAbs(d2.get(id2).solid.metrics().volume_mm3, 2000, 1e-3) && nearAbs(d2.get(id2).solid.metrics().size_mm[0], 20, 1e-4));

        g.toolCase("Scale", 'U', "undo-redo");
        d.undo();
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, 1000, 1e-5));
        d.redo();
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, 8000, 1e-3));

        g.toolCase("Scale", 'C', "cancel");
        {
            const DocSnapshot before = snap(d);
            Document preview = d;
            preview.apply(id, toolOf(ToolKind::Scale, 3.0));
            CHECK(sameUnchanged(before, snap(d)));
        }

        g.toolCase("Scale", 'R', "reopen");
        verifyRoundTripFile(d, temp / "b-scale.rad3d", "Scale");

        g.toolCase("Scale", 'F', "unit-or-nonpositive");
        Document df;
        int fid = df.add(L"块", Solid::box(10, 10, 10));
        atomicProtocol(df, "Scale factor 1 unchanged F",
                       [&] { df.applyToolFeature(fid, toolOf(ToolKind::Scale, 1.0)); },
                       [&] { (void)df.applyToolFeature(fid, toolOf(ToolKind::Scale, 1.5)); },
                       [&] { CHECK(nearAbs(df.get(fid).solid.metrics().volume_mm3, 1000 * 3.375, 1e-2)); });
        CHECK(nearAbs(df.get(fid).solid.metrics().volume_mm3, 1000, 1e-5));
        for (const ToolParams& bad : {toolOf(ToolKind::Scale, 0.0), toolOf(ToolKind::Scale, -2.0),
                                     toolOf(ToolKind::Scale, 0, {}, {1, 1, 1})}) {
            const DocSnapshot before = snap(df);
            CHECK(captureThrow([&] { df.applyToolFeature(fid, bad); }).threw);
            CHECK(sameUnchanged(before, snap(df)));
        }
    }

    // Mirror with keep=true and keep=false across all cells.
    g.toolCase("Mirror", 'S', "keep-and-in-place");
    {
        for (bool keep : {true, false}) {
            Document d;
            int id = d.add(L"块", Solid::box(10, 10, 10, {5, 0, 0}));
            d.apply(id, toolOf(ToolKind::Mirror, 0, {}, {30, 0, 0}, 0, 2, keep));
            CHECK(d.bodies().size() == (keep ? 2u : 1u));
            CHECK(nearAbs(d.bodies()[0].solid.center().x, keep ? 10 : 50, 1e-4));
            if (keep) CHECK(nearAbs(d.bodies()[1].solid.center().x, 50, 1e-4));
        }
    }
    g.toolCase("Mirror", 'F', "invalid-axis-both-modes");
    {
        for (bool keep : {true, false}) {
            Document d;
            int id = d.add(L"块", Solid::box(10, 10, 10, {5, 0, 0}));
            for (int badAxis : {-1, 3, 99}) {
                const DocSnapshot before = snap(d);
                requireThrowsStd(captureThrow([&] { d.apply(id, toolOf(ToolKind::Mirror, 0, {}, {30, 0, 0}, badAxis, 2, keep)); }),
                                 "Mirror invalid axis", true, __LINE__);
                CHECK(sameUnchanged(before, snap(d)));
            }
            atomicProtocol(d, "Mirror invalid axis then valid",
                           [&] { d.apply(id, toolOf(ToolKind::Mirror, 0, {}, {30, 0, 0}, 5, 2, keep)); },
                           [&] { d.apply(id, toolOf(ToolKind::Mirror, 0, {}, {30, 0, 0}, 0, 2, keep)); },
                           [&] { CHECK(nearAbs(d.bodies().back().solid.center().x, 50, 1e-4)); });
            CHECK(nearAbs(d.bodies()[0].solid.center().x, 10, 1e-4));
        }
    }
    g.toolCase("Mirror", 'C', "cancel-both-modes");
    {
        for (bool keep : {true, false}) {
            Document d;
            int id = d.add(L"块", Solid::box(10, 10, 10, {5, 0, 0}));
            const DocSnapshot before = snap(d);
            Document preview = d;
            preview.apply(id, toolOf(ToolKind::Mirror, 0, {}, {30, 0, 0}, 0, 2, keep));
            CHECK(sameUnchanged(before, snap(d)));
        }
    }
    g.toolCase("Mirror", 'U', "undo-redo-both-modes");
    {
        for (bool keep : {true, false}) {
            Document d;
            int id = d.add(L"块", Solid::box(10, 10, 10, {5, 0, 0}));
            d.apply(id, toolOf(ToolKind::Mirror, 0, {}, {30, 0, 0}, 0, 2, keep));
            d.undo();
            CHECK(d.bodies().size() == 1 && nearAbs(d.bodies()[0].solid.center().x, 10, 1e-4));
            d.redo();
            CHECK(d.bodies().size() == (keep ? 2u : 1u) && nearAbs(d.bodies().back().solid.center().x, 50, 1e-4));
        }
    }
    g.toolCase("Mirror", 'R', "reopen-both-modes");
    {
        for (bool keep : {true, false}) {
            Document d;
            int id = d.add(L"块", Solid::box(10, 10, 10, {5, 0, 0}));
            d.applyToolFeature(id, toolOf(ToolKind::Mirror, 0, {}, {30, 0, 0}, 0, 2, keep));
            const double vSaved = d.get(id).solid.metrics().volume_mm3;
            verifyRoundTripFile(d, temp / (keep ? "b-mirror-keep.rad3d" : "b-mirror-inplace.rad3d"), "Mirror");
            files::SaveOptions so; so.backup = false;
            const fs::path p = temp / (keep ? "b-mirror-keep-rb.rad3d" : "b-mirror-inplace-rb.rad3d");
            files::save(d, p, so);
            Document reopened = files::open(p);
            std::string err;
            CHECKM(reopened.rebuildFeatureHistory(err) &&
                   nearAbs(reopened.get(id).solid.metrics().volume_mm3, vSaved, 1e-4),
                   "Mirror feature rebuild after open: " + err);
        }
    }
}

void runBOffsetSplitAlign(const fs::path& temp) {
    // ---- OffsetFaces ----
    g.toolCase("OffsetFaces", 'S', "planar-offset-volume");
    {
        Document d;
        int id = d.add(L"块", Solid::box(10, 10, 10));
        const int xp = planarFaceAt(d.get(id).solid, {1, 0, 0}, 10);
        CHECK(xp > 0);
        d.applyToolFeature(id, toolOf(ToolKind::OffsetFaces, 1.0, {xp}));
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, 1100, 1e-4) && nearAbs(d.get(id).solid.metrics().size_mm[0], 11, 1e-4));
        Document dNeg;
        int idNeg = dNeg.add(L"块", Solid::box(10, 10, 10));
        const int xpNeg = planarFaceAt(dNeg.get(idNeg).solid, {1, 0, 0}, 10);
        dNeg.apply(idNeg, toolOf(ToolKind::OffsetFaces, -1.0, {xpNeg}));
        CHECK(nearAbs(dNeg.get(idNeg).solid.metrics().volume_mm3, 900, 1e-4));
    }
    g.toolCase("OffsetFaces", 'F', "invalid-face-zero-offset");
    {
        Document d;
        int id = d.add(L"块", Solid::box(10, 10, 10));
        atomicProtocol(d, "OffsetFaces invalid face index",
                       [&] { d.applyToolFeature(id, toolOf(ToolKind::OffsetFaces, 1.0, {999})); },
                       [&] {
                           const int xp = planarFaceAt(d.get(id).solid, {1, 0, 0}, 10);
                           (void)d.applyToolFeature(id, toolOf(ToolKind::OffsetFaces, 1.0, {xp}));
                       },
                       [&] { CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, 1100, 1e-4)); });
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, 1000, 1e-5));
        for (const ToolParams& bad : {toolOf(ToolKind::OffsetFaces, 0.0, {1}),
                                     toolOf(ToolKind::OffsetFaces, 1.0, {}),
                                     toolOf(ToolKind::OffsetFaces, 100000.0, {1})}) {
            const DocSnapshot before = snap(d);
            requireThrowsStd(captureThrow([&] { d.applyToolFeature(id, bad); }), "OffsetFaces bad params", true, __LINE__);
            CHECK(sameUnchanged(before, snap(d)));
        }
    }
    g.toolCase("OffsetFaces", 'C', "cancel-candidate");
    {
        Document d;
        int id = d.add(L"块", Solid::box(10, 10, 10));
        const DocSnapshot before = snap(d);
        const int xp = planarFaceAt(d.get(id).solid, {1, 0, 0}, 10);
        const auto cand = d.get(id).solid.evaluate(toolOf(ToolKind::OffsetFaces, 1.0, {xp}));
        CHECK(nearAbs(cand.at(0).metrics().volume_mm3, 1100, 1e-4));
        CHECK(sameUnchanged(before, snap(d)));
    }
    g.toolCase("OffsetFaces", 'U', "undo-redo-both-paths");
    {
        Document d;
        int id = d.add(L"块", Solid::box(10, 10, 10));
        const int xp = planarFaceAt(d.get(id).solid, {1, 0, 0}, 10);
        d.applyToolFeature(id, toolOf(ToolKind::OffsetFaces, 1.0, {xp}));
        d.undo();
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, 1000, 1e-5));
        d.redo();
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, 1100, 1e-4));

        Document d2;
        int id2 = d2.add(L"块", Solid::box(10, 10, 10));
        const int xp2 = planarFaceAt(d2.get(id2).solid, {1, 0, 0}, 10);
        d2.apply(id2, toolOf(ToolKind::OffsetFaces, -1.0, {xp2}));
        CHECK(nearAbs(d2.get(id2).solid.metrics().volume_mm3, 900, 1e-4));
        d2.undo();
        CHECK(nearAbs(d2.get(id2).solid.metrics().volume_mm3, 1000, 1e-5));
        d2.redo();
        CHECK(nearAbs(d2.get(id2).solid.metrics().volume_mm3, 900, 1e-4));
    }
    g.toolCase("OffsetFaces", 'R', "save-reopen-feature-rebuild");
    {
        Document d;
        int id = d.add(L"块", Solid::box(10, 10, 10));
        const int xp = planarFaceAt(d.get(id).solid, {1, 0, 0}, 10);
        d.applyToolFeature(id, toolOf(ToolKind::OffsetFaces, 1.0, {xp}));
        verifyRoundTripFile(d, temp / "b-offset.rad3d", "OffsetFaces");
        files::SaveOptions so; so.backup = false;
        files::save(d, temp / "b-offset-rb.rad3d", so);
        Document reopened = files::open(temp / "b-offset-rb.rad3d");
        std::string err;
        CHECK(reopened.rebuildFeatureHistory(err) && nearAbs(reopened.get(id).solid.metrics().volume_mm3, 1100, 1e-4));
    }

    // ---- Split ----
    g.toolCase("Split", 'S', "two-solids-600-400");
    {
        Document d;
        int id = d.add(L"块", Solid::box(10, 10, 10));
        d.applyToolFeature(id, toolOf(ToolKind::Split, 1.0, {}, {0, 0, 1}));
        CHECK(d.bodies().size() == 2);
        double v0 = d.bodies()[0].solid.metrics().volume_mm3;
        double v1 = d.bodies()[1].solid.metrics().volume_mm3;
        CHECK(nearAbs(v0, 600, 1e-4) && nearAbs(v1, 400, 1e-4));
    }
    g.toolCase("Split", 'F', "cut-empty-and-outside-plane");
    {
        Document d;
        int id = d.add(L"块", Solid::box(10, 10, 10));
        atomicProtocol(d, "Split tangent empty half",
                       [&] { d.apply(id, toolOf(ToolKind::Split, 5.0, {}, {0, 0, 1})); },
                       [&] { d.apply(id, toolOf(ToolKind::Split, 1.0, {}, {0, 0, 1})); },
                       [&] { CHECK(d.bodies().size() == 2); });
        CHECK(d.bodies().size() == 1 && nearAbs(d.get(id).solid.metrics().volume_mm3, 1000, 1e-5));
        for (const ToolParams& bad : {toolOf(ToolKind::Split, 100.0, {}, {0, 0, 1}),
                                     toolOf(ToolKind::Split, -100.0, {}, {0, 0, 1})}) {
            const DocSnapshot before = snap(d);
            requireThrowsStd(captureThrow([&] { d.apply(id, bad); }), "Split outside plane", true, __LINE__);
            CHECK(sameUnchanged(before, snap(d)));
        }
    }
    g.toolCase("Split", 'C', "candidate-no-extra-body");
    {
        Document d;
        int id = d.add(L"块", Solid::box(10, 10, 10));
        const DocSnapshot before = snap(d);
        const auto cand = d.get(id).solid.evaluate(toolOf(ToolKind::Split, 1.0, {}, {0, 0, 1}));
        CHECK(cand.size() == 2 && d.bodies().size() == 1);
        CHECK(sameUnchanged(before, snap(d)));
    }
    g.toolCase("Split", 'U', "one-undo-restores-both");
    {
        Document d;
        int id = d.add(L"块", Solid::box(10, 10, 10));
        d.apply(id, toolOf(ToolKind::Split, 1.0, {}, {0, 0, 1}));
        CHECK(d.bodies().size() == 2);
        d.undo();
        CHECK(d.bodies().size() == 1 && nearAbs(d.get(id).solid.metrics().volume_mm3, 1000, 1e-5));
        d.redo();
        CHECK(d.bodies().size() == 2);
    }
    g.toolCase("Split", 'R', "save-reopen-feature-replay");
    {
        Document d;
        int id = d.add(L"块", Solid::box(10, 10, 10));
        d.applyToolFeature(id, toolOf(ToolKind::Split, 1.0, {}, {0, 0, 1}));
        verifyRoundTripFile(d, temp / "b-split.rad3d", "Split");
        files::SaveOptions so; so.backup = false;
        files::save(d, temp / "b-split-rb.rad3d", so);
        Document reopened = files::open(temp / "b-split-rb.rad3d");
        std::string err;
        CHECK(reopened.rebuildFeatureHistory(err) && reopened.bodies().size() == 2 &&
              nearAbs(reopened.bodies()[0].solid.metrics().volume_mm3, 600, 1e-4));
    }

    // ---- Align ----
    g.toolCase("Align", 'S', "axis-align-and-face-mate");
    {
        Document d;
        int b = d.add(L"动体", Solid::box(10, 10, 10, {0, 0, 0}));
        int a = d.add(L"目标", Solid::box(10, 10, 10, {30, 0, 0}));
        d.apply(b, toolOf(ToolKind::Align, 0, {a}, {}, 0));
        CHECK(nearAbs(d.get(b).solid.center().x, 35, 1e-4) && nearAbs(d.get(b).solid.metrics().volume_mm3, 1000, 1e-5));

        // 3-element face mate on fresh doc.
        Document dm;
        int src = dm.add(L"贴合源", Solid::box(10, 10, 10, {0, 0, 0}));
        int dst = dm.add(L"贴合目标", Solid::box(10, 10, 10, {30, 0, 0}));
        const int srcBottom = planarFaceAt(dm.get(src).solid, {0, 0, -1}, 0);
        const int dstMinusX = planarFaceAt(dm.get(dst).solid, {-1, 0, 0}, -30); // n=(-1,0,0), plane x=30 -> n.p = -30
        CHECK(srcBottom > 0 && dstMinusX > 0);
        dm.apply(src, toolOf(ToolKind::Align, 0, {dst, srcBottom, dstMinusX}));
        bool mated = false;
        for (const auto& f : dm.get(src).solid.planarFaceFingerprints())
            if (f.normal.x > 0.99 && std::abs(f.anchor.x - 30) < 1e-4) mated = true;
        CHECK(mated);
    }
    g.toolCase("Align", 'F', "self-axis-target-face-invalid");
    {
        Document d;
        int b = d.add(L"动体", Solid::box(10, 10, 10));
        int a = d.add(L"目标", Solid::box(10, 10, 10, {30, 0, 0}));
        for (const ToolParams& bad : {
                 toolOf(ToolKind::Align, 0, {b}, {}, 0),                 // same body
                 toolOf(ToolKind::Align, 0, {a}, {}, 3),                 // invalid axis 3
                 toolOf(ToolKind::Align, 0, {a}, {}, -1),                // invalid axis -1
                 toolOf(ToolKind::Align, 0, {9999}, {}, 0),              // missing target body
                 toolOf(ToolKind::Align, 0, {}, {}, 0),                  // empty elements
                 toolOf(ToolKind::Align, 0, {a, 9999, 1})}) {            // invalid mate face
            const DocSnapshot before = snap(d);
            requireThrowsStd(captureThrow([&] { d.apply(b, bad); }), "Align invalid params", true, __LINE__);
            CHECK(sameUnchanged(before, snap(d)));
        }
        atomicProtocol(d, "Align self-target reject then valid",
                       [&] { d.apply(b, toolOf(ToolKind::Align, 0, {b}, {}, 0)); },
                       [&] { d.apply(b, toolOf(ToolKind::Align, 0, {a}, {}, 0)); },
                       [&] { CHECK(nearAbs(d.get(b).solid.center().x, 35, 1e-4)); });
        CHECK(nearAbs(d.get(b).solid.center().x, 5, 1e-4));
    }
    g.toolCase("Align", 'C', "cancel-candidate");
    {
        Document d;
        int b = d.add(L"动体", Solid::box(10, 10, 10));
        int a = d.add(L"目标", Solid::box(10, 10, 10, {30, 0, 0}));
        const DocSnapshot before = snap(d);
        Document preview = d;
        preview.apply(b, toolOf(ToolKind::Align, 0, {a}, {}, 0));
        CHECK(nearAbs(preview.get(b).solid.center().x, 35, 1e-4));
        CHECK(sameUnchanged(before, snap(d)));
    }
    g.toolCase("Align", 'U', "undo-redo-feature-and-direct");
    {
        Document d;
        int b = d.add(L"动体", Solid::box(10, 10, 10));
        int a = d.add(L"目标", Solid::box(10, 10, 10, {30, 0, 0}));
        d.applyToolFeature(b, toolOf(ToolKind::Align, 0, {a}, {}, 0));
        CHECK(nearAbs(d.get(b).solid.center().x, 35, 1e-4));
        d.undo();
        CHECK(nearAbs(d.get(b).solid.center().x, 5, 1e-4));
        d.redo();
        CHECK(nearAbs(d.get(b).solid.center().x, 35, 1e-4));
        // Already aligned along axis 0 is an idempotent no-op (not a zero Move error).
        const auto revBefore = d.revision();
        CHECK(d.apply(b, toolOf(ToolKind::Align, 0, {a}, {}, 0)) == b);
        CHECK(nearAbs(d.get(b).solid.center().x, 35, 1e-4) && d.revision() == revBefore);
        const auto stepsBefore = d.historySteps();
        const auto featuresBefore = d.featureHistory().list.size();
        CHECK(d.applyToolFeature(b, toolOf(ToolKind::Align, 0, {a}, {}, 0)) == b);
        CHECK(d.revision() == revBefore && d.historySteps() == stepsBefore &&
              d.featureHistory().list.size() == featuresBefore);

        // Align along Y with offset target gives non-zero translation and clean undo/redo.
        d.apply(a, toolOf(ToolKind::Move, 0, {}, {0, 40, 0}));
        d.apply(b, toolOf(ToolKind::Align, 0, {a}, {}, 1));
        const double cy = d.get(b).solid.center().y;
        CHECK(nearAbs(cy, d.get(a).solid.center().y, 1e-4));
        d.undo();
        CHECK(nearAbs(d.get(b).solid.center().y, 5, 1e-4));
        d.redo();
        CHECK(nearAbs(d.get(b).solid.center().y, cy, 1e-4));
    }
    g.toolCase("Align", 'R', "save-reopen-feature-replay");
    {
        Document d;
        int b = d.add(L"动体", Solid::box(10, 10, 10));
        int a = d.add(L"目标", Solid::box(10, 10, 10, {30, 0, 0}));
        d.applyToolFeature(b, toolOf(ToolKind::Align, 0, {a}, {}, 0));
        verifyRoundTripFile(d, temp / "b-align.rad3d", "Align");
        files::SaveOptions so; so.backup = false;
        files::save(d, temp / "b-align-rb.rad3d", so);
        Document reopened = files::open(temp / "b-align-rb.rad3d");
        std::string err;
        CHECK(reopened.rebuildFeatureHistory(err) && nearAbs(reopened.get(b).solid.center().x, 35, 1e-4));
    }
}

void runBFormFeatures(const fs::path& temp) {
    // ---- Extrude (NewBody) ----
    g.toolCase("Extrude", 'S', "new-body-extrude");
    Document eS;
    const int eId = eS.applySketchFeature(formReq(rectSketch({0, 0}, {10, 20}, 0), FeatureOp::NewBody, 5, 0, false, 0, L"拉伸"));
    CHECK(nearAbs(eS.get(eId).solid.metrics().volume_mm3, 1000, 1e-5) && eS.feature(1).form == 0);

    g.toolCase("Extrude", 'F', "zero-extent");
    {
        Document d;
        atomicProtocol(d, "Extrude zero extent",
                       [&] { d.applySketchFeature(formReq(rectSketch({0, 0}, {10, 10}, 0), FeatureOp::NewBody, 0)); },
                       [&] { (void)d.applySketchFeature(formReq(rectSketch({0, 0}, {10, 10}, 0), FeatureOp::NewBody, 6)); },
                       [&] { CHECK(d.bodies().size() == 1 && nearAbs(d.bodies()[0].solid.metrics().volume_mm3, 600, 1e-5)); });
        CHECK(d.bodies().empty() && d.sketches().empty());
    }
    g.toolCase("Extrude", 'C', "preview-cancel");
    {
        const DocSnapshot before = snap(eS);
        Document preview = eS;
        (void)preview.applySketchFeature(formReq(rectSketch({20, 0}, {30, 10}, 0), FeatureOp::NewBody, 4));
        const auto cand = Solid::form(xyPlane(0), Profile::rectangle({20, 0}, {30, 10}), Form::Extrude, 4);
        CHECK(nearAbs(cand.metrics().volume_mm3, 400, 1e-5));
        CHECK(sameUnchanged(before, snap(eS)));
    }
    g.toolCase("Extrude", 'U', "undo-redo");
    {
        Document d;
        (void)d.applySketchFeature(formReq(rectSketch({0, 0}, {10, 10}, 0), FeatureOp::NewBody, 7));
        d.undo();
        CHECK(d.bodies().empty() && d.sketches().empty() && d.featureHistory().list.empty());
        d.redo();
        CHECK(d.bodies().size() == 1 && nearAbs(d.bodies()[0].solid.metrics().volume_mm3, 700, 1e-5) && d.featureHistory().list.size() == 1);
    }
    g.toolCase("Extrude", 'R', "save-reopen");
    {
        verifyRoundTripFile(eS, temp / "b-extrude.rad3d", "Extrude");
        files::SaveOptions so; so.backup = false;
        files::save(eS, temp / "b-extrude-rb.rad3d", so);
        Document reopened = files::open(temp / "b-extrude-rb.rad3d");
        std::string err;
        CHECK(reopened.rebuildFeatureHistory(err) && nearAbs(reopened.get(eId).solid.metrics().volume_mm3, 1000, 1e-5));
    }

    // ---- Merge (拉伸合并) ----
    g.toolCase("Merge", 'S', "merge-extrude");
    Document mS;
    const int mBase = mS.add(L"底座", Solid::box(20, 20, 10));
    mS.applySketchFeature(formReq(rectSketch({5, 5}, {15, 15}, 10), FeatureOp::Merge, 5, mBase, false, 0, L"凸台"));
    CHECK(mS.bodies().size() == 1 && nearAbs(mS.get(mBase).solid.metrics().volume_mm3, 4500, 1e-4));

    g.toolCase("Merge", 'F', "buried-no-added-material");
    {
        Document d;
        int base = d.add(L"底座", Solid::box(20, 20, 10));
        atomicProtocol(d, "Merge buried profile adds nothing",
                       [&] { d.applySketchFeature(formReq(rectSketch({5, 5}, {15, 15}, 0), FeatureOp::Merge, 3, base, false, 0, L"埋入")); },
                       [&] { (void)d.applySketchFeature(formReq(rectSketch({5, 5}, {15, 15}, 10), FeatureOp::Merge, 5, base, false, 0, L"凸台")); },
                       [&] { CHECK(nearAbs(d.get(base).solid.metrics().volume_mm3, 4500, 1e-4)); });
        CHECK(nearAbs(d.get(base).solid.metrics().volume_mm3, 4000, 1e-5) && d.sketches().empty());
    }
    g.toolCase("Merge", 'C', "cancel");
    {
        const DocSnapshot before = snap(mS);
        Document preview = mS;
        (void)preview.applySketchFeature(formReq(rectSketch({5, 5}, {15, 15}, 15), FeatureOp::Merge, 2, mBase));
        CHECK(sameUnchanged(before, snap(mS)));
    }
    g.toolCase("Merge", 'U', "undo-redo");
    {
        Document d;
        int base = d.add(L"底座", Solid::box(20, 20, 10));
        (void)d.applySketchFeature(formReq(rectSketch({5, 5}, {15, 15}, 10), FeatureOp::Merge, 5, base));
        d.undo();
        CHECK(nearAbs(d.get(base).solid.metrics().volume_mm3, 4000, 1e-5) && d.sketches().empty());
        d.redo();
        CHECK(nearAbs(d.get(base).solid.metrics().volume_mm3, 4500, 1e-4));
    }
    g.toolCase("Merge", 'R', "reopen");
    verifyRoundTripFile(mS, temp / "b-merge.rad3d", "Merge");

    // ---- CutDepth (定深切除) ----
    const double pocketVol = 16.0 * kPi; // pi * r^2 * depth = pi * 4 * 4
    g.toolCase("CutDepth", 'S', "positive-and-negative-direction-volume");
    {
        Document down;
        int base = down.add(L"块", Solid::box(20, 20, 10));
        (void)down.applySketchFeature(formReq(circleSketch({10, 10}, 2, 10), FeatureOp::CutDepth, -4, base));
        CHECK(nearAbs(down.get(base).solid.metrics().volume_mm3, 4000 - pocketVol, 1e-3));
        CHECK(slabVolume(down.get(base).solid, {9.5, 9.5, 6.5}, 1, 1, 3) < 1e-4);
        CHECK(nearAbs(slabVolume(down.get(base).solid, {9.5, 9.5, 1}, 1, 1, 4), 1.0 * 1.0 * 4.0, 1e-4));

        Document up;
        int baseUp = up.add(L"块", Solid::box(20, 20, 10));
        (void)up.applySketchFeature(formReq(circleSketch({10, 10}, 2, 0), FeatureOp::CutDepth, 4, baseUp));
        CHECK(nearAbs(up.get(baseUp).solid.metrics().volume_mm3, 4000 - pocketVol, 1e-3));
        CHECK(slabVolume(up.get(baseUp).solid, {9.5, 9.5, 0.5}, 1, 1, 3) < 1e-4);
        CHECK(nearAbs(slabVolume(up.get(baseUp).solid, {9.5, 9.5, 5}, 1, 1, 4), 1.0 * 1.0 * 4.0, 1e-4));
        std::cout << "NOTE IPAD-011 CutDepth semantics: signed extent along sketch normal cuts (-4 from z=10 "
                     "downward, +4 from z=0 upward); Feature::reverse is ThroughCut direction per features.hpp.\n";
    }
    g.toolCase("CutDepth", 'F', "no-intersection-and-missing-target");
    {
        Document d;
        int base = d.add(L"块", Solid::box(20, 20, 10));
        atomicProtocol(d, "CutDepth far circle no intersection",
                       [&] { d.applySketchFeature(formReq(circleSketch({200, 200}, 2, 10), FeatureOp::CutDepth, -4, base)); },
                       [&] { (void)d.applySketchFeature(formReq(circleSketch({10, 10}, 2, 10), FeatureOp::CutDepth, -4, base)); },
                       [&] { CHECK(nearAbs(d.get(base).solid.metrics().volume_mm3, 4000 - pocketVol, 1e-3)); });
        CHECK(nearAbs(d.get(base).solid.metrics().volume_mm3, 4000, 1e-5) && d.sketches().empty());
        const DocSnapshot before = snap(d);
        CHECK(captureThrow([&] {
            d.applySketchFeature(formReq(circleSketch({10, 10}, 2, 10), FeatureOp::CutDepth, -4, 999));
        }).threw);
        CHECK(sameUnchanged(before, snap(d)));
    }
    g.toolCase("CutDepth", 'C', "preview-cancel");
    {
        Document d;
        int base = d.add(L"块", Solid::box(20, 20, 10));
        const DocSnapshot before = snap(d);
        Document preview = d;
        (void)preview.applySketchFeature(formReq(circleSketch({10, 10}, 2, 10), FeatureOp::CutDepth, -4, base));
        CHECK(preview.get(base).solid.metrics().volume_mm3 < 4000);
        CHECK(sameUnchanged(before, snap(d)));
    }
    g.toolCase("CutDepth", 'U', "independent-create-undo-redo");
    {
        Document d;
        int base = d.add(L"块", Solid::box(20, 20, 10));
        const int res = d.applySketchFeature(formReq(circleSketch({10, 10}, 2, 10), FeatureOp::CutDepth, -4, base, false, 0, L"盲孔"));
        CHECK(res == base && d.feature(1).operation == FeatureOp::CutDepth && nearAbs(d.feature(1).extent, -4, 1e-9));
        d.undo();
        CHECK(nearAbs(d.get(base).solid.metrics().volume_mm3, 4000, 1e-5) && d.sketches().empty() && d.featureHistory().list.empty());
        d.redo();
        CHECK(nearAbs(d.get(base).solid.metrics().volume_mm3, 4000 - pocketVol, 1e-3) && d.feature(1).operation == FeatureOp::CutDepth);
    }
    g.toolCase("CutDepth", 'R', "save-reopen-no-flip");
    {
        Document d;
        int base = d.add(L"块", Solid::box(20, 20, 10));
        (void)d.applySketchFeature(formReq(circleSketch({10, 10}, 2, 10), FeatureOp::CutDepth, -4, base));
        verifyRoundTripFile(d, temp / "b-cutdepth.rad3d", "CutDepth");
        files::SaveOptions so; so.backup = false;
        files::save(d, temp / "b-cutdepth-rb.rad3d", so);
        Document reopened = files::open(temp / "b-cutdepth-rb.rad3d");
        CHECK(nearAbs(reopened.feature(1).extent, -4, 1e-9) && reopened.feature(1).operation == FeatureOp::CutDepth);
        std::string err;
        CHECK(reopened.rebuildFeatureHistory(err) &&
              nearAbs(reopened.get(base).solid.metrics().volume_mm3, 4000 - pocketVol, 1e-3));
    }

    // ---- ThroughCut (贯穿切除) ----
    const double throughVol = 40.0 * kPi; // pi * 4 * 10
    g.toolCase("ThroughCut", 'S', "both-directions");
    {
        Document d1;
        int b1 = d1.add(L"块", Solid::box(20, 20, 10));
        (void)d1.applySketchFeature(formReq(circleSketch({10, 10}, 2, 10), FeatureOp::ThroughCut, 0, b1, false));
        CHECK(nearAbs(d1.get(b1).solid.metrics().volume_mm3, 4000 - throughVol, 1e-3));
        CHECK(slabVolume(d1.get(b1).solid, {9.5, 9.5, 0.2}, 1, 1, 9.6) < 1e-4);

        Document d2;
        int b2 = d2.add(L"块", Solid::box(20, 20, 10));
        (void)d2.applySketchFeature(formReq(circleSketch({10, 10}, 2, 0), FeatureOp::ThroughCut, 0, b2, true));
        CHECK(nearAbs(d2.get(b2).solid.metrics().volume_mm3, 4000 - throughVol, 1e-3));
        CHECK(slabVolume(d2.get(b2).solid, {9.5, 9.5, 0.2}, 1, 1, 9.6) < 1e-4);
    }
    g.toolCase("ThroughCut", 'F', "away-from-target-direction");
    {
        Document d;
        int base = d.add(L"块", Solid::box(20, 20, 10));
        atomicProtocol(d, "ThroughCut wrong direction on top plane",
                       [&] { d.applySketchFeature(formReq(circleSketch({10, 10}, 2, 10), FeatureOp::ThroughCut, 0, base, true)); },
                       [&] { (void)d.applySketchFeature(formReq(circleSketch({10, 10}, 2, 10), FeatureOp::ThroughCut, 0, base, false)); },
                       [&] { CHECK(nearAbs(d.get(base).solid.metrics().volume_mm3, 4000 - throughVol, 1e-3)); });
        CHECK(nearAbs(d.get(base).solid.metrics().volume_mm3, 4000, 1e-5) && d.sketches().empty());
    }
    g.toolCase("ThroughCut", 'C', "cancel");
    {
        Document d;
        int base = d.add(L"块", Solid::box(20, 20, 10));
        const DocSnapshot before = snap(d);
        Document preview = d;
        (void)preview.applySketchFeature(formReq(circleSketch({10, 10}, 2, 10), FeatureOp::ThroughCut, 0, base, false));
        CHECK(sameUnchanged(before, snap(d)));
    }
    g.toolCase("ThroughCut", 'U', "undo-redo");
    {
        Document d;
        int base = d.add(L"块", Solid::box(20, 20, 10));
        (void)d.applySketchFeature(formReq(circleSketch({10, 10}, 2, 10), FeatureOp::ThroughCut, 0, base, false));
        d.undo();
        CHECK(nearAbs(d.get(base).solid.metrics().volume_mm3, 4000, 1e-5));
        d.redo();
        CHECK(nearAbs(d.get(base).solid.metrics().volume_mm3, 4000 - throughVol, 1e-3));
    }
    g.toolCase("ThroughCut", 'R', "reopen");
    {
        Document d;
        int base = d.add(L"块", Solid::box(20, 20, 10));
        (void)d.applySketchFeature(formReq(circleSketch({10, 10}, 2, 0), FeatureOp::ThroughCut, 0, base, true));
        verifyRoundTripFile(d, temp / "b-throughcut.rad3d", "ThroughCut");
        files::SaveOptions so; so.backup = false;
        files::save(d, temp / "b-throughcut-rb.rad3d", so);
        Document reopened = files::open(temp / "b-throughcut-rb.rad3d");
        std::string err;
        CHECK(reopened.feature(1).reverse == true && reopened.rebuildFeatureHistory(err) &&
              nearAbs(reopened.get(base).solid.metrics().volume_mm3, 4000 - throughVol, 1e-3));
    }

    // ---- Revolve (旋转成型 RevolveU=1 / RevolveV=2) ----
    const double rev180 = 48.0 * kPi; // 0.5 * pi * (5^2 - 1^2) * 4
    g.toolCase("Revolve", 'S', "RevolveU-and-RevolveV");
    {
        const Profile rect = Profile::rectangle({2, 1}, {6, 5});
        CHECK(nearAbs(Solid::form(xyPlane(0), rect, Form::RevolveU, 180).metrics().volume_mm3, rev180, 1e-4));
        Document d;
        int id = d.applySketchFeature(formReq(Sketch{0, L"旋转截面", xyPlane(0), {rect}, {}, true},
                                              FeatureOp::NewBody, 180, 0, false, 1, L"旋转U"));
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, rev180, 1e-4) && d.feature(1).form == 1);

        const Profile rectV = Profile::rectangle({1, 2}, {5, 6});
        const double refV = Solid::form(xyPlane(0), rectV, Form::RevolveV, 120).metrics().volume_mm3;
        Document dV;
        int idV = dV.applySketchFeature(formReq(Sketch{0, L"旋转V", xyPlane(0), {rectV}, {}, true},
                                               FeatureOp::NewBody, 120, 0, false, 2, L"旋转V"));
        CHECK(nearAbs(dV.get(idV).solid.metrics().volume_mm3, refV, 1e-4) && dV.feature(1).form == 2);
    }
    g.toolCase("Revolve", 'F', "angle-limit-cross-axis-multi-region");
    {
        Document d;
        atomicProtocol(d, "Revolve > 360 degrees",
                       [&] { d.applySketchFeature(formReq(rectSketch({2, 1}, {6, 5}, 0), FeatureOp::NewBody, 361, 0, false, 1)); },
                       [&] { (void)d.applySketchFeature(formReq(rectSketch({2, 1}, {6, 5}, 0), FeatureOp::NewBody, 180, 0, false, 1)); },
                       [&] { CHECK(d.bodies().size() == 1 && nearAbs(d.bodies()[0].solid.metrics().volume_mm3, rev180, 1e-4)); });
        CHECK(d.bodies().empty());
        CHECK(captureThrow([&] { d.applySketchFeature(formReq(rectSketch({2, 1}, {6, 5}, 0), FeatureOp::NewBody, 0, 0, false, 1)); }).threw);
        CHECK(captureThrow([&] { d.applySketchFeature(formReq(rectSketch({2, -1}, {6, 4}, 0), FeatureOp::NewBody, 180, 0, false, 1)); }).threw);
        Sketch twoRegions = rectSketch({2, 1}, {6, 5}, 0);
        twoRegions.profiles.push_back(Profile::rectangle({8, 1}, {12, 5}));
        CHECK(captureThrow([&] { d.applySketchFeature(formReq(twoRegions, FeatureOp::NewBody, 180, 0, false, 1)); }).threw);
        CHECK(d.bodies().empty());
    }
    g.toolCase("Revolve", 'C', "preview-cancel");
    {
        Document d;
        const DocSnapshot before = snap(d);
        Document preview = d;
        (void)preview.applySketchFeature(formReq(rectSketch({2, 1}, {6, 5}, 0), FeatureOp::NewBody, 180, 0, false, 1));
        CHECK(preview.bodies().size() == 1 && d.bodies().empty());
        CHECK(sameUnchanged(before, snap(d)));
    }
    g.toolCase("Revolve", 'U', "undo-redo-and-parametric-update");
    {
        Document d;
        int id = d.applySketchFeature(formReq(rectSketch({2, 1}, {6, 5}, 0), FeatureOp::NewBody, 180, 0, false, 1));
        d.undo();
        CHECK(d.bodies().empty() && d.featureHistory().list.empty());
        d.redo();
        CHECK(d.bodies().size() == 1 && nearAbs(d.get(id).solid.metrics().volume_mm3, rev180, 1e-4));
        Feature f = d.feature(1);
        f.extent = 90;
        std::string err;
        CHECK(d.updateFeature(1, f, err) && nearAbs(d.get(id).solid.metrics().volume_mm3, rev180 * 0.5, 1e-4));
        d.undo();
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, rev180, 1e-4));
        d.redo();
        CHECK(nearAbs(d.get(id).solid.metrics().volume_mm3, rev180 * 0.5, 1e-4));
    }
    g.toolCase("Revolve", 'R', "save-reopen");
    {
        Document d;
        int id = d.applySketchFeature(formReq(rectSketch({2, 1}, {6, 5}, 0), FeatureOp::NewBody, 180, 0, false, 1));
        verifyRoundTripFile(d, temp / "b-revolve.rad3d", "Revolve");
        files::SaveOptions so; so.backup = false;
        files::save(d, temp / "b-revolve-rb.rad3d", so);
        Document reopened = files::open(temp / "b-revolve-rb.rad3d");
        std::string err;
        CHECK(reopened.feature(1).form == 1 && reopened.rebuildFeatureHistory(err) &&
              nearAbs(reopened.get(id).solid.metrics().volume_mm3, rev180, 1e-4));
        std::cout << "NOTE IPAD-011 Revolve layers: Document applySketchFeature(form=1/2)/updateFeature all support "
                     "S/F/C/U/R; C ABI rad3d_edit_next R3_UPDATE only accepts form==0 and iPad editFeature omits .revolve.\n";
    }
}

void runBAdvancedAndBoolean(const fs::path& temp) {
    // ---- Loft (放样) ----
    const auto circA = circleSketch({0, 0}, 5, 0, L"下圆");
    const auto circB = circleSketch({0, 0}, 5, 10, L"上圆");
    const double cylVol = 250.0 * kPi; // pi * 25 * 10
    g.toolCase("Loft", 'S', "two-circle-loft");
    {
        const auto direct = loft(circA, circB);
        CHECK(direct.ok && direct.solid.has_value() && nearRel(direct.solid->metrics().volume_mm3, cylVol, 1e-5));
        Document d;
        int aId = d.putSketch(circA, true);
        int bId = d.putSketch(circB, true);
        int body = d.applyLoftFeature(aId, 0, bId, 0);
        CHECK(nearRel(d.get(body).solid.metrics().volume_mm3, cylVol, 1e-5) && d.feature(1).kind == FeatureKind::Loft);
    }
    g.toolCase("Loft", 'F', "incompatible-sections");
    {
        Document d;
        int aId = d.putSketch(circA, true);
        int rectId = d.putSketch(rectSketch({-5, -5}, {5, 5}, 10), true);
        int bId = d.putSketch(circB, true);
        atomicProtocol(d, "Loft circle-rect reject",
                       [&] { (void)d.applyLoftFeature(aId, 0, rectId, 0); },
                       [&] { (void)d.applyLoftFeature(aId, 0, bId, 0); },
                       [&] { CHECK(d.bodies().size() == 1 && nearRel(d.bodies()[0].solid.metrics().volume_mm3, cylVol, 1e-5)); });
        CHECK(d.bodies().empty());
    }
    g.toolCase("Loft", 'C', "cancel-candidate");
    {
        Document d;
        int aId = d.putSketch(circA, true);
        int bId = d.putSketch(circB, true);
        const DocSnapshot before = snap(d);
        const auto cand = loft(d.sketch(aId), d.sketch(bId));
        CHECK(cand.ok && cand.solid.has_value());
        Document preview = d;
        (void)preview.applyLoftFeature(aId, 0, bId, 0);
        CHECK(preview.bodies().size() == 1);
        CHECK(sameUnchanged(before, snap(d)));
    }
    g.toolCase("Loft", 'U', "undo-redo");
    {
        Document d;
        int aId = d.putSketch(circA, true);
        int bId = d.putSketch(circB, true);
        int body = d.applyLoftFeature(aId, 0, bId, 0);
        d.undo();
        CHECK(d.bodies().empty() && d.featureHistory().list.empty());
        d.redo();
        CHECK(d.bodies().size() == 1 && nearRel(d.get(body).solid.metrics().volume_mm3, cylVol, 1e-5) && d.featureHistory().list.size() == 1);
    }
    g.toolCase("Loft", 'R', "save-reopen-rebuild");
    {
        Document d;
        int aId = d.putSketch(circA, true);
        int bId = d.putSketch(circB, true);
        int body = d.applyLoftFeature(aId, 0, bId, 0);
        verifyRoundTripFile(d, temp / "b-loft.rad3d", "Loft");
        files::SaveOptions so; so.backup = false;
        files::save(d, temp / "b-loft-rb.rad3d", so);
        Document reopened = files::open(temp / "b-loft-rb.rad3d");
        std::string err;
        CHECK(reopened.feature(1).kind == FeatureKind::Loft && reopened.rebuildFeatureHistory(err) &&
              nearRel(reopened.get(body).solid.metrics().volume_mm3, cylVol, 1e-5));
    }

    // ---- Sweep (扫掠) ----
    const auto sec2 = circleSketch({0, 0}, 2, 0, L"圆截面");
    Sketch pathLine;
    pathLine.name = L"直线路径";
    pathLine.plane = Plane{{0, 0, 0}, {0, -1, 0}, {1, 0, 0}}; // local v -> +Z
    pathLine.profiles = {Profile{{0, 0}, {{{0, 30}, {}, {}}}}};
    Sketch badPathSketch = pathLine;
    badPathSketch.name = L"断开路径";
    badPathSketch.profiles = {Profile{{0, 0}, {{{10, 0}, {}, {}}, {{20, 0}, {}, UV{15, 0}}}}};
    const double sweepVol = 120.0 * kPi; // pi * 4 * 30

    g.toolCase("Sweep", 'S', "straight-path-sweep");
    {
        const auto direct = sweep(sec2, pathLine);
        CHECK(direct.ok && direct.solid.has_value() && nearRel(direct.solid->metrics().volume_mm3, sweepVol, 1e-5));
        Document d;
        int sId = d.putSketch(sec2, true);
        int pId = d.putSketch(pathLine, true);
        int body = d.applySweepFeature(sId, 0, pId, 0);
        CHECK(nearRel(d.get(body).solid.metrics().volume_mm3, sweepVol, 1e-5) && d.feature(1).kind == FeatureKind::Sweep);
    }
    g.toolCase("Sweep", 'F', "discontinuous-path");
    {
        Document d;
        int sId = d.putSketch(sec2, true);
        int badId = d.putSketch(badPathSketch, true);
        int goodId = d.putSketch(pathLine, true);
        atomicProtocol(d, "Sweep broken path reject",
                       [&] { (void)d.applySweepFeature(sId, 0, badId, 0); },
                       [&] { (void)d.applySweepFeature(sId, 0, goodId, 0); },
                       [&] { CHECK(d.bodies().size() == 1 && nearRel(d.bodies()[0].solid.metrics().volume_mm3, sweepVol, 1e-5)); });
        CHECK(d.bodies().empty());
    }
    g.toolCase("Sweep", 'C', "cancel-candidate");
    {
        Document d;
        int sId = d.putSketch(sec2, true);
        int pId = d.putSketch(pathLine, true);
        const DocSnapshot before = snap(d);
        const auto cand = sweep(d.sketch(sId), d.sketch(pId));
        CHECK(cand.ok && cand.solid.has_value());
        Document preview = d;
        (void)preview.applySweepFeature(sId, 0, pId, 0);
        CHECK(preview.bodies().size() == 1);
        CHECK(sameUnchanged(before, snap(d)));
    }
    g.toolCase("Sweep", 'U', "undo-redo");
    {
        Document d;
        int sId = d.putSketch(sec2, true);
        int pId = d.putSketch(pathLine, true);
        int body = d.applySweepFeature(sId, 0, pId, 0);
        d.undo();
        CHECK(d.bodies().empty() && d.featureHistory().list.empty());
        d.redo();
        CHECK(d.bodies().size() == 1 && nearRel(d.get(body).solid.metrics().volume_mm3, sweepVol, 1e-5));
    }
    g.toolCase("Sweep", 'R', "save-reopen-rebuild");
    {
        Document d;
        int sId = d.putSketch(sec2, true);
        int pId = d.putSketch(pathLine, true);
        int body = d.applySweepFeature(sId, 0, pId, 0);
        verifyRoundTripFile(d, temp / "b-sweep.rad3d", "Sweep");
        files::SaveOptions so; so.backup = false;
        files::save(d, temp / "b-sweep-rb.rad3d", so);
        Document reopened = files::open(temp / "b-sweep-rb.rad3d");
        std::string err;
        CHECK(reopened.feature(1).kind == FeatureKind::Sweep && reopened.rebuildFeatureHistory(err) &&
              nearRel(reopened.get(body).solid.metrics().volume_mm3, sweepVol, 1e-5));
    }

    // ---- Boolean Fuse / Cut / Common via Document::combine ----
    std::cout << "NOTE IPAD-011 Boolean layer contract: Document::combine commits direct body snapshots (not a "
                 "parametric Feature recipe item); U/R verified on Document snapshots, R reopens with empty undo stack.\n";

    // Fuse
    g.toolCase("BooleanFuse", 'S', "overlap-fuse");
    {
        Document d;
        int a = d.add(L"A", Solid::box(10, 10, 10));
        int b = d.add(L"B", Solid::box(10, 10, 10, {5, 0, 0}));
        d.combine(a, b, BooleanOp::Fuse, false);
        CHECK(d.bodies().size() == 1 && nearAbs(d.get(a).solid.metrics().volume_mm3, 1500, 1e-5));

        g.toolCase("BooleanFuse", 'U', "undo-redo");
        d.undo();
        CHECK(d.bodies().size() == 2 && nearAbs(d.get(a).solid.metrics().volume_mm3, 1000, 1e-5));
        d.redo();
        CHECK(d.bodies().size() == 1 && nearAbs(d.get(a).solid.metrics().volume_mm3, 1500, 1e-5));

        g.toolCase("BooleanFuse", 'C', "candidate-cancel");
        {
            const DocSnapshot before = snap(d);
            const auto cand = Solid::box(10, 10, 10).combine(BooleanOp::Fuse, Solid::box(10, 10, 10, {5, 0, 0}));
            CHECK(nearAbs(cand.metrics().volume_mm3, 1500, 1e-5));
            Document preview = d;
            int pb = preview.add(L"临时", Solid::box(5, 5, 5, {2, 2, 0}));
            preview.combine(preview.bodies()[0].id, pb, BooleanOp::Fuse, false);
            CHECK(sameUnchanged(before, snap(d)));
        }
    }
    g.toolCase("BooleanFuse", 'F', "same-operand-atomic-single-step");
    {
        Document d;
        int a = d.add(L"A", Solid::box(10, 10, 10));
        int b = d.add(L"B", Solid::box(10, 10, 10, {5, 0, 0}));
        atomicProtocol(d, "Fuse same operand clean",
                       [&] { d.combine(a, a, BooleanOp::Fuse, false); },
                       [&] { d.combine(a, b, BooleanOp::Fuse, false); },
                       [&] { CHECK(d.bodies().size() == 1 && nearAbs(d.get(a).solid.metrics().volume_mm3, 1500, 1e-5)); });
        CHECK(d.bodies().size() == 2);
    }
    g.toolCase("BooleanFuse", 'R', "save-reopen");
    {
        Document d;
        int a = d.add(L"A", Solid::box(10, 10, 10));
        int b = d.add(L"B", Solid::box(10, 10, 10, {5, 0, 0}));
        d.combine(a, b, BooleanOp::Fuse, false);
        verifyRoundTripFile(d, temp / "b-boolean-fuse.rad3d", "BooleanFuse");
    }

    // Cut
    g.toolCase("BooleanCut", 'S', "overlap-cut");
    {
        Document d;
        int a = d.add(L"A", Solid::box(10, 10, 10));
        int b = d.add(L"B", Solid::box(10, 10, 10, {5, 0, 0}));
        d.combine(a, b, BooleanOp::Cut, false);
        CHECK(d.bodies().size() == 1 && nearAbs(d.get(a).solid.metrics().volume_mm3, 500, 1e-5));

        g.toolCase("BooleanCut", 'U', "undo-redo");
        d.undo();
        CHECK(d.bodies().size() == 2 && nearAbs(d.get(a).solid.metrics().volume_mm3, 1000, 1e-5));
        d.redo();
        CHECK(d.bodies().size() == 1 && nearAbs(d.get(a).solid.metrics().volume_mm3, 500, 1e-5));

        g.toolCase("BooleanCut", 'C', "candidate-cancel");
        {
            const DocSnapshot before = snap(d);
            Document preview = d;
            int other = preview.add(L"刀", Solid::box(5, 5, 5, {1, 1, 1}));
            preview.combine(preview.bodies()[0].id, other, BooleanOp::Cut, false);
            CHECK(sameUnchanged(before, snap(d)));
        }
        g.toolCase("BooleanCut", 'F', "disjoint-cut");
        atomicProtocol(d, "Cut disjoint after prior cut",
                       [&] { d.cutProfile(a, Solid::box(3, 3, 3, {90, 90, 90})); },
                       [&] { d.cutProfile(a, Solid::box(2, 2, 2, {1, 2, 2})); },
                       [&] { CHECK(nearAbs(d.get(a).solid.metrics().volume_mm3, 500 - 8, 1e-4)); });
        CHECK(nearAbs(d.get(a).solid.metrics().volume_mm3, 500, 1e-5));

        g.toolCase("BooleanCut", 'R', "save-reopen");
        verifyRoundTripFile(d, temp / "b-boolean-cut.rad3d", "BooleanCut");
    }

    // Common
    g.toolCase("BooleanCommon", 'S', "overlap-common");
    {
        Document d;
        int a = d.add(L"A", Solid::box(10, 10, 10));
        int b = d.add(L"B", Solid::box(10, 10, 10, {5, 0, 0}));
        d.combine(a, b, BooleanOp::Common, false);
        CHECK(d.bodies().size() == 1 && nearAbs(d.get(a).solid.metrics().volume_mm3, 500, 1e-5));

        g.toolCase("BooleanCommon", 'U', "undo-redo");
        d.undo();
        CHECK(d.bodies().size() == 2 && nearAbs(d.get(a).solid.metrics().volume_mm3, 1000, 1e-5));
        d.redo();
        CHECK(d.bodies().size() == 1 && nearAbs(d.get(a).solid.metrics().volume_mm3, 500, 1e-5));

        g.toolCase("BooleanCommon", 'C', "candidate-cancel");
        {
            const DocSnapshot before = snap(d);
            const auto cand = Solid::box(10, 10, 10).combine(BooleanOp::Common, Solid::box(10, 10, 10, {5, 0, 0}));
            CHECK(nearAbs(cand.metrics().volume_mm3, 500, 1e-5));
            Document preview = d;
            preview.toggle(preview.bodies()[0].id);
            CHECK(sameUnchanged(before, snap(d)));
        }

        g.toolCase("BooleanCommon", 'F', "disjoint-common");
        Document df;
        int fa = df.add(L"A", Solid::box(10, 10, 10));
        int fb = df.add(L"B", Solid::box(10, 10, 10, {5, 0, 0}));
        df.add(L"Far", Solid::box(5, 5, 5, {100, 0, 0}));
        int farId = df.bodies().back().id;
        atomicProtocol(df, "Common disjoint then valid common",
                       [&] { df.combine(fa, farId, BooleanOp::Common, false); },
                       [&] { df.combine(fa, fb, BooleanOp::Common, false); },
                       [&] { CHECK(nearAbs(df.get(fa).solid.metrics().volume_mm3, 500, 1e-5)); });
        CHECK(df.bodies().size() == 3);

        g.toolCase("BooleanCommon", 'R', "save-reopen");
        verifyRoundTripFile(df, temp / "b-boolean-common-base.rad3d", "BooleanCommon pre");
        verifyRoundTripFile(d, temp / "b-boolean-common.rad3d", "BooleanCommon");
    }
}

template <class F>
void runGuarded(const char* label, F fn) {
    try {
        fn();
    } catch (const std::exception& e) {
        ++g.failures;
        std::cout << "[FAIL] uncaught std exception in group " << label << ": " << (e.what() ? e.what() : "<null>") << "\n";
    } catch (...) {
        ++g.failures;
        std::cout << "[FAIL] uncaught non-std exception in group " << label << "\n";
    }
}

} // namespace

int main() {
    const auto t0 = std::chrono::steady_clock::now();
    fs::path tempPath;
    {
        TempDir temp("suite");
        tempPath = temp.path;
        runGuarded("A01_A04", [] { runA01_A04(); });
        runGuarded("A05_A07", [] { runA05_A07(); });
        runGuarded("A08_A10", [&] { runA08_A10(temp.path); });
        runGuarded("A11", [&] { runA11(temp.path); });
        runGuarded("A12", [] { runA12(); });
        runGuarded("BChamferFillet", [&] { runBChamferAndFillet(temp.path); });
        runGuarded("BShell", [&] { runBShell(temp.path); });
        runGuarded("BPushPull", [&] { runBPushPull(temp.path); });
        runGuarded("BMoveRotate", [&] { runBMoveAndRotate(temp.path); });
        runGuarded("BArraysCopyScaleMirror", [&] { runBArraysCopyScaleMirror(temp.path); });
        runGuarded("BOffsetSplitAlign", [&] { runBOffsetSplitAlign(temp.path); });
        runGuarded("BFormFeatures", [&] { runBFormFeatures(temp.path); });
        runGuarded("BAdvancedBoolean", [&] { runBAdvancedAndBoolean(temp.path); });
    }
    const bool tempCleaned = !fs::exists(tempPath);
    if (!tempCleaned) {
        ++g.failures;
        std::cout << "[FAIL] temporary directory was not cleaned up: " << tempPath.string() << "\n";
        std::error_code ec;
        fs::remove_all(tempPath, ec);
    }

    // IPAD-011 matrix completeness: every registered tool must have executed S, F, C, U, R cells.
    for (const auto& [tool, cells] : g.toolCells) {
        (void)cells;
        const int s = g.cellCount(tool, 'S'), f = g.cellCount(tool, 'F'), c = g.cellCount(tool, 'C'),
                  u = g.cellCount(tool, 'U'), r = g.cellCount(tool, 'R');
        std::cout << "TOOL " << tool << " S=" << s << " F=" << f << " C=" << c << " U=" << u << " R=" << r << "\n";
        if (s < 1 || f < 1 || c < 1 || u < 1 || r < 1) {
            ++g.failures;
            std::cout << "[FAIL] IPAD-011 matrix incomplete for tool " << tool << "\n";
        }
    }
    for (const auto& [cat, cases] : g.catCases)
        std::cout << "CATEGORY " << cat << " cases=" << cases << " failures=" << g.catFailures[cat]
                  << " assertions=" << g.catAssertions[cat] << "\n";

    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    const std::size_t toolCount = g.toolCells.size();
    std::cout << "TEMP_CLEANED=" << (tempCleaned ? 1 : 0) << " assertions=" << g.assertions
              << " elapsed_ms=" << elapsedMs << "\n";
    if (g.failures == 0) {
        std::cout << "PASS betaGeometry failures=0 tools=" << toolCount << " cases=" << g.cases << "\n";
        return 0;
    }
    std::cout << "FAIL betaGeometry failures=" << g.failures << " tools=" << toolCount << " cases=" << g.cases << "\n";
    return 1;
}
