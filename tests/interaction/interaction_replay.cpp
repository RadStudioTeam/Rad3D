// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/interaction.h>
#include <rapidjson/document.h>
#include <cmath>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Value = rapidjson::Value;
using Handle = std::unique_ptr<rad_drag,decltype(&rad_drag_destroy_v1)>;
void require(bool ok, const char* msg) { if (!ok) throw std::runtime_error(msg); }
const Value& field(const Value& v, const char* key) {
    require(v.IsObject() && v.HasMember(key),key);
    return v[key];
}
double number(const Value& v) { require(v.IsNumber(),"number"); return v.GetDouble(); }
rad_uv point(const Value& v) {
    require(v.IsArray() && v.Size()==2,"point");
    return {number(v[0]),number(v[1])};
}
bool same(rad_uv a, rad_uv b) { return std::hypot(a.u-b.u,a.v-b.v)<1e-6; }
std::string text(const Value& v) { require(v.IsString(),"string"); return v.GetString(); }

struct Scene {
    rad_drag_config cfg{sizeof(rad_drag_config),0,1,7,100,300,5,0};
    std::vector<rad_uv> points;
    std::vector<rad_edge> edges;
    Handle begin(rad_input input) const {
        return {rad_drag_begin_v1(&cfg,points.data(),uint32_t(points.size()),edges.data(),
                                  uint32_t(edges.size()),&input),rad_drag_destroy_v1};
    }
};
std::vector<rad_input> samples(const Value& test) {
    std::vector<rad_input> result;
    auto& events = field(test,"events");
    require(events.IsArray() && events.Size()>=2,"events");
    for (const auto& v : events.GetArray()) {
        require(v.IsArray() && v.Size()==6 && v[0].IsUint64() && v[1].IsUint64(),"event");
        auto device=text(v[2]), phase=text(v[3]);
        require(device=="pen" || device=="finger","device");
        uint32_t kind=phase=="down"? RAD_DOWN : phase=="move"? RAD_MOVE :
                      phase=="up"? RAD_UP : phase=="cancel"? RAD_CANCEL : 0;
        require(kind!=0,"phase");
        result.push_back({v[0].GetUint64(),v[1].GetUint64(),uint32_t(device=="pen"?RAD_PEN:RAD_FINGER),
                          kind,number(v[4]),number(v[5])});
    }
    return result;
}

void replay(const Scene& scene,const Value& test,size_t firstCount) {
    auto events=samples(test);
    auto drag=scene.begin(events.front());
    require(bool(drag),"miss");
    const auto& expect=field(test,"expect");
    const auto& snap=field(expect,"previewSnapUV");
    const auto& points=field(expect,"committedProfile0");
    require(points.IsArray() && points.Size()==firstCount,"profile size");
    std::vector<rad_uv> final;
    uint32_t status=0;
    for (int pass=0;pass<2;++pass) {
        if (pass) drag=scene.begin(events.front());
        auto current=scene.points;
        rad_drag_frame frame{};
        const auto step=pass ? events.size()-1 : size_t(1);
        for (size_t i=1;i<events.size();i+=step) {
            require(rad_drag_feed_v1(drag.get(),scene.cfg.revision,&events[i],uint32_t(step),&frame),"feed");
            if (!pass && i+2==events.size()) {
                require(bool(frame.snapped)==!snap.IsNull(),"snap state");
                if (frame.snapped) require(same(frame.target,point(snap)),"snap target");
            }
        }
        require(text(field(expect,"intent"))==(frame.intent==RAD_ENDPOINT?"moveEndpoint":"translate"),"intent");
        require((frame.status==RAD_COMMIT?1:0)==number(field(expect,"undoDelta")),"commit count");
        if (events.back().phase==RAD_CANCEL) require(frame.status==RAD_ABORT,"cancel");
        if (frame.status==RAD_COMMIT) current.assign(frame.points,frame.points+current.size());
        if (!pass) { status=frame.status; final=current; }
        require(frame.status==status,"batch status");
        for (size_t i=0;i<current.size();++i) {
            auto expected=i<firstCount ? point(points[rapidjson::SizeType(i)]) : scene.points[i];
            require(same(current[i],expected) && same(current[i],final[i]),"geometry or batching");
        }
        require(!rad_drag_feed_v1(drag.get(),scene.cfg.revision,&events.back(),1,&frame),"duplicate up");
    }
}

