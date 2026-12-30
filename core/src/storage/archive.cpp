// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include "archive.hpp"
#include <zlib.h>
#include <stdexcept>
#include <cstdint>

namespace rad3d::archive {
namespace {
// Schema 1 uses a deterministic ZIP32 STORE subset. No entries are extracted to disk.
void require(bool ok) {
    if (!ok) throw std::runtime_error("Invalid or unsupported Rad3D archive");
}
void put(std::string& s,size_t n,int bytes=2) {
    for (int i=0;i<bytes;++i) { s.push_back(char(n & 255)); n>>=8; }
    require(n==0);
}
uint32_t read(const std::string& s,size_t offset,int bytes=2) {
    require(offset+bytes<=s.size());
    uint32_t n=0;
    while (bytes) n=(n<<8) | static_cast<unsigned char>(s[offset+--bytes]);
    return n;
}
void record(std::string& out,const std::string& name,const std::string& data,size_t offset,bool central) {
    if (central) { put(out,0x02014b50,4); put(out,20); }
    else put(out,0x04034b50,4);
    put(out,20); put(out,0); put(out,0); put(out,0); put(out,33);
    put(out,crc32(0,reinterpret_cast<const Bytef*>(data.data()),static_cast<uInt>(data.size())),4);
    put(out,data.size(),4); put(out,data.size(),4); put(out,name.size()); put(out,0);
    if (central) {
        put(out,0); put(out,0); put(out,0); put(out,0,4); put(out,offset,4);
    }
    out+=name;
}
void finish(std::string& dir,size_t count,size_t offset) {
    auto size=dir.size();
    put(dir,0x06054b50,4); put(dir,0,4); put(dir,count); put(dir,count);
    put(dir,size,4); put(dir,offset,4); put(dir,0);
}
}
std::string pack(const Entries& entries) {
    std::string bytes,dir;
    require(entries.size()<=4097);
    for (const auto& [name,data] : entries) {
        require(data.size()<=limit && name.size()<=128);
        record(dir,name,data,bytes.size(),true);
        record(bytes,name,data,bytes.size(),false);
        bytes+=data;
        require(bytes.size()<=limit);
    }
    finish(dir,entries.size(),bytes.size());
    require(bytes.size()+dir.size()<=limit);
    bytes+=dir;
    return bytes;
}

Entries unpack(const std::string& bytes) {
    require(bytes.size()<=limit && bytes.size()>=22);
    Entries entries;
    std::string dir;
    size_t pos=0;
    while (read(bytes,pos,4)==0x04034b50) {
        size_t n=read(bytes,pos+26), size=read(bytes,pos+18,4);
        require(n<=128 && pos+30+n+size<=bytes.size() && entries.size()<4097);
        auto name=bytes.substr(pos+30,n);
        auto [it,inserted]=entries.emplace(name,bytes.substr(pos+30+n,size));
        require(inserted);
        std::string header;
        record(header,name,it->second,pos,false);
        require(bytes.compare(pos,header.size(),header)==0);
        record(dir,name,it->second,pos,true);
        pos+=header.size()+size;
    }
    finish(dir,entries.size(),pos);
    require(bytes.compare(pos,std::string::npos,dir)==0);
    return entries;
}
}
