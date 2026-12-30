// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/document.hpp>
#include <rad3d/files.hpp>
#include <rad3d/projects.hpp>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

using namespace rad3d;

namespace {
void check(bool ok,const char* what) {
    if (!ok) throw std::runtime_error(what);
    std::cout<<"PASS "<<what<<std::endl;
}
std::string readAll(const files::Path& path) {
    std::ifstream in(path,std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in),{});
}
}

void verifyFeaturesProjects() {
    auto root=std::filesystem::path(L"features-projects-test");
    std::error_code ec;
    std::filesystem::remove_all(root,ec);
    std::filesystem::create_directories(root);
    try {
        Document doc;
        doc.add(L"底座",Solid::box(20,20,4));
        SketchFeatureRequest request;
        request.sketch={0,L"拉伸草图",Plane::base(0),{Profile::rectangle({0,0},{10,10})},{},true};
        request.operation=FeatureOp::NewBody;
        request.form=0;
        request.extent=5;
        request.regions={0};
        request.name=L"凸台";
        const int result=doc.applySketchFeature(request);
        const auto source=root/L"Parametric.rad3d";
        files::save(doc,source);
        auto sourceBytes=readAll(source);

        projects::Library library(root);
        const auto copy=library.copy(source,L"ParametricCopy");
        auto reopened=files::open(copy);
        check(reopened.hasFeatureHistory() && reopened.featureHistory().list.size()==1 &&
              reopened.documentId()!=doc.documentId() && reopened.revision()==0,
              "copying a parametric project preserves feature history with a fresh identity");
        check(reopened.featureHistory().list[0].resultBodyId==result &&
              std::abs(reopened.get(result).solid.metrics().volume_mm3-500.0)<1e-5,
              "the copied project keeps its base body and feature result geometry");
        auto feature=reopened.featureHistory().list[0];
        feature.extent=8;
        std::string error;
        check(reopened.updateFeature(feature.id,feature,error) &&
              std::abs(reopened.get(result).solid.metrics().volume_mm3-800.0)<1e-5,
              "feature parameters rebuild independently in the copied project");
        check(readAll(source)==sourceBytes &&
              files::open(source).featureHistory().list[0].extent==5,
              "editing the copy leaves the source project and its history unchanged");
        auto pending=doc;
        auto changed=pending.sketch(1);
        changed.profiles[0]=Profile::rectangle({0,0},{12,10});
        pending.putSketch(changed,true);
        check(pending.featureHistory().needsRebuild,"edited sketch leaves the old body pending");
        const auto diagnostic=root/L"Diagnostic.rad3d";
        files::saveDiagnosticCopy(pending,diagnostic);
        const auto bytes=readAll(diagnostic);
        auto refused=[](auto operation) {
            try { operation(); }
            catch (const std::runtime_error& e) {
                return std::string(e.what()).find("重建")!=std::string::npos;
            }
            return false;
        };
        const bool createBlocked=refused([&]{library.create(L"Pending",pending);});
        const bool copyBlocked=refused([&]{library.copy(diagnostic,L"PendingCopy");});
        check(createBlocked && copyBlocked && !std::filesystem::exists(root/L"Pending.rad3d") &&
              !std::filesystem::exists(root/L"PendingCopy.rad3d") && readAll(diagnostic)==bytes,
              "project library cannot publish a pending diagnostic as a fresh project");
        auto repaired=library.open(diagnostic);
        check(repaired.rebuildFeatureHistory(error) &&
              std::abs(library.open(library.create(L"Repaired",repaired)).get(result).solid.metrics().volume_mm3-600)<1e-5 &&
              readAll(diagnostic)==bytes,"repair allows a fresh project without changing the diagnostic");
        std::filesystem::remove_all(root,ec);
        check(!std::filesystem::exists(root),"temporary feature-copy directory is removed");
        std::cout<<"Features projects checks passed: copy history preserved"<<std::endl;
    } catch (...) {
        std::filesystem::remove_all(root,ec);
        throw;
    }
}
