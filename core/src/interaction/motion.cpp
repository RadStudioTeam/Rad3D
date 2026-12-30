// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/motion.h>

#include "sketch_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <utility>
#include <vector>

using namespace rad3d::interaction_detail;

namespace {

struct PickLess {
    bool operator()(const rad_pick& a, const rad_pick& b) const {
        if (a.kind != b.kind) return a.kind < b.kind;
        if (a.contour != b.contour) return a.contour < b.contour;
        return a.index < b.index;
    }
};

using PickSet = std::set<rad_pick, PickLess>;
using PickMap = std::map<rad_pick, rad_uv, PickLess>;

rad_pick vertexPick(uint32_t ci, uint32_t vi) { return {RAD_HIT_VERTEX, ci, vi}; }
rad_pick edgePick(uint32_t ci, uint32_t ei) { return {RAD_HIT_EDGE, ci, ei}; }
rad_pick circlePick(uint32_t ci) { return {RAD_HIT_CIRCLE, ci, 0}; }

bool sameUV(rad_uv a, rad_uv b) { return a.u == b.u && a.v == b.v; }
double distance(rad_uv a, rad_uv b) { return std::hypot(a.u - b.u, a.v - b.v); }

bool selected(const rad_pick* picks, uint32_t count, rad_pick pick) {
    for (uint32_t i = 0; i < count; ++i)
        if (samePick(picks[i], pick)) return true;
    return false;
}

PickSet linked(const PickSet& seeds, const std::vector<std::pair<rad_pick, rad_pick>>& pairs,
               const rad_pick* fixed) {
    std::map<rad_pick, std::vector<rad_pick>, PickLess> graph;
    for (const auto& pair : pairs) {
        graph[pair.first].push_back(pair.second);
        graph[pair.second].push_back(pair.first);
    }
    PickSet result = seeds;
    std::vector<rad_pick> queue(seeds.begin(), seeds.end());
    while (!queue.empty()) {
        const rad_pick current = queue.back();
        queue.pop_back();
        const auto found = graph.find(current);
        if (found == graph.end()) continue;
        for (const auto& next : found->second)
            if (result.insert(next).second) queue.push_back(next);
    }
    if (fixed && result.count(*fixed)) return {};
    return result;
}

struct SegmentRef {
    uint32_t contour, edge;
    rad_pick a, b;
};

struct Motion {
    PickSet xNodes, yNodes;
    PickMap nodes;
    std::vector<SegmentRef> movingEdges;
    std::vector<uint32_t> circles;
    std::vector<rad_uv> starts, targets;
    double gridStep = 0;
    bool hasHandlePoint = false;
    rad_uv handlePoint{};
    bool seeded = false;
};

bool buildMotion(const rad_motion_config& cfg, const rad_profile_view* profiles,
                 uint32_t profileCount, const rad_segment_view* segments,
                 uint32_t segmentCount, const rad_pick* selection, uint32_t selectionCount,
                 const rad_motion_constraint* constraints, uint32_t constraintCount,
                 Motion& motion) {
    (void)segmentCount;
    PickSet seeds;
    bool hasFixed = false;
    rad_pick fixed{};
    PickMap nodes;
    std::vector<std::pair<rad_uv, rad_pick>> shared;
    std::vector<std::pair<rad_pick, rad_pick>> both, xPairs, yPairs;
    std::vector<SegmentRef> allEdges;
    std::vector<uint32_t> centers;

    auto record = [&](const rad_pick& key, rad_uv point, bool circle) {
        nodes[key] = point;
        if (circle) return;
        for (const auto& entry : shared) {
            if (sameUV(entry.first, point)) {
                both.emplace_back(entry.second, key);
                return;
            }
        }
        shared.emplace_back(point, key);
    };

    if (cfg.has_handle) {
        const auto& handle = cfg.handle;
        const auto& profile = profiles[handle.contour];
        motion.hasHandlePoint = true;
        motion.handlePoint = cfg.handle_end
                                 ? segments[profile.first_segment + handle.index].end
                                 : segmentFrom(profile, segments, handle.index);
    }

    for (uint32_t ci = 0; ci < profileCount; ++ci) {
        const auto& p = profiles[ci];
        const bool circle = p.radius > 0;
        const bool closed = profileClosed(p, segments);
        const uint32_t count = vertexCount(p, segments);
        for (uint32_t vi = 0; vi < count; ++vi) {
            const rad_pick key = vertexPick(ci, vi);
            record(key, vertexAt(p, segments, vi), circle);
            if (!cfg.has_handle && selected(selection, selectionCount, key))
                seeds.insert(key);
        }
        if (circle) {
            centers.push_back(ci);
            if (!cfg.has_handle && selected(selection, selectionCount, circlePick(ci)))
                seeds.insert(vertexPick(ci, 0));
        }
        for (uint32_t edge = 0; edge < p.segment_count; ++edge) {
            const auto& segment = segments[p.first_segment + edge];
            const rad_pick pick = edgePick(ci, edge);
            const rad_pick a = (segment.flags & RAD_SEGMENT_RESTART) ? pick : vertexPick(ci, edge);
            if (segment.flags & RAD_SEGMENT_RESTART)
                record(a, segment.restart, false);
            const uint32_t endVertex = closed && edge + 1 == p.segment_count ? 0 : edge + 1;
            const rad_pick b = vertexPick(ci, endVertex);
            allEdges.push_back({ci, edge, a, b});
            if (cfg.has_handle && samePick(cfg.handle, pick)) {
                seeds.insert(cfg.handle_end ? b : a);
                fixed = cfg.handle_end ? a : b;
                hasFixed = true;
            } else if (!cfg.has_handle && selected(selection, selectionCount, pick)) {
                seeds.insert(a);
                seeds.insert(b);
            }
        }
    }

    for (uint32_t index = 0; index < constraintCount; ++index) {
        const auto& c = constraints[index];
        if (c.kind == RAD_MOTION_COINCIDENT) {
            both.emplace_back(vertexPick(c.contour, c.vertex),
                              vertexPick(c.contour_b, c.vertex_b));
        } else if (c.kind == RAD_MOTION_HORIZONTAL || c.kind == RAD_MOTION_VERTICAL) {
            const auto& p = profiles[c.contour];
            const bool closed = profileClosed(p, segments);
            const uint32_t next =
                closed && c.edge + 1 == p.segment_count ? 0 : c.edge + 1;
            const auto pair = std::make_pair(vertexPick(c.contour, c.edge),
                                             vertexPick(c.contour, next));
            if (c.kind == RAD_MOTION_HORIZONTAL)
                yPairs.push_back(pair);
            else
                xPairs.push_back(pair);
        }
    }

    auto bothPlus = both;
    bothPlus.insert(bothPlus.end(), xPairs.begin(), xPairs.end());
    motion.xNodes = linked(seeds, bothPlus, hasFixed ? &fixed : nullptr);
    bothPlus = both;
    bothPlus.insert(bothPlus.end(), yPairs.begin(), yPairs.end());
    motion.yNodes = linked(seeds, bothPlus, hasFixed ? &fixed : nullptr);

    PickSet moving = motion.xNodes;
    moving.insert(motion.yNodes.begin(), motion.yNodes.end());
    motion.nodes = std::move(nodes);
    for (const auto& edge : allEdges) {
        if (moving.count(edge.a) || moving.count(edge.b))
            motion.movingEdges.push_back(edge);
    }
    for (uint32_t ci : centers) {
        if (moving.count(vertexPick(ci, 0))) motion.circles.push_back(ci);
    }
    for (const auto& seed : seeds) {
        // Centers snap like vertices but never propagate motion by coincidence.
        const auto found = motion.nodes.find(seed);
        if (found != motion.nodes.end()) motion.starts.push_back(found->second);
    }
    if (cfg.snap) {
        for (const auto& entry : shared) {
            if (!moving.count(entry.second)) motion.targets.push_back(entry.first);
        }
        for (uint32_t ci : centers) {
            if (!moving.count(vertexPick(ci, 0))) motion.targets.push_back(profiles[ci].start);
        }
        if (!motion.circles.empty()) motion.targets.push_back({0, 0});
    }
    motion.seeded = !seeds.empty();
    return motion.seeded;
}

bool updateImpl(const Motion& motion, const rad_motion_config& cfg,
                const rad_profile_view* profiles, uint32_t profileCount,
                const rad_segment_view* segments, uint32_t segmentCount, rad_uv origin,
                rad_uv tip, double tolerance, bool usePrevious, rad_uv previousSource,
                rad_uv previousTarget, int depth, rad_profile_view* outputProfiles,
                rad_segment_view* outputSegments, rad_motion_frame& frame) {
    (void)profileCount;
    (void)segmentCount;
    const rad_uv anchor = motion.hasHandlePoint ? motion.handlePoint : origin;
    double du = motion.xNodes.empty() ? 0 : tip.u - anchor.u;
    double dv = motion.yNodes.empty() ? 0 : tip.v - anchor.v;
    bool hasSnap = false;
    rad_uv snapSource{}, snapTarget{};
    double limit = tolerance;
    auto candidate = [&](rad_uv a, rad_uv b) {
        if (motion.xNodes.empty() && std::abs(b.u - a.u) > 1e-8) return;
        if (motion.yNodes.empty() && std::abs(b.v - a.v) > 1e-8) return;
        const double dist = std::hypot(b.u - a.u - du, b.v - a.v - dv);
        if (!(dist < limit)) return;
        limit = dist;
        hasSnap = true;
        snapSource = a;
        snapTarget = b;
    };
    const double grid = motion.gridStep;
    const bool previousGrid = grid > 0 && usePrevious &&
        std::none_of(motion.targets.begin(), motion.targets.end(),
                     [&](rad_uv p) { return sameUV(p, previousTarget); });
    if (cfg.snap && usePrevious && !previousGrid) {
        limit = tolerance * 1.45;
        candidate(previousSource, previousTarget);
        limit = tolerance;
    }
    if (!hasSnap && tolerance > 0) {
        for (const auto& a : motion.starts) {
            for (const auto& b : motion.targets) {
                if (std::abs(b.u - a.u - du) < limit) candidate(a, b);
            }
        }
    }
    if (!hasSnap && grid > 0 && tolerance > 0 && motion.starts.size() == 1) {
        // Grid magnets must leave free space between adjacent intersections.
        const auto a = motion.starts.front();
        limit = std::min(tolerance * 0.55, grid * 0.30);
        if (previousGrid) {
            limit *= 1.45;
            candidate(a, previousTarget);
            limit /= 1.45;
        }
        if (!hasSnap)
            candidate(a, {std::round((a.u + du) / grid) * grid,
                          std::round((a.v + dv) / grid) * grid});
    }
    auto moved = [&](rad_uv point, const rad_pick& key) {
        if (hasSnap && sameUV(point, snapSource)) return snapTarget;
        return rad_uv{point.u + (motion.xNodes.count(key) ? du : 0),
                      point.v + (motion.yNodes.count(key) ? dv : 0)};
    };
    if (hasSnap) {
        du = snapTarget.u - snapSource.u;
        dv = snapTarget.v - snapSource.v;
        for (const auto& edge : motion.movingEdges) {
            const auto& profile = profiles[edge.contour];
            const auto& segment = segments[profile.first_segment + edge.edge];
            const rad_uv first = moved(segmentFrom(profile, segments, edge.edge), edge.a);
            const rad_uv last = moved(segment.end, edge.b);
            if (distance(first, last) < 1e-7 && depth < 2)
                return updateImpl(motion, cfg, profiles, profileCount, segments, segmentCount,
                                  origin, tip, 0, false, {}, {}, depth + 1, outputProfiles,
                                  outputSegments, frame);
        }
    }
    for (uint32_t i = 0; i < profileCount; ++i) outputProfiles[i] = profiles[i];
    for (uint32_t i = 0; i < segmentCount; ++i) outputSegments[i] = segments[i];
    for (uint32_t ci : motion.circles) {
        const rad_pick key = vertexPick(ci, 0);
        outputProfiles[ci].start = moved(profiles[ci].start, key);
    }
    // Standalone points have one seeded vertex (index 0) and no edges/circle
    // entry, so write their moved start position back explicitly.
    for (uint32_t ci = 0; ci < profileCount; ++ci) {
        const auto& p = profiles[ci];
        if (p.segment_count != 0 || p.radius != 0 ||
            p.ellipse_x != 0 || p.ellipse_y != 0 || p.ellipse_angle != 0) continue;
        const rad_pick key = vertexPick(ci, 0);
        if (!motion.xNodes.count(key) && !motion.yNodes.count(key)) continue;
        outputProfiles[ci].start = moved(p.start, key);
    }
    for (const auto& edge : motion.movingEdges) {
        const auto& p = profiles[edge.contour];
        const uint32_t absolute = p.first_segment + edge.edge;
        const auto& segment = segments[absolute];
        const rad_uv old = segmentFrom(p, segments, edge.edge);
        const rad_uv last = segment.end;
        const rad_uv first = moved(old, edge.a);
        const rad_uv end = moved(last, edge.b);
        if (distance(first, end) <= 1e-7) return false;
        if (edge.edge == 0) outputProfiles[edge.contour].start = first;
        if (segment.flags & RAD_SEGMENT_RESTART) outputSegments[absolute].restart = first;
        outputSegments[absolute].end = end;
        if (segment.flags & RAD_SEGMENT_ARC) {
            const double x = last.u - old.u, y = last.v - old.v;
            const double dx = end.u - first.u, dy = end.v - first.v;
            const double den = x * x + y * y;
            if (!(den > 1e-14)) return false;
            const double c = (dx * x + dy * y) / den;
            const double s = (dy * x - dx * y) / den;
            const rad_uv mid = segment.through;
            outputSegments[absolute].through = {
                first.u + c * (mid.u - old.u) - s * (mid.v - old.v),
                first.v + s * (mid.u - old.u) + c * (mid.v - old.v)};
        }
    }
    frame.snapped = hasSnap ? 1 : 0;
    frame.reserved = 0;
    frame.source = hasSnap ? snapSource : rad_uv{};
    frame.target = hasSnap ? snapTarget : rad_uv{};
    return true;
}

bool validate(const rad_motion_config& cfg, const rad_profile_view* profiles,
              uint32_t profileCount, const rad_segment_view* segments, uint32_t segmentCount,
              const rad_pick* selection, uint32_t selectionCount,
              const rad_motion_constraint* constraints, uint32_t constraintCount,
              const rad_profile_view* outProfiles, const rad_segment_view* outSegments) {
    if (!std::isfinite(cfg.origin.u) || !std::isfinite(cfg.origin.v) ||
        !std::isfinite(cfg.tip.u) || !std::isfinite(cfg.tip.v) ||
        !std::isfinite(cfg.tolerance) || !(cfg.tolerance >= 0) ||
        !validGeometry(profiles, profileCount, segments, segmentCount))
        return false;
    if ((profileCount > 0 && !outProfiles) || (segmentCount > 0 && !outSegments)) return false;
    if (cfg.has_previous_snap &&
        (!std::isfinite(cfg.previous_source.u) || !std::isfinite(cfg.previous_source.v) ||
         !std::isfinite(cfg.previous_target.u) || !std::isfinite(cfg.previous_target.v)))
        return false;
    if (selectionCount > 0 && !selection) return false;
    if (constraintCount > 0 && !constraints) return false;
    auto validVertex = [&](uint32_t ci, uint32_t vi) {
        return ci < profileCount && vi < vertexCount(profiles[ci], segments);
    };
    auto validEdge = [&](uint32_t ci, uint32_t ei) {
        return ci < profileCount && ei < profiles[ci].segment_count;
    };
    for (uint32_t i = 0; i < selectionCount; ++i) {
        const auto& pick = selection[i];
        if (pick.kind == RAD_HIT_VERTEX && !validVertex(pick.contour, pick.index)) return false;
        if (pick.kind == RAD_HIT_EDGE && !validEdge(pick.contour, pick.index)) return false;
        if (pick.kind == RAD_HIT_CIRCLE &&
            !(pick.contour < profileCount && profiles[pick.contour].radius > 0 && pick.index == 0))
            return false;
        if (pick.kind < RAD_HIT_VERTEX || pick.kind > RAD_HIT_CIRCLE) return false;
    }
    if (cfg.has_handle) {
        if (cfg.handle.kind != RAD_HIT_EDGE || !validEdge(cfg.handle.contour, cfg.handle.index))
            return false;
    }
    for (uint32_t i = 0; i < constraintCount; ++i) {
        const auto& c = constraints[i];
        if (c.kind == RAD_MOTION_COINCIDENT) {
            if (!validVertex(c.contour, c.vertex) || !validVertex(c.contour_b, c.vertex_b))
                return false;
        } else if (c.kind == RAD_MOTION_HORIZONTAL || c.kind == RAD_MOTION_VERTICAL) {
            if (c.contour >= profileCount) return false;
            const auto& p = profiles[c.contour];
            if (p.radius > 0 || c.edge >= p.segment_count) return false;
        }
    }
    return true;
}

} // namespace

