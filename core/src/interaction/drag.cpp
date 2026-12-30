// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/interaction.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <vector>

namespace {
using Point = rad_uv;
double distance(Point a, Point b) { return std::hypot(a.u-b.u, a.v-b.v); }
bool valid(Point p) { return std::isfinite(p.u) && std::isfinite(p.v); }
double edgeDistance(Point p, Point a, Point b) {
    const double x = b.u-a.u, y = b.v-a.v;
    const double t = std::clamp(((p.u-a.u)*x+(p.v-a.v)*y)/(x*x+y*y),0.,1.);
    return distance(p,{a.u+t*x,a.v+t*y});
}
constexpr double tap = 4, handle = 13, line = 14, enter = 11, leave = enter*1.45;
constexpr double minimum = 1e-7;
}

struct rad_drag {
    rad_drag_config view;
    uint64_t pointer, time;
    Point origin, anchor;
    uint32_t intent = 0;
    std::vector<Point> base, last, scratch, targets, anchors;
    std::vector<rad_edge> edges;
    std::vector<unsigned> axes;
    bool preview = false, done = false, snapped = false;
    Point source{}, target{};

    Point uv(const rad_input& e) const {
        const double x = (e.x-view.origin_x)/view.scale, y = (e.y-view.origin_y)/view.scale;
        const double c = std::cos(view.rotation), s = std::sin(view.rotation);
        return {c*x+s*y,s*x-c*y};
    }

    bool prepare(const rad_input& down) {
        pointer = down.pointer_id;
        time = down.time_us;
        origin = uv(down);
        if (!valid(origin)) return false;
        const auto chosen = edges[view.selected];
        if (chosen.link == 3) return false;
        const auto a = base[chosen.a], b = base[chosen.b];
        const double da = distance(origin,a), db = distance(origin,b);
        const bool endpoint = std::min(da,db) <= std::min(handle/view.scale,0.34*distance(a,b));
        if (!endpoint) {
            double best = line/view.scale;
            size_t hit = edges.size();
            for (size_t i=0; i<edges.size(); ++i) {
                const auto& e = edges[i];
                if (e.link == 3) continue;
                const double d = edgeDistance(origin,base[e.a],base[e.b]);
                if (d < best || (hit == edges.size() && d == best)) { best=d; hit=i; }
            }
            if (hit != view.selected) return false;
        }
        intent = endpoint ? RAD_ENDPOINT : RAD_TRANSLATE;
        const auto first = db<da ? chosen.b : chosen.a;
        const auto fixed = db<da ? chosen.a : chosen.b;
        anchor = endpoint ? base[first] : origin;
        anchors.push_back(base[first]);
        if (!endpoint) anchors.push_back(base[fixed]);

        // A graph per axis keeps H/V and coincident joints intact. Build once,
        // never mutate the source geometry and never accumulate pointer deltas.
        std::map<std::pair<double,double>,uint32_t> ids;
        for (uint32_t i=0; i<base.size(); ++i) {
            auto [it,inserted] = ids.emplace(std::make_pair(base[i].u,base[i].v),i);
            if (!inserted) edges.push_back({it->second,i,3});
        }
        axes.resize(base.size());
        for (unsigned bit : {1u,2u}) {
            std::vector<std::vector<uint32_t>> graph(base.size());
            for (auto e : edges) if (e.link & bit) {
                graph[e.a].push_back(e.b);
                graph[e.b].push_back(e.a);
            }
            std::vector<uint32_t> queue{first};
            if (!endpoint) queue.push_back(fixed);
            for (auto i : queue) axes[i] |= bit;
            for (size_t j=0; j<queue.size(); ++j) {
                for (auto i : graph[queue[j]]) if (!(axes[i]&bit)) {
                    axes[i] |= bit;
                    queue.push_back(i);
                }
            }
            if (endpoint && (axes[fixed]&bit)) for (auto i : queue) axes[i] &= ~bit;
        }
        if (view.snap) for (size_t i=0; i<base.size(); ++i)
            if (!axes[i]) targets.push_back(base[i]);
        last = scratch = base;
        return true;
    }

    bool project(Point delta, bool lock, Point from, Point to) {
        for (size_t i=0; i<base.size(); ++i) {
            const auto p = base[i];
            scratch[i] = lock && p.u==from.u && p.v==from.v ? to :
                Point{p.u+((axes[i]&1) ? delta.u : 0), p.v+((axes[i]&2) ? delta.v : 0)};
            if (!valid(scratch[i])) return false;
        }
        for (auto e : edges) if (e.link!=3 && distance(scratch[e.a],scratch[e.b])<=minimum) return false;
        last.swap(scratch);
        snapped=lock; source=from; target=to; preview=true;
        return true;
    }

