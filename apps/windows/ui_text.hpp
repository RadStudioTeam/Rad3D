// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#pragma once
#include <rad3d/i18n.hpp>
#include <format>
#include <string>

// Thin helpers for localizing fixed UI text. User/project/document data
// (body, sketch, feature and material names typed by the user, file names)
// must NOT be passed through these helpers.
namespace ui {

inline const wchar_t* tr(const wchar_t* zh) { return rad3d::i18n::T(zh); }
inline std::wstring tr(const std::wstring& zh) { return rad3d::i18n::T(zh); }

// Runtime-translated std::format. The Chinese literal is both the catalog key
// and the format template; the English entry must keep the same placeholders
// in the same order.
template <class... Args>
std::wstring fmt(const wchar_t* zh, Args&&... args) {
    return std::vformat(rad3d::i18n::T(zh), std::make_wformat_args(args...));
}

} // namespace ui
