// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <map>
#include <filesystem>
#include <functional>
#include <string>

namespace rad3d::archive {
using Entries = std::map<std::string,std::string>;
constexpr size_t limit = 256u*1024*1024;
std::string pack(const Entries&);
Entries unpack(const std::string&);
}

namespace rad3d { class Document; }
namespace rad3d::files {
// Internal state comparison only. No save identity or publication.
std::string comparisonImage(const Document&);
// Recovery cleanup serializes with project publication on the same target.
bool underSaveLock(const std::filesystem::path&,const std::function<bool()>&);
}
