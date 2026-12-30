// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/files.hpp>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include "archive.hpp"
#ifdef _WIN32
#include <windows.h>
#endif

using namespace rad3d;
namespace {
void check(bool ok,const char* msg) {
    if (!ok) throw std::runtime_error(msg);
    std::cout<<"PASS "<<msg<<std::endl;
}
template<class F> void rejects(F f,const char* msg) {
    try { f(); } catch (const std::exception&) { check(true,msg); return; }
    throw std::runtime_error(msg);
}
}
void verifyFiles() {
    files::Path dir=L"文件回归";
    std::filesystem::create_directories(dir);
    auto original=dir/L"安装板.rad3d", copy=dir/L"副本.rad3d";
    auto step=dir/L"装配.stp", stl=dir/L"网格.stl";
    Document doc;
    files::save(doc,original);
    check(files::open(original).bodies().empty(),"empty project");
    auto id=doc.add(L"安装板",Solid::mounting_plate());
    doc.add(L"球体",Solid::sphere(4,{100,0,0}));
    files::exportFile(doc,step);
    Document imported;
    files::importFile(imported,step);
    check(imported.bodies().size()==2,"STEP multiple solids");
    imported.undo();
    check(imported.bodies().empty(),"atomic STEP undo");
    doc.toggle(2);
    files::exportFile(doc,stl,0,false);
    int ref=files::importFile(doc,stl);
    auto n=doc.get(ref).solid.triangles();
    check(n>12,"binary STL import");
    rejects([&]{doc.combine(id,ref,BooleanOp::Fuse,false);},"mesh excluded from boolean");
    rejects([&]{files::exportFile(doc,step);},"mesh rejected in STEP");
    files::importFile(imported,step);
    check(imported.bodies().size()==2,"failed export retains previous file");
    files::exportFile(doc,dir/"mixed.stl",0,false);
    Document both;
    files::importFile(both,dir/"mixed.stl");
    check(both.get(1).solid.triangles()==2*n,"combined STL");
    files::save(doc,original);
    auto next=files::open(original);
    check(next.bodies().size()==3 && next.get(1).name==L"安装板" && !next.get(2).visible &&
          next.get(ref).solid.triangles()==n && !next.canUndo(),"mixed project metadata");
    check(std::abs(next.get(1).solid.metrics().volume_mm3-doc.get(1).solid.metrics().volume_mm3)<1e-6,"BREP volume");
    next.rename(id,L"改名");
    files::save(next,copy);
    check(files::open(copy).get(id).name==L"改名" && files::open(original).get(id).name==L"安装板","save as isolation");
#ifdef _WIN32
    auto locked=CreateFileW(original.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    check(locked!=INVALID_HANDLE_VALUE,"lock destination");
    rejects([&]{files::save(next,original);},"blocked replace");
    CloseHandle(locked);
    check(files::open(original).get(id).name==L"安装板","locked original intact");
#endif
    auto future=dir/"future.rad3d";
    std::ofstream(future,std::ios::binary)<<archive::pack({{"manifest.json",R"({"schemaVersion":999})"}});
    rejects([&]{files::open(future);},"unsupported version");
    auto corrupt=dir/"bad.rad3d";
    std::filesystem::copy_file(original,corrupt,std::filesystem::copy_options::overwrite_existing);
    std::fstream stream(corrupt,std::ios::binary|std::ios::in|std::ios::out);
    stream.seekp(65);
    stream.put(char(0xff));
    stream.close();
    rejects([&]{files::open(corrupt);},"CRC corruption");
    std::filesystem::resize_file(corrupt,17);
    rejects([&]{files::open(corrupt);},"truncated archive");
    auto ascii=dir/"triangle.stl";
    std::ofstream(ascii)<<"solid tri\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex 1 0 0\nvertex 0 1 0\nendloop\nendfacet\nendsolid tri\n";
    auto tri=files::importFile(doc,ascii,25.4);
    check(doc.get(tri).solid.triangles()==1,"ASCII STL");
    files::exportFile(doc,dir/"scaled.stl",tri);
    std::ifstream binary(dir/"scaled.stl",std::ios::binary);
    binary.seekg(96);
    float xyz[9]{};
    binary.read(reinterpret_cast<char*>(xyz),sizeof(xyz));
    check(binary.good() && std::abs(xyz[3]-25.4)<1e-5 && std::abs(xyz[7]-25.4)<1e-5,"inch to mm");
}
