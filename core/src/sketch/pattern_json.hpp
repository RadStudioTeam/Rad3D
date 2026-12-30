// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/sketch.hpp>
#include <rapidjson/document.h>
#include <stdexcept>

namespace rad3d::sketch_tools {
template<class Writer> void writePatterns(Writer& w,const Sketch& sketch) {
    if (sketch.patterns.empty()) return;
    w.Key("patterns"); w.StartArray();
    for (const auto& p:sketch.patterns) {
        w.StartObject();
        w.Key("id"); w.Int(p.id);
        w.Key("first"); w.Int(p.first);
        w.Key("sources"); w.StartArray();
        for (int index:p.sources) w.Int(index);
        w.EndArray();
        w.Key("circular"); w.Bool(p.circular);
        w.Key("total"); w.Bool(p.total);
        w.Key("total2"); w.Bool(p.total2);
        w.Key("count"); w.Int(p.count);
        w.Key("count2"); w.Int(p.count2);
        w.Key("u"); w.Double(p.point.u);
        w.Key("v"); w.Double(p.point.v);
        w.Key("u2"); w.Double(p.second.u);
        w.Key("v2"); w.Double(p.second.v);
        w.Key("angle"); w.Double(p.angle);
        w.EndObject();
    }
    w.EndArray();
}
inline void readPatterns(const rapidjson::Value& array,Sketch& sketch) {
    auto check=[](bool ok){if (!ok) throw std::invalid_argument("无效的阵列记录");};
    check(array.IsArray() && array.Size()<=1000);
    for (auto& obj:array.GetArray()) {
        check(obj.IsObject());
        auto get=[&](const char* key)->const rapidjson::Value& {
            check(obj.HasMember(key)); return obj[key];
        };
        auto integer=[&](const char* key){auto& v=get(key);check(v.IsInt());return v.GetInt();};
        auto flag=[&](const char* key){auto& v=get(key);check(v.IsBool());return v.GetBool();};
        auto number=[&](const char* key){auto& v=get(key);check(v.IsNumber());return v.GetDouble();};
        SketchPattern p;
        p.id=integer("id"); p.first=integer("first");
        p.count=integer("count"); p.count2=integer("count2");
        p.circular=flag("circular"); p.total=flag("total"); p.total2=flag("total2");
        p.point={number("u"),number("v")}; p.second={number("u2"),number("v2")};
        p.angle=number("angle");
        auto& sources=get("sources");
        check(sources.IsArray() && sources.Size()<=1000);
        for (auto& x:sources.GetArray()) {check(x.IsInt());p.sources.push_back(x.GetInt());}
        sketch.patterns.push_back(std::move(p));
    }
}
}
