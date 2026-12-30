// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/regions.hpp>
#include <rad3d/sketch.hpp>

#include <cmath>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace rad3d;

namespace {

constexpr double pi = std::numbers::pi;
constexpr double areaTol = 1e-5;

void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
    std::cout << "PASS " << what << std::endl;
}

Profile circle(double u, double v, double r) { return Profile::circle({u, v}, r); }
Profile rect(double u0, double v0, double u1, double v1) {
    return Profile::rectangle({u0, v0}, {u1, v1});
}

// Straight-segment chain through the given vertices (the last point normally
// repeats the start to close the contour).
Profile polyline(UV start, std::initializer_list<UV> points) {
    Profile p;
    p.start = start;
    for (const UV& point : points) p.chain.push_back({point, std::nullopt, std::nullopt});
    return p;
}

void expectRegion(const regions::Region& region, int outer, std::vector<int> holes,
                  double area, const char* what) {
    if (region.outer != outer || region.holes != holes ||
        !(std::abs(region.area - area) <= areaTol)) {
        std::cerr << "region mismatch for " << what << ": outer=" << region.outer
                  << " (expected " << outer << "), holes=[";
        for (int h : region.holes) std::cerr << h << ' ';
        std::cerr << "] (expected [";
        for (int h : holes) std::cerr << h << ' ';
        std::cerr << "]), area=" << region.area << " (expected " << area << ")\n";
        throw std::runtime_error(what);
    }
    check(true, what);
}

regions::Result clean(const std::vector<Profile>& profiles, const char* what) {
    auto result = regions::analyze(profiles);
    if (!result.ok() || result.regions.empty()) {
        std::cerr << "unexpected analysis failure for " << what;
        if (!result.issues.empty()) std::cerr << ": " << result.issues[0].message;
        std::cerr << '\n';
        throw std::runtime_error(what);
    }
    check(true, what);
    return result;
}

void expectIssue(const std::vector<Profile>& profiles, regions::IssueKind kind,
                 int contour, int edge, int otherContour, int otherEdge,
                 const char* what, const char* expectedMessage = nullptr) {
    auto result = regions::analyze(profiles);
    if (result.ok() || result.issues.empty()) {
        std::cerr << "expected an issue for " << what << " but analysis succeeded\n";
        throw std::runtime_error(what);
    }
    const auto& issue = result.issues[0];
    if (issue.kind != kind || issue.contour != contour || issue.edge != edge ||
        issue.otherContour != otherContour || issue.otherEdge != otherEdge) {
        std::cerr << "issue mismatch for " << what << ": kind=" << static_cast<int>(issue.kind)
                  << " contour=" << issue.contour << " edge=" << issue.edge
                  << " otherContour=" << issue.otherContour << " otherEdge=" << issue.otherEdge
                  << " message=\"" << issue.message << "\"\n";
        throw std::runtime_error(what);
    }
    if (!result.regions.empty()) {
        std::cerr << "regions must be empty when issues are reported: " << what << '\n';
        throw std::runtime_error(what);
    }
    if (issue.message.empty()) throw std::runtime_error(what);
    if (expectedMessage && issue.message != expectedMessage) {
        std::cerr << "message mismatch for " << what << ": got \"" << issue.message
                  << "\", expected \"" << expectedMessage << "\"\n";
        throw std::runtime_error(what);
    }
    check(true, what);
}

void verifyEmptyAndSingleContours() {
    auto empty = regions::analyze({});
    check(empty.issues.size() == 1 && empty.issues[0].kind == regions::IssueKind::Empty &&
              empty.regions.empty() && empty.issues[0].contour == -1 &&
              empty.issues[0].edge == -1 && empty.issues[0].otherContour == -1 &&
              empty.issues[0].otherEdge == -1 && !empty.issues[0].message.empty() && !empty.ok(),
          "empty profiles report IssueKind::Empty and no regions");

    auto singleCircle = clean({circle(10, 20, 5)}, "single circle is one clean region");
    check(singleCircle.regions.size() == 1, "single circle produces exactly one region");
    expectRegion(singleCircle.regions[0], 0, {}, 25 * pi, "single circle area is pi*r^2");

    auto singleRect = clean({rect(0, 0, 80, 50)}, "single rectangle is one clean region");
    check(singleRect.regions.size() == 1, "single rectangle produces exactly one region");
    expectRegion(singleRect.regions[0], 0, {}, 4000, "single rectangle area is width*height");
}