void boundaries() {
    Scene s;
    s.points={{0,0},{20,0},{20,20},{25,12}};
    s.edges={{0,1,2},{1,2,1}};
    rad_input down{10,1,RAD_PEN,RAD_DOWN,200,300}, move{11,1,RAD_PEN,RAD_MOVE,227,240};
    auto drag=s.begin(down);
    rad_drag_frame out{};
    auto feed=[&](rad_input e,uint64_t rev=7) {
        require(rad_drag_feed_v1(drag.get(),rev,&e,1,&out),"boundary feed");
        return out.status;
    };
    auto foreign=move;
    foreign.pointer_id=2;
    require(feed(foreign)==RAD_WAIT,"second pointer");
    foreign.device=RAD_FINGER;
    require(!s.begin(foreign),"finger capture");
    require(feed(move)==RAD_PREVIEW && !out.snapped && same(out.points[1],{25.4,0}) &&
            same(out.points[2],{25.4,20}),"H/V propagation");
    require(feed(move,8)==RAD_ABORT && !out.points,"stale revision");
    s.edges={{0,1,0},{1,2,0}};
    s.cfg.snap=0;
    drag=s.begin(down);
    require(feed(move)==RAD_PREVIEW && !out.snapped && same(out.points[1],{25.4,12}),"snap off");
    move.time_us=5;
    require(feed(move)==RAD_ABORT,"time reversal");
    s.cfg.rotation=std::acos(-1.)/2;
    down.x=100; down.y=400;
    drag=s.begin(down);
    require(feed({11,1,RAD_PEN,RAD_MOVE,160,425})==RAD_PREVIEW && same(out.points[1],{25,12}),"rotation");

    // Equal coordinates and explicit coincident links move together. The
    // far endpoint of an attached edge stays put unless it is in the moving set.
    Scene equal;
    equal.cfg.snap=0;
    equal.points={{0,0},{20,0},{20,20},{20,0},{40,0}};
    equal.edges={{0,1,0},{1,2,0},{3,4,0}};
    rad_input eqDown{10,1,RAD_PEN,RAD_DOWN,200,300};
    drag=equal.begin(eqDown);
    rad_drag_frame equalOut{};
    rad_input equalMove{11,1,RAD_PEN,RAD_MOVE,225,290};
    require(rad_drag_feed_v1(drag.get(),7,&equalMove,1,&equalOut)==1 &&
            equalOut.status==RAD_PREVIEW,"equal preview");
    require(same(equalOut.points[1],{25,2}) && same(equalOut.points[3],{25,2}) &&
            same(equalOut.points[2],{20,20}) && same(equalOut.points[4],{40,0}),
            "equal vertices move once");

    equal.points={{0,0},{20,0},{20,20},{25,12}};
    equal.edges={{0,1,0},{1,2,0},{1,3,3}};
    drag=equal.begin(eqDown);
    require(rad_drag_feed_v1(drag.get(),7,&equalMove,1,&equalOut)==1 &&
            equalOut.status==RAD_PREVIEW && equalOut.snapped==0 &&
            same(equalOut.points[1],{25,2}) && same(equalOut.points[3],{30,14}),
            "coincident link");

    Scene tapScene;
    tapScene.points={{0,0},{20,0}};
    tapScene.edges={{0,1,0}};
    drag=tapScene.begin(eqDown);
    rad_drag_frame tapOut{};
    rad_input tiny{11,1,RAD_PEN,RAD_MOVE,201,302};
    require(rad_drag_feed_v1(drag.get(),7,&tiny,1,&tapOut)==1 &&
            tapOut.status==RAD_WAIT && !tapOut.points,"tap wait");
    tiny.phase=RAD_UP;
    tiny.time_us=12;
    require(rad_drag_feed_v1(drag.get(),7,&tiny,1,&tapOut)==1 &&
            tapOut.status==RAD_TAP && !tapOut.points,"tap status");
    require(!rad_drag_feed_v1(drag.get(),7,&tiny,1,&tapOut),"tap finished");

    Scene invalid;
    invalid.points={{0,0},{0,0}};
    invalid.edges={{0,1,0}};
    require(!invalid.begin(eqDown),"zero-length edge");
    rad_input bad=eqDown;
    bad.phase=RAD_MOVE;
    require(!s.begin(bad),"move cannot begin");
    bad=eqDown;
    bad.x=NAN;
    require(!s.begin(bad),"nonfinite input");
    require(rad_drag_feed_v1(nullptr,7,&tiny,1,&tapOut)==0,"null handle");
    require(rad_drag_feed_v1(drag.get(),7,&tiny,0,&tapOut)==0,"empty batch");
    s.cfg.size=0;
    require(!s.begin(down),"bad ABI");
}
}

int main(int argc,char** argv) try {
    require(argc==2,"usage: rad3d_replay sketch-drag-v1.json");
    std::ifstream file(argv[1]);
    std::string data((std::istreambuf_iterator<char>(file)),{});
    rapidjson::Document doc;
    doc.Parse(data.data(),data.size());
    require(!doc.HasParseError() && text(field(doc,"format"))=="rad3d.interaction.example.v1","format");
    Scene s;
    const auto& view=field(doc,"transform");
    auto origin=point(field(view,"originInView"));
    s.cfg.origin_x=origin.u; s.cfg.origin_y=origin.v;
    s.cfg.scale=number(field(view,"unitsPerMm"));
    s.cfg.rotation=number(field(view,"rotationRad"));
    const auto& initial=field(doc,"initial");
    require(field(initial,"revision").IsUint64() && field(initial,"snap").IsBool(),"snapshot");
    s.cfg.revision=initial["revision"].GetUint64();
    s.cfg.snap=initial["snap"].GetBool();
    const auto& selected=field(initial,"selectedEdges");
    require(selected.IsArray() && selected.Size()==1 && same(point(selected[0]),{0,0}),"fixture selection");
    const auto& profiles=field(initial,"profiles");
    require(profiles.IsArray() && !profiles.Empty(),"profiles");
    for (const auto& p : profiles.GetArray()) {
        require(p.IsArray() && p.Size()>=2,"polyline");
        uint32_t first=uint32_t(s.points.size());
        for (auto& v : p.GetArray()) {
            uint32_t i=uint32_t(s.points.size());
            s.points.push_back(point(v));
            if (i>first) s.edges.push_back({i-1,i,0});
        }
    }
    auto& cases=field(doc,"cases");
    require(cases.IsArray() && !cases.Empty(),"cases");
    for (const auto& test : cases.GetArray()) {
        std::cout << text(field(test,"name")) << " " << std::flush;
        replay(s,test,profiles[0].Size());
        std::cout << "PASS\n";
    }
    boundaries();
    std::cout << "PASS boundary cases\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "FAIL " << e.what() << '\n';
    return 1;
}
