// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/i18n.hpp>

// R21 English translations for the project page (apps/windows/projects.cpp).
// Source keys are the exact Chinese UI strings passed to ui::tr/ui::fmt at the
// call sites; project names, file names and paths are user data and never pass
// through the catalog. The project page says 复制工程 (not 复制) so its
// "Duplicate" key cannot collide with the feature tool label 复制 "Copy".
// Several buttons use deliberately short English labels so
// they fit the fixed 292px project panel: "Recycle" (for 移入回收站 / Move to
// recycle bin), "Open last" (for 打开上次版本 / Open last version) and "Discard"
// (for 放弃恢复 / Discard recovery). The full wording is used in the feedback
// messages where space allows (e.g. "Moved to the recycle bin").
namespace {
const rad3d::i18n::Entry kEntries[] = {
    // Time label (the "%m-%d %H:%M" strftime format is locale-neutral and kept).
    {L"时间未知", L"Unknown time"},

    // Page title, field labels and buttons.
    {L"项目列表  ·  本地工程", L"Project list  ·  Local projects"},
    {L"工程名称（新建/复制工程/重命名/恢复）", L"Name (new/dup/rename/restore)"},
    {L"新建", L"New"},
    {L"打开", L"Open"},
    {L"刷新", L"Refresh"},
    {L"复制工程", L"Duplicate"},
    {L"重命名", L"Rename"},
    {L"移入回收站", L"Recycle"},
    {L"回收站  ·  选中后可恢复", L"Recycle bin  ·  Select to restore"},
    {L"恢复到项目列表（使用上方名称）", L"Restore to project list (uses name)"},
    {L"自动保存恢复候选", L"Autosave recovery candidates"},
    {L"恢复另存", L"Restore as copy"},
    {L"打开上次版本", L"Open last"},
    {L"放弃恢复", L"Discard"},
    {L"无缩略图", L"No thumbnail"},
    {L"返回工作区  P / Esc", L"Back to workspace  P / Esc"},

    // Empty-page hint.
    {L"选择工程打开，或输入名称后新建 / 复制。移入回收站后可恢复。",
     L"Open or name a project to create or duplicate it. Restore from Recycle bin."},

    // Project / trash / recovery list row fragments (prefixed with "  ·  " at
    // the call site; "r{}" is kept as the compact revision marker).
    {L"无法读取项目目录：{}", L"Cannot read the project directory: {}"},
    {L"  ·  主文件损坏（可读备份）", L"  ·  Main file corrupted (readable backup)"},
    {L"  ·  损坏", L"  ·  Corrupted"},
    {L"  ·  r{}", L"  ·  r{}"},
    {L"  ·  旧版 v{}", L"  ·  Legacy v{}"},
    {L"  ·  有备份", L"  ·  Backup"},
    {L"恢复候选", L"Recovery candidate"},
    {L"  ·  可读备份", L"  ·  Readable backup"},

    // Opening a legacy project (status note) and open failures.
    {L"旧版工程已载入；保存时请另存为 v7，原文件会保留。",
     L"Legacy project loaded; save as v7 to keep the original file."},
    {L"无法打开工程：{}。文件损坏或版本不受支持，原文件未改动。",
     L"Cannot open project: {}. The file is corrupted or unsupported; original unchanged."},

    // Refresh / new / duplicate.
    {L"已刷新项目、回收站和恢复候选。", L"Projects, recycle bin and recovery candidates refreshed."},
    {L"未命名工程", L"Untitled project"},
    {L"无法新建：{}。请更换名称，原工程未被改动。",
     L"Cannot create: {}. Change the name; the original project is unchanged."},
    {L" 副本", L" Copy"},
    {L"已复制为独立工程；新副本有独立文档标识，修改副本不影响原件。",
     L"Duplicated as an independent project with its own document ID; original untouched."},
    {L"无法复制工程：{}。请更换名称。", L"Cannot duplicate the project: {}. Choose another name."},

    // Rename.
    {L"请输入新的工程名称。", L"Enter a new project name."},
    {L"已重命名工程，备份文件同步改名。", L"Project renamed; the backup file was renamed too."},
    {L"无法重命名：{}。原工程未改动。", L"Cannot rename: {}. The original project was not changed."},

    // Recycle bin move / restore.
    {L"已移入回收站；可在下方选中后恢复，原文件未被删除。",
     L"Moved to the recycle bin; select it below to restore. The file was not deleted."},
    {L"无法移入回收站：{}。", L"Cannot move to recycle bin: {}."},
    {L"已恢复到项目列表。", L"Restored to the project list."},
    {L"无法恢复：{}。请更换上方名称后再恢复。",
     L"Cannot restore: {}. Change the name above and try again."},

    // Autosave recovery candidates.
    {L"该恢复快照不可读，无法恢复。",
     L"Cannot restore an unreadable snapshot."},
    {L"恢复记录已变化或无法清理，请检查刷新后的列表。",
     L"The recovery record changed or could not be removed. Check the refreshed list."},
    {L"无法恢复自动保存候选：{}。", L"Cannot restore the autosave candidate: {}."},
    {L"该恢复候选没有可用的上次手动文件路径。",
     L"This recovery candidate has no last manual file path."},
    {L"上次手动保存的工程文件不存在；可改用“恢复另存”。",
     L"The last manually saved project file is missing; use “Restore as copy” instead."},
    {L"已放弃恢复候选并清理其快照与备份。",
     L"Recovery candidate discarded; its snapshot and backup were removed."},

    // Catch-all failure.
    {L"项目操作失败：{}。", L"Project operation failed: {}."},
};
[[maybe_unused]] const bool kRegistered = rad3d::i18n::registerStaticEntries(kEntries);
} // namespace

namespace rad3d::i18n {
void registerProjectsCatalog() {
    registerEntries(kEntries, sizeof(kEntries) / sizeof(kEntries[0]));
}
} // namespace rad3d::i18n