void verifyHolesAndRings() {
    auto plate = clean({rect(0, 0, 80, 50), circle(40, 25, 5)},
                       "rectangle with circular hole is one region");
    check(plate.regions.size() == 1, "rectangle with circular hole produces one region");
    expectRegion(plate.regions[0], 0, {1}, 4000 - 25 * pi,
                 "rectangle with circular hole has net area 4000-25*pi");

    auto swapped = clean({circle(40, 25, 5), rect(0, 0, 80, 50)},
                        "hole listed before outer is still classified by containment");
    check(swapped.regions.size() == 1, "swapped hole/outer order produces one region");
    expectRegion(swapped.regions[0], 1, {0}, 4000 - 25 * pi,
                 "swapped hole/outer order keeps the same net area");

    Profile cwRect = polyline({0, 0}, {{0, 50}, {80, 50}, {80, 0}, {0, 0}});
    auto clockwise = clean({cwRect, circle(40, 25, 5)},
                           "clockwise outer chain with circular hole is one region");
    check(clockwise.regions.size() == 1, "clockwise outer chain produces one region");
    expectRegion(clockwise.regions[0], 0, {1}, 4000 - 25 * pi,
                 "clockwise outer chain keeps the same net area");

    auto ring = clean({circle(0, 0, 10), circle(0, 0, 4)},
                      "concentric circles form one ring region");
    check(ring.regions.size() == 1, "concentric circles produce exactly one region");
    expectRegion(ring.regions[0], 0, {1}, 84 * pi, "concentric ring area is pi*(10^2-4^2)");

    auto ringSwapped = clean({circle(0, 0, 4), circle(0, 0, 10)},
                             "concentric circles in reverse order form one ring region");
    check(ringSwapped.regions.size() == 1, "reversed concentric circles produce one region");
    expectRegion(ringSwapped.regions[0], 1, {0}, 84 * pi,
                 "reversed concentric ring area is pi*(10^2-4^2)");
}

void verifyMultipleOuterContours() {
    auto twoRects = clean({rect(0, 0, 10, 20), rect(30, 0, 40, 5)},
                          "two separate rectangles are two regions");
    check(twoRects.regions.size() == 2 &&
              twoRects.regions[0].holes.empty() && twoRects.regions[1].holes.empty(),
          "two disjoint outer contours produce two hole-free regions");
    expectRegion(twoRects.regions[0], 0, {}, 200, "first disjoint rectangle area is 10*20");
    expectRegion(twoRects.regions[1], 1, {}, 50, "second disjoint rectangle area is 10*5");

    auto twoCircles = clean({circle(0, 0, 2), circle(10, 0, 3)},
                            "two separate circles are two regions");
    check(twoCircles.regions.size() == 2, "two disjoint circles produce exactly two regions");
    expectRegion(twoCircles.regions[0], 0, {}, 4 * pi, "first disjoint circle area is pi*2^2");
    expectRegion(twoCircles.regions[1], 1, {}, 9 * pi, "second disjoint circle area is pi*3^2");

    auto twoHoles = clean({rect(0, 0, 100, 60), circle(20, 30, 5), circle(80, 30, 5)},
                          "rectangle with two circular holes is one region");
    check(twoHoles.regions.size() == 1, "two holes under one outer produce one region");
    expectRegion(twoHoles.regions[0], 0, {1, 2}, 6000 - 50 * pi,
                 "two holes are both direct holes and both areas are removed");

    auto pairHoles = clean({rect(0, 0, 30, 20), circle(15, 10, 4), rect(100, 0, 130, 20),
                            circle(115, 10, 4)},
                           "two separate outer contours each with a hole are two regions");
    check(pairHoles.regions.size() == 2, "two outer-plus-hole pairs produce two regions");
    expectRegion(pairHoles.regions[0], 0, {1}, 600 - 16 * pi,
                 "first outer region has its own hole and net area");
    expectRegion(pairHoles.regions[1], 2, {3}, 600 - 16 * pi,
                 "second outer region has its own hole and net area");
}