    void update(Point tip) {
        const auto edge = edges[view.selected];
        const auto allowed = axes[edge.a] | axes[edge.b];
        const Point delta{(allowed&1) ? tip.u-anchor.u : 0, (allowed&2) ? tip.v-anchor.v : 0};
        Point from{}, to{};
        bool found=false;
        double limit = (snapped ? leave : enter)/view.scale;
        auto consider = [&](Point a, Point b) {
            if (!(allowed&1) && std::abs(a.u-b.u)>1e-8) return;
            if (!(allowed&2) && std::abs(a.v-b.v)>1e-8) return;
            const double d = std::hypot(b.u-a.u-delta.u,b.v-a.v-delta.v);
            if (d < limit) { limit=d; from=a; to=b; found=true; }
        };
        if (snapped) consider(source,target);
        if (!found) {
            limit = enter/view.scale;
            for (auto a : anchors) for (auto b : targets) consider(a,b);
        }
        if (found && project({to.u-from.u,to.v-from.v},true,from,to)) return;
        project(delta,false,{},{});
    }

    uint32_t feed(const rad_input& e) {
        if (e.pointer_id!=pointer || e.device!=RAD_PEN) return preview ? RAD_PREVIEW : RAD_WAIT;
        if (e.phase==RAD_CANCEL || e.time_us<time || (e.phase!=RAD_MOVE && e.phase!=RAD_UP)) return RAD_ABORT;
        time=e.time_us;
        const auto p = uv(e);
        if (!valid(p)) return RAD_ABORT;
        if (e.phase==RAD_MOVE || !preview) {
            if (!preview && distance(p,origin)*view.scale<tap) return e.phase==RAD_UP ? RAD_TAP : RAD_WAIT;
            update(p);
        }
        if (e.phase==RAD_MOVE) return preview ? RAD_PREVIEW : RAD_WAIT;
        if (!preview) return RAD_ABORT;
        for (size_t i=0; i<base.size(); ++i)
            if (distance(base[i],last[i])>1e-12) return RAD_COMMIT;
        return RAD_UNCHANGED;
    }
};

extern "C" rad_drag* rad_drag_begin_v1(const rad_drag_config* cfg,const rad_uv* points,
        uint32_t n,const rad_edge* edges,uint32_t m,const rad_input* down) {
    if (!cfg || cfg->size!=sizeof(*cfg) || !points || !n || !edges || cfg->selected>=m ||
        !down || down->device!=RAD_PEN || down->phase!=RAD_DOWN ||
        !std::isfinite(cfg->scale) || cfg->scale<=0) return nullptr;
    try {
        for (uint32_t i=0;i<n;++i) if (!valid(points[i])) return nullptr;
        for (uint32_t i=0;i<m;++i) {
            auto e=edges[i];
            if (e.a>=n || e.b>=n || e.link>3 ||
                (e.link!=3 && distance(points[e.a],points[e.b])<=minimum)) return nullptr;
        }
        auto drag=std::make_unique<rad_drag>();
        drag->view=*cfg;
        drag->base.assign(points,points+n);
        drag->edges.assign(edges,edges+m);
        return drag->prepare(*down) ? drag.release() : nullptr;
    } catch (...) { return nullptr; }
}

extern "C" int rad_drag_feed_v1(rad_drag* d,uint64_t revision,const rad_input* events,
        uint32_t count,rad_drag_frame* out) {
    if (!d || d->done || !events || !count || !out) return 0;
    try {
        rad_drag_frame frame{};
        frame.intent=d->intent;
        bool finished=false;
        for (uint32_t i=0;i<count;++i) {
            frame.status=revision==d->view.revision ? d->feed(events[i]) : uint32_t(RAD_ABORT);
            if (frame.status!=RAD_WAIT && frame.status!=RAD_PREVIEW) { finished=true; break; }
        }
        if (frame.status==RAD_PREVIEW || frame.status==RAD_COMMIT) {
            frame.points=d->last.data();
            frame.snapped=d->snapped;
            frame.source=d->source;
            frame.target=d->target;
        }
        // Commit the terminal state and the caller's frame together only after
        // every measured event succeeded; an exception leaves *out untouched.
        if (finished) d->done=true;
        *out=frame;
        return 1;
    } catch (...) {
        return 0;
    }
}
extern "C" void rad_drag_destroy_v1(rad_drag* drag) {
    try { delete drag; } catch (...) {}
}
