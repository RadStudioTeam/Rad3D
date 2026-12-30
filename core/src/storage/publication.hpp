// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/files.hpp>
#include <functional>

namespace rad3d::files::publication {
// Publish the completed file only if its name is still free at commit.
void create(const Path& path,const std::string& bytes);
void update(const Path& path,const std::string& bytes,const std::function<void()>& validate);
#ifdef RAD3D_STORAGE_TEST
enum class Phase { start, staged, committing, published };
extern thread_local std::function<void(const Path&,Phase)> observe;
#endif
}