void verifyNestedIslands() {
    auto plate = clean({rect(0, 0, 100, 60), circle(50, 30, 20), circle(42, 30, 6),
                        circle(58, 30, 6)},
                       "plate with hole and two islands inside the hole is accepted");
    check(plate.regions.size() == 3, "plate, hole and two islands produce three regions");
    expectRegion(plate.regions[0], 0, {1}, 6000 - 400 * pi,
                 "plate region removes only its direct circular hole");
    expectRegion(plate.regions[1], 2, {}, 36 * pi,
                 "first island inside the hole is its own region");
    expectRegion(plate.regions[2], 3, {}, 36 * pi,
                 "second island inside the hole is a separate region");
    check(plate.regions[0].holes == std::vector<int>{1} &&
              plate.regions[1].outer != 0 && plate.regions[2].outer != 0,
          "hole islands are separate regions, not holes of the plate");

    auto deep = clean({rect(0, 0, 100, 100), circle(50, 50, 30), circle(50, 50, 20),
                       circle(50, 50, 8)},
                      "four-level concentric nesting is accepted");
    check(deep.regions.size() == 2, "four-level nesting produces outer plate plus island region");
    expectRegion(deep.regions[0], 0, {1}, 10000 - 900 * pi,
                 "outer plate removes the full level-1 hole area");
    expectRegion(deep.regions[1], 2, {3}, 400 * pi - 64 * pi,
                 "level-2 island removes its own level-3 hole only");

    auto deepRects = clean({rect(0, 0, 100, 100), rect(20, 20, 80, 80), rect(30, 30, 70, 70),
                            rect(40, 40, 60, 60)},
                           "four-level rectangle nesting is accepted");
    check(deepRects.regions.size() == 2, "four-level rectangle nesting produces two regions");
    expectRegion(deepRects.regions[0], 0, {1}, 6400,
                 "outer rectangle removes the level-1 hole only");
    expectRegion(deepRects.regions[1], 2, {3}, 1200,
                 "island rectangle removes its own inner hole");

    Profile cwOuter = polyline({0, 0}, {{0, 100}, {100, 100}, {100, 0}, {0, 0}});
    Profile cwHole = polyline({20, 20}, {{20, 80}, {80, 80}, {80, 20}, {20, 20}});
    Profile cwIsland = polyline({30, 30}, {{30, 70}, {70, 70}, {70, 30}, {30, 30}});
    auto cw = clean({cwOuter, cwHole, cwIsland}, "clockwise nested rectangles are accepted");
    check(cw.regions.size() == 2, "clockwise nested rectangles produce two regions");
    expectRegion(cw.regions[0], 0, {1}, 6400, "clockwise plate region area with hole removed");
    expectRegion(cw.regions[1], 2, {}, 1600, "clockwise island rectangle is its own region");
}

