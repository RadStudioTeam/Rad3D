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
        std::filesystem::remove_all(root,ec);
        check(!std::filesystem::exists(root),"temporary feature-copy directory is removed");
        std::cout<<"Features projects checks passed: copy history preserved"<<std::endl;
    } catch (...) {
        std::filesystem::remove_all(root,ec);
        throw;
    }
}