extern "C" int rad_motion_update_v1(const rad_motion_config* config,
                                    const rad_profile_view* profiles, uint32_t profile_count,
                                    const rad_segment_view* segments, uint32_t segment_count,
                                    const rad_pick* selection, uint32_t selection_count,
                                    const rad_motion_constraint* constraints,
                                    uint32_t constraint_count, rad_profile_view* out_profiles,
                                    rad_segment_view* out_segments, rad_motion_frame* frame) {
    try {
        return rad_motion_update_v2(config, 0, profiles, profile_count, segments, segment_count,
                                    selection, selection_count, constraints, constraint_count,
                                    out_profiles, out_segments, frame);
    } catch (...) {
        return -1;
    }
}

extern "C" int rad_motion_update_v2(const rad_motion_config* config, double grid_step,
                                    const rad_profile_view* profiles, uint32_t profile_count,
                                    const rad_segment_view* segments, uint32_t segment_count,
                                    const rad_pick* selection, uint32_t selection_count,
                                    const rad_motion_constraint* constraints,
                                    uint32_t constraint_count, rad_profile_view* out_profiles,
                                    rad_segment_view* out_segments, rad_motion_frame* frame) {
    try {
        if (!std::isfinite(grid_step) || grid_step < 0) return -1;
        if (!config || config->size != sizeof(rad_motion_config) || !frame ||
            !validate(*config, profiles, profile_count, segments, segment_count, selection,
                      selection_count, constraints, constraint_count, out_profiles, out_segments))
            return -1;
        Motion motion;
        if (!buildMotion(*config, profiles, profile_count, segments, segment_count, selection,
                         selection_count, constraints, constraint_count, motion))
            return 0;
        if (config->snap && selection_count == 1 && selection[0].kind == RAD_HIT_CIRCLE)
            motion.gridStep = grid_step;
        // Build the candidate preview in local buffers first. The caller's
        // arrays and frame are written only after every branch succeeded, so a
        // failed allocation or a nested retry can never leave partial output.
        std::vector<rad_profile_view> stagedProfiles;
        std::vector<rad_segment_view> stagedSegments;
        if (profile_count > 0) stagedProfiles.assign(profiles, profiles + profile_count);
        if (segment_count > 0) stagedSegments.assign(segments, segments + segment_count);
        rad_motion_frame result{};
        const bool ok = updateImpl(
            motion, *config, profiles, profile_count, segments, segment_count, config->origin,
            config->tip, config->tolerance, config->has_previous_snap != 0,
            config->previous_source, config->previous_target, 0,
            stagedProfiles.empty() ? nullptr : stagedProfiles.data(),
            stagedSegments.empty() ? nullptr : stagedSegments.data(), result);
        if (!ok) return 0;
        for (uint32_t i = 0; i < profile_count; ++i) out_profiles[i] = stagedProfiles[i];
        for (uint32_t i = 0; i < segment_count; ++i) out_segments[i] = stagedSegments[i];
        *frame = result;
        return 1;
    } catch (...) {
        return -1;
    }
}