void verifyOpenContours() {
    Profile missing = rect(0, 0, 80, 50);
    missing.chain.pop_back();
    expectIssue({missing}, regions::IssueKind::Open, 0, 2, -1, -1,
                "open chain from a removed last edge localises the last edge",
                "contour 0 edge 2 is open");

    Profile open5 = polyline({0, 0}, {{20, 0}, {80, 0}, {80, 50}, {0, 50}, {0, 25}});
    expectIssue({circle(500, 500, 1), rect(-100, -100, -50, -50), open5},
                regions::IssueKind::Open, 2, 4, -1, -1,
                "open five-edge contour at index 2 localises contour 2 edge 4",
                "contour 2 edge 4 is open");

    Profile erased = rect(0, 0, 80, 50);
    erased.erase(0);
    expectIssue({erased}, regions::IssueKind::Open, 0, 2, -1, -1,
                "erasing the first edge leaves an open contour at the last edge");

    Profile restarted{{0, 0},
                      {{{10, 0}, {}},
                       {{10, 10}, {}},
                       {{0, 10}, {}, UV{5, 5}},
                       {{0, 0}, {}}}};
    expectIssue({restarted}, regions::IssueKind::Open, 0, 1, -1, -1,
                "restart gap localises the edge before the break",
                "contour 0 edge 1 is open");

    Profile restartedTwice = rect(0, 0, 10, 10);
    restartedTwice.erase(0);
    restartedTwice.erase(1);
    expectIssue({restartedTwice}, regions::IssueKind::Open, 0, 0, -1, -1,
                "second erase on an open chain creates a restart localised to edge 0");

    expectIssue({Profile{{0, 0}, {{{10, 0}, {}}}}}, regions::IssueKind::Open, 0, 0, -1, -1,
                "single-edge chain is open at edge 0");
}

void verifyDegenerateContours() {
    expectIssue({Profile{{0, 0}, {}, 0.0}}, regions::IssueKind::Degenerate, 0, -1, -1, -1,
                "zero-radius circle is degenerate",
                "contour 0 is degenerate");
    expectIssue({circle(100, 100, 1), Profile{{5, 5}, {}, 0.0}},
                regions::IssueKind::Degenerate, 1, -1, -1, -1,
                "zero-radius circle at contour 1 is localised to contour 1");
    expectIssue({Profile{{0, 0}, {}, 1e-8}}, regions::IssueKind::Degenerate, 0, -1, -1, -1,
                "sub-tolerance radius is degenerate");
    expectIssue({Profile{{0, 0}, {}, -3.0}}, regions::IssueKind::Degenerate, 0, -1, -1, -1,
                "negative radius is degenerate");
    expectIssue({Profile{{0, 0}, {}, std::numeric_limits<double>::quiet_NaN()}},
                regions::IssueKind::Degenerate, 0, -1, -1, -1,
                "NaN radius is degenerate");
    expectIssue({Profile{{0, 0}, {}, std::numeric_limits<double>::infinity()}},
                regions::IssueKind::Degenerate, 0, -1, -1, -1,
                "infinite radius is degenerate");

    Profile mixed = circle(0, 0, 5);
    mixed.chain.push_back({UV{1, 0}, std::nullopt, std::nullopt});
    expectIssue({mixed}, regions::IssueKind::Degenerate, 0, 0, -1, -1,
                "circle mixed with chain edges is degenerate");

    Profile repeated = polyline({0, 0}, {{10, 0}, {10, 0}, {10, 10}, {0, 10}, {0, 0}});
    expectIssue({circle(100, 0, 1), repeated}, regions::IssueKind::Degenerate, 1, 1, -1, -1,
                "zero-length edge is localised to contour 1 edge 1",
                "contour 1 edge 1 is degenerate");

    Profile zeroClose = polyline({0, 0}, {{10, 0}, {10, 10}, {0, 10}, {0, 0}, {0, 0}});
    expectIssue({zeroClose}, regions::IssueKind::Degenerate, 0, 4, -1, -1,
                "zero-length closing edge is localised to edge 4");

    Profile folded = polyline({0, 0}, {{10, 0}, {0, 0}});
    expectIssue({folded}, regions::IssueKind::Degenerate, 0, -1, -1, -1,
                "folded-back two-edge chain with zero enclosed area is degenerate");

    Profile collinearArc = polyline({0, 0}, {{10, 0}, {10, 10}, {0, 0}});
    collinearArc.chain[0].through = UV{5, 0};
    expectIssue({collinearArc}, regions::IssueKind::Degenerate, 0, 0, -1, -1,
                "three-point arc with collinear points is degenerate");

    Profile throughStart = polyline({0, 0}, {{10, 0}, {10, 10}, {0, 0}});
    throughStart.chain[0].through = UV{0, 0};
    expectIssue({throughStart}, regions::IssueKind::Degenerate, 0, 0, -1, -1,
                "three-point arc passing through its start is degenerate");

    Profile nanArc = polyline({0, 0}, {{10, 0}, {10, 10}, {0, 0}});
    nanArc.chain[0].through = UV{std::numeric_limits<double>::quiet_NaN(), 1};
    expectIssue({nanArc}, regions::IssueKind::Degenerate, 0, 0, -1, -1,
                "three-point arc with non-finite through point is degenerate");
}

