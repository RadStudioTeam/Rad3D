#pragma once
#include <map>
#include <string>

namespace rad3d::archive {
using Entries = std::map<std::string,std::string>;
constexpr size_t limit = 256u*1024*1024;
std::string pack(const Entries&);
Entries unpack(const std::string&);
}