extern "C" int rad_tool_frame_v1(const rad_profile_view* p, const rad_segment_view* segments,
                                   uint32_t count, uint32_t edge, rad_tool_frame* out) {
    try {
        if (!out || !validGeometry(p,1,segments,count)) return 0;
        if (p->radius>0) {
            if (edge || p->segment_count) return 0;
            *out={{p->start.u+p->radius,p->start.v},{1,0},90,0};
            return 1;
        }
        if (edge>=p->segment_count) return 0;
        const auto a=segmentFrom(*p,segments,edge);
        const auto& s=segments[p->first_segment+edge];
        const auto b=s.end;
        const double length=std::hypot(b.u-a.u,b.v-a.v);
        if (!(length>1e-9)) return 0;
        double angle=std::atan2(b.v-a.v,b.u-a.u);
        rad_uv mid{(a.u+b.u)/2,(a.v+b.v)/2};
        const bool curved=s.flags & RAD_SEGMENT_ARC;
        if (curved) {
            ArcGeometry arc;
            if (!arcGeometry(*p,segments,edge,arc)) return 0;
            const double phi=arc.startAngle+arc.sweep/2;
            mid={arc.center.u+arc.radius*std::cos(phi),arc.center.v+arc.radius*std::sin(phi)};
            angle=phi+std::copysign(kPi/2,arc.sweep);
        }
        // Single segments use left normals. OCCT open wires use the right side,
        // closed wires offset outward regardless of winding. Include circular caps.
        double side=p->segment_count==1 ? 1 : -1;
        if (profileClosed(*p,segments)) {
            double area2=0;
            for (uint32_t i=0;i<p->segment_count;++i) {
                const auto from=segmentFrom(*p,segments,i);
                const auto& part=segments[p->first_segment+i];
                area2+=(from.u-p->start.u)*(part.end.v-p->start.v)
                      -(from.v-p->start.v)*(part.end.u-p->start.u);
                if (part.flags & RAD_SEGMENT_ARC) {
                    ArcGeometry arc;
                    if (!arcGeometry(*p,segments,i,arc)) return 0;
                    area2+=arc.radius*arc.radius*(arc.sweep-std::sin(arc.sweep));
                }
            }
            if (area2==0) return 0;
            side=area2>0 ? -1 : 1;
        }
        if (!finite(mid) || !std::isfinite(angle)) return 0;
        *out={mid,{-side*std::sin(angle),side*std::cos(angle)},angle*180/kPi,curved?0u:1u};
        return 1;
    } catch (...) {
        return 0;
    }
}