void verifySelfIntersections() {
    Profile bowtie = polyline({0, 0}, {{10, 10}, {0, 10}, {10, 0}, {0, 0}});
    expectIssue({bowtie}, regions::IssueKind::SelfIntersection, 0, 0, 0, 2,
                "bow-tie self-intersection localises edges 0 and 2",
                "contour 0 edge 0 self-intersects edge 2");
    expectIssue({rect(100, 100, 110, 110), bowtie}, regions::IssueKind::SelfIntersection, 1, 0, 1, 2,
                "self-intersection at contour 1 reports contour 1 on both sides",
                "contour 1 edge 0 self-intersects edge 2");
    expectIssue({circle(5, 5, 20), bowtie}, regions::IssueKind::SelfIntersection, 1, 0, 1, 2,
                "self-intersection is reported before cross-contour overlap");

    Profile eight{{5, 5},
                  {{{0, 5}, {}},
                   {{0, 10}, {}},
                   {{5, 10}, {}},
                   {{5, 5}, {}},
                   {{10, 5}, {}},
                   {{10, 0}, {}},
                   {{5, 0}, {}},
                   {{5, 5}, {}}}};
    expectIssue({eight}, regions::IssueKind::SelfIntersection, 0, 0, 0, 3,
                "figure-eight sharing only a non-adjacent vertex counts as self-intersection",
                "contour 0 edge 0 self-intersects edge 3");

    Profile arcCross = polyline({0, 0}, {{10, 0}, {10, 3}, {-3, 3}, {0, 0}});
    arcCross.chain[0].through = UV{5, 5};
    expectIssue({arcCross}, regions::IssueKind::SelfIntersection, 0, 0, 0, 2,
                "arc crossing a non-adjacent line is a self-intersection",
                "contour 0 edge 0 self-intersects edge 2");
}

void verifyOverlaps() {
    expectIssue({rect(0, 0, 10, 10), rect(5, 5, 15, 15)}, regions::IssueKind::Overlap, 0, 1, 1, 0,
                "overlapping rectangles localise crossing edges 1 and 0",
                "contour 0 edge 1 overlaps contour 1 edge 0");
    expectIssue({circle(0, 0, 5), circle(6, 0, 5)}, regions::IssueKind::Overlap, 0, -1, 1, -1,
                "overlapping circles report contour-level edges",
                "contour 0 overlaps contour 1");
    expectIssue({circle(0, 0, 5), circle(0, 0, 5)}, regions::IssueKind::Overlap, 0, -1, 1, -1,
                "coincident circles overlap");
    expectIssue({rect(0, 0, 10, 10), rect(0, 0, 10, 10)}, regions::IssueKind::Overlap, 0, 0, 1, 0,
                "coincident rectangles overlap at their first edges");
    expectIssue({rect(0, 0, 10, 10), rect(10, 0, 20, 10)}, regions::IssueKind::Overlap, 0, 0, 1, 0,
                "rectangles touching along an edge count as overlap",
                "contour 0 edge 0 overlaps contour 1 edge 0");
    expectIssue({rect(0, 0, 10, 10), rect(10, 10, 20, 20)}, regions::IssueKind::Overlap, 0, 1, 1, 0,
                "rectangles touching at a corner count as overlap");
    expectIssue({rect(0, 0, 10, 10), circle(15, 5, 5)}, regions::IssueKind::Overlap, 0, 1, 1, -1,
                "circle externally tangent to a rectangle edge is overlap");
    expectIssue({rect(0, 0, 10, 10), circle(10, 5, 3)}, regions::IssueKind::Overlap, 0, 1, 1, -1,
                "circle crossing a rectangle boundary is overlap");
    expectIssue({rect(0, 0, 10, 10), circle(5, 5, 5)}, regions::IssueKind::Overlap, 0, 0, 1, -1,
                "circle internally tangent to a rectangle is overlap");
    expectIssue({circle(0, 0, 10), circle(0, 0, 10 - 5e-7)}, regions::IssueKind::Overlap, 0, -1, 1, -1,
                "concentric circles closer than the contact tolerance count as touching");
    expectIssue({circle(100, 100, 1), rect(0, 0, 10, 10), rect(5, 5, 15, 15)},
                regions::IssueKind::Overlap, 1, 1, 2, 0,
                "overlap localises higher contour indices at contour 1 edge 1 and contour 2 edge 0");

    auto clear = clean({rect(0, 0, 10, 10), circle(15.001, 5, 5)},
                       "1e-3 clearance between rectangle and circle is not overlap");
    check(clear.regions.size() == 2, "cleared circle outside rectangle is its own region");
    expectRegion(clear.regions[0], 0, {}, 100, "clear rectangle region area");
    expectRegion(clear.regions[1], 1, {}, 25 * pi, "clear external circle region area");

    auto nearHole = clean({rect(0, 0, 10, 10), circle(5, 5, 4.999)},
                          "1e-3 clearance between circle and rectangle hole is not overlap");
    check(nearHole.regions.size() == 1, "near-clearance circle is still a hole");
    expectRegion(nearHole.regions[0], 0, {1}, 100 - pi * 4.999 * 4.999,
                 "near-clearance circular hole area is removed");
}

void verifyArcs() {
    Profile half{{0, 0}, {{{10, 0}, UV{5, 5}}, {{0, 0}, {}}}};
    auto halfResult = clean({half}, "semicircle and chord contour is accepted");
    check(halfResult.regions.size() == 1, "semicircle and chord contour produces one region");
    expectRegion(halfResult.regions[0], 0, {}, 12.5 * pi,
                 "semicircle and chord area is 12.5*pi");

    Profile arch = polyline({-5, 0}, {{5, 0}, {5, 10}, {-5, 10}, {-5, 0}});
    arch.chain[2].through = UV{0, 15};
    auto archResult = clean({arch}, "rectangle plus arc arch is accepted");
    check(archResult.regions.size() == 1, "line-and-arc arch produces one region");
    expectRegion(archResult.regions[0], 0, {}, 100 + 12.5 * pi,
                 "line-and-arc arch area is 100+12.5*pi");

    Profile major{{10, 0}, {{{0, -10}, UV{-10, 0}}, {{10, 0}, {}}}};
    auto majorResult = clean({major}, "major three-point arc with chord is accepted");
    check(majorResult.regions.size() == 1, "major-arc contour produces one region");
    expectRegion(majorResult.regions[0], 0, {}, 75 * pi + 50,
                 "major-arc contour area is 75*pi+50");

    const double a = 0.05;
    Profile almost{{10, 0},
                   {{{10 * std::cos(a), 10 * std::sin(a)}, UV{-10, 0}}, {{10, 0}, {}}}};
    auto almostResult = clean({almost}, "almost-full three-point arc with tiny chord is accepted");
    check(almostResult.regions.size() == 1, "almost-full arc contour produces one region");
    expectRegion(almostResult.regions[0], 0, {}, pi * 100 - 50 * (a - std::sin(a)),
                 "almost-full arc area removes only the tiny minor segment");

    Profile lens{{-10, 0}, {{{10, 0}, UV{0, 10}}, {{-10, 0}, UV{0, -10}}}};
    auto lensResult = clean({lens}, "two three-point arcs form a closed circle contour");
    check(lensResult.regions.size() == 1, "two-arc contour produces one region");
    expectRegion(lensResult.regions[0], 0, {}, 100 * pi,
                 "two-arc contour encloses the full circle area 100*pi");

    Profile dHole{{30, 30}, {{{70, 30}, UV{50, 50}}, {{30, 30}, {}}}};
    auto dPlate = clean({rect(0, 0, 100, 60), dHole},
                        "rectangular plate with arc-bounded hole is accepted");
    check(dPlate.regions.size() == 1, "plate with arc-bounded hole produces one region");
    expectRegion(dPlate.regions[0], 0, {1}, 6000 - 200 * pi,
                 "arc-bounded semicircular hole area 200*pi is removed from the plate");

    Profile dOuter{{30, 30}, {{{70, 30}, UV{50, 50}}, {{30, 30}, {}}}};
    auto dWithIsland = clean({dOuter, circle(50, 38, 5)},
                             "arc-bounded outer contour with circular island is accepted");
    check(dWithIsland.regions.size() == 1, "arc outer with circular island produces one region");
    expectRegion(dWithIsland.regions[0], 0, {1}, 175 * pi,
                 "arc-bounded outer minus circular hole area is 175*pi");

    Profile dHoleSmall{{35, 30}, {{{65, 30}, UV{50, 45}}, {{35, 30}, {}}}};
    auto circleWithIsland = clean({circle(50, 30, 30), dHoleSmall},
                                  "circle outer with arc-bounded hole is accepted");
    check(circleWithIsland.regions.size() == 1, "circle outer with arc hole produces one region");
    expectRegion(circleWithIsland.regions[0], 0, {1}, 900 * pi - 112.5 * pi,
                 "circle minus half-disc hole area is 787.5*pi");

    Profile dOuterBig{{20, 30}, {{{80, 30}, UV{50, 60}}, {{20, 30}, {}}}};
    Profile dHoleBig{{40, 36}, {{{60, 36}, UV{50, 46}}, {{40, 36}, {}}}};
    auto cwNested = clean({dOuterBig, dHoleBig}, "clockwise arc-bounded outer and hole are accepted");
    check(cwNested.regions.size() == 1, "clockwise arc outer and hole produce one region");
    expectRegion(cwNested.regions[0], 0, {1}, 400 * pi,
                 "clockwise arc outer minus arc hole area is 400*pi");

    Profile deepArc{{10, 30}, {{{90, 30}, UV{50, 70}}, {{10, 30}, {}}}};
    auto arcDeep = clean({circle(50, 30, 100), circle(50, 30, 80), deepArc, circle(50, 40, 5)},
                         "four-level nesting with an arc-bounded island is accepted");
    check(arcDeep.regions.size() == 2, "four-level arc nesting produces two regions");
    expectRegion(arcDeep.regions[0], 0, {1}, 3600 * pi,
                 "outer circle region removes the level-1 circle hole only");
    expectRegion(arcDeep.regions[1], 2, {3}, 775 * pi,
                 "arc-bounded island region removes only its inner circle hole");

    // A concave major-arc contour: the circle centred at (50,30) with R=20,
    // missing the fourth-quadrant minor segment; area = 300*pi + 200.
    Profile pac{{70, 30}, {{{50, 10}, UV{30, 30}}, {{70, 30}, {}}}};
    auto pacInside = clean({pac, circle(45, 35, 4)},
                           "concave major-arc contour with island inside is accepted");
    check(pacInside.regions.size() == 1, "island in the major segment is a hole of the concave region");
    expectRegion(pacInside.regions[0], 0, {1}, 300 * pi + 200 - 16 * pi,
                 "concave major-arc region removes the hole in its major segment");

    auto pacOutside = clean({pac, circle(64, 16, 1)},
                            "circle in the excluded minor segment is outside the concave region");
    check(pacOutside.regions.size() == 2, "circle outside the concave region becomes a separate region");
    expectRegion(pacOutside.regions[0], 0, {}, 300 * pi + 200,
                 "concave major-arc region keeps its full area");
    expectRegion(pacOutside.regions[1], 1, {}, pi,
                 "circle in the excluded minor segment is its own region");

    auto pacHole = clean({rect(0, 0, 100, 60), pac, circle(45, 35, 4)},
                         "concave major-arc hole in a rectangle with island is accepted");
    check(pacHole.regions.size() == 2, "concave arc hole and its island produce two regions");
    expectRegion(pacHole.regions[0], 0, {1}, 6000 - (300 * pi + 200),
                 "plate removes the full concave major-arc hole area");
    expectRegion(pacHole.regions[1], 2, {}, 16 * pi,
                 "island inside the concave arc hole is a separate region");

    const double ox = 1000000, oy = 1000000;
    Profile farArc{{ox - 20, oy}, {{{ox + 20, oy}, UV{ox, oy + 20}}, {{ox - 20, oy}, {}}}};
    auto farArcResult = clean({farArc, circle(ox, oy + 10, 5)},
                              "arc-bounded contour far from the origin is accepted");
    check(farArcResult.regions.size() == 1, "far-from-origin arc contour with hole produces one region");
    expectRegion(farArcResult.regions[0], 0, {1}, 200 * pi - 25 * pi,
                 "far-from-origin arc contour net area is 175*pi");

    auto mixedOuter = clean({circle(100, 0, 5), dHole},
                            "arc-bounded contour and circle far apart are two regions");
    check(mixedOuter.regions.size() == 2, "disjoint arc contour and circle produce two regions");
    expectRegion(mixedOuter.regions[0], 0, {}, 25 * pi, "disjoint circle region area is 25*pi");
    expectRegion(mixedOuter.regions[1], 1, {}, 200 * pi, "disjoint semicircular contour area is 200*pi");
}

void verifyOrderingAndStress() {
    Profile missing = rect(0, 0, 10, 10);
    missing.chain.pop_back();
    Profile bowtie = polyline({0, 0}, {{10, 10}, {0, 10}, {10, 0}, {0, 0}});
    expectIssue({missing, bowtie, circle(0, 0, 1), circle(0.5, 0, 1)},
                regions::IssueKind::Open, 0, 2, -1, -1,
                "validation issues take precedence over self-intersection and overlap");

    auto multi = regions::analyze({missing, Profile{{0, 0}, {}, 0.0}});
    check(multi.regions.empty() && multi.issues.size() == 2 &&
              multi.issues[0].kind == regions::IssueKind::Open && multi.issues[0].contour == 0 &&
              multi.issues[0].edge == 2 && multi.issues[1].kind == regions::IssueKind::Degenerate &&
              multi.issues[1].contour == 1 && multi.issues[1].edge == -1,
          "multiple validation issues are reported in contour order");

    auto far = clean({rect(1000000, 1000000, 1000080, 1000050), circle(1000040, 1000025, 5)},
                     "contours far from the origin are accepted");
    check(far.regions.size() == 1, "far-from-origin plate with hole produces one region");
    expectRegion(far.regions[0], 0, {1}, 4000 - 25 * pi,
                 "far-from-origin net area is still 4000-25*pi");

    const int sides = 1000;
    const double radius = 50;
    Profile ngon;
    ngon.start = {radius, 0};
    for (int i = 1; i < sides; ++i) {
        const double angle = 2 * pi * i / sides;
        ngon.chain.push_back({{radius * std::cos(angle), radius * std::sin(angle)}, std::nullopt, std::nullopt});
    }
    ngon.chain.push_back({ngon.start, std::nullopt, std::nullopt});
    auto ngonResult = clean({ngon, circle(0, 0, 20)}, "1000-edge polygon with circular hole is accepted");
    check(ngonResult.regions.size() == 1, "1000-edge polygon with hole produces one region");
    expectRegion(ngonResult.regions[0], 0, {1},
                 0.5 * sides * radius * radius * std::sin(2 * pi / sides) - 400 * pi,
                 "1000-edge polygon net area matches the analytic polygon area minus the hole");
}

} // namespace

void verifyRegions() {
    verifyEmptyAndSingleContours();
    verifyHolesAndRings();
    verifyMultipleOuterContours();
    verifyNestedIslands();
    verifyOpenContours();
    verifyDegenerateContours();
    verifySelfIntersections();
    verifyOverlaps();
    verifyArcs();
    verifyOrderingAndStress();
    std::cout << "PASS regions: all checks completed" << std::endl;
}
