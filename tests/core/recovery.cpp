#include <rad3d/recovery.hpp>
#include <rad3d/files.hpp>
#include <rad3d/document.hpp>
#include <rad3d/solid.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace rad3d;
using namespace rad3d::recovery;

namespace {
int passCount = 0;

void check(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error("FAILED: " + what);
    ++passCount;
    std::cout << "PASS " << what << std::endl;
}

template <class F> void rejects(F&& body, const std::string& what) {
    try {
        body();
    } catch (const std::exception&) {
        check(true, what);
        return;
    }
    throw std::runtime_error("FAILED (did not throw): " + what);
}

bool approx(double a, double b, double tolerance = 1e-6) { return std::abs(a - b) <= tolerance; }

std::int64_t nowUnix() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

std::wstring wideId(const std::string& id) { return std::wstring(id.begin(), id.end()); }

files::Path beside(const files::Path& path, const std::wstring& suffix) {
    auto result = path;
    result += suffix;
    return result;
}

// Own test directory under the system temp folder; removed on scope exit.
struct TempRoot {
    files::Path path;
    TempRoot() {
        std::error_code ec;
        auto base = std::filesystem::temp_directory_path(ec);
        if (ec || base.empty()) base = std::filesystem::current_path(ec);
#ifdef _WIN32
        auto name = L"rad3d-recovery-test-" + std::to_wstring(static_cast<unsigned long>(GetCurrentProcessId()));
#else
        auto name = L"rad3d-recovery-test-" + std::to_wstring(static_cast<unsigned long long>(
            std::chrono::steady_clock::now().time_since_epoch().count()));
#endif
        path = base / name;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
        if (ec) throw std::runtime_error("Cannot create recovery test directory");
    }
    ~TempRoot() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    TempRoot(const TempRoot&) = delete;
    TempRoot& operator=(const TempRoot&) = delete;
};

// Hand-authored sidecar used to pin savedUnix for ordering assertions.
void writeSidecar(const files::Path& path, const std::string& id, const std::string& title,
                  const std::string& originalPath, std::uint64_t revision, std::int64_t savedUnix) {
    files::writeAtomic(path, "{\"documentId\":\"" + id + "\",\"title\":\"" + title +
                                 "\",\"originalPath\":\"" + originalPath + "\",\"revision\":" +
                                 std::to_string(revision) + ",\"savedUnix\":" + std::to_string(savedUnix) + "}");
}

void testIdsAndRoot(const files::Path& base) {
    check(validId("a"), "validId accepts a single letter");
    check(validId("Doc-01_Az9"), "validId accepts ASCII letters, digits, '-' and '_'");
    check(validId(std::string(128, 'x')), "validId accepts 128 characters");
    check(!validId(""), "validId rejects an empty id");
    check(!validId(std::string(129, 'x')), "validId rejects 129 characters");
    check(!validId("has space"), "validId rejects spaces");
    check(!validId("path/sep") && !validId("path\\sep"), "validId rejects path separators");
    check(!validId("dots.rad3d") && !validId(".."), "validId rejects dots and extensions");
    check(!validId("中文"), "validId rejects non-ASCII ids");
    check(!validId(std::string("a\0b", 3)), "validId rejects embedded NUL");

    auto root = recovery::defaultRoot();
    check(root.filename() == L"recovery" && root.parent_path().filename() == L"Rad3D" && root.is_absolute(),
          "defaultRoot() is an absolute <base>/Rad3D/recovery path");
#ifdef _WIN32
    std::wstring localAppData;
    DWORD needed = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (needed > 1) {
        localAppData.resize(needed);
        DWORD written = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData.data(), needed);
        if (written > 0 && written < needed) {
            localAppData.resize(written);
            check(root == files::Path(localAppData) / L"Rad3D" / L"recovery",
                  "defaultRoot() follows %LOCALAPPDATA%/Rad3D/recovery");
        }
    }
#endif
    recovery::Store defaultStore;
    check(defaultStore.root() == root, "Store() with no argument uses defaultRoot()");
    auto customRoot = base / L"custom-root";
    recovery::Store custom(customRoot);
    check(custom.root() == customRoot, "Store(root) keeps a custom root");
    auto ensured = custom.ensure();
    check(ensured == customRoot && std::filesystem::is_directory(ensured), "ensure() creates the root directory and returns it");
    check(custom.ensure() == ensured && std::filesystem::is_directory(ensured), "ensure() is idempotent");
    auto fileRoot = base / L"file-as-root";
    std::ofstream(fileRoot, std::ios::binary) << "not a directory";
    rejects([&] { recovery::Store(fileRoot).ensure(); }, "ensure() rejects a root path that is a regular file");
}

void testEmptyList(const files::Path& base) {
    auto missing = base / L"missing-root";
    recovery::Store store(missing);
    check(store.list().empty(), "list() returns empty for a missing root");
    check(!std::filesystem::exists(missing), "list() does not create a missing root");
    auto fileRoot = base / L"not-a-dir";
    std::ofstream(fileRoot, std::ios::binary) << "not a directory";
    check(recovery::Store(fileRoot).list().empty(), "list() returns empty when the root is not a directory");
    auto emptyRoot = base / L"empty-root";
    std::filesystem::create_directories(emptyRoot);
    check(recovery::Store(emptyRoot).list().empty(), "list() returns empty for an empty root directory");
}

void testRoundTrip(const files::Path& base) {
    auto root = base / L"roundtrip";
    recovery::Store store(root);
    check(!std::filesystem::exists(root), "roundtrip root starts absent");
    Document doc;
    int plate = doc.add(L"安装板", Solid::box(10, 20, 30));
    int ball = doc.add(L"球体", Solid::sphere(5, {50, 0, 0}));
    check(doc.revision() == 2 && validId(doc.documentId()), "document has a generated valid id and revision 2");
    files::Path original = L"D:\\作品\\安装板.rad3d";
    std::wstring title = L"自动保存 · 安装板";
    auto before = nowUnix();
    auto saved = store.save(doc, original, title);
    auto after = nowUnix();
    check(std::filesystem::is_directory(root), "save() creates the recovery root");
    auto expectedSnapshot = root / (wideId(doc.documentId()) + L".rad3d");
    auto expectedSidecar = root / (wideId(doc.documentId()) + L".json");
    check(saved.documentId == doc.documentId() && validId(saved.documentId), "save() returns the document id");
    check(saved.title == title && saved.originalPath == original, "save() returns the UTF-8 title and original path");
    check(saved.snapshotPath == expectedSnapshot, "snapshot path is root/<documentId>.rad3d");
    check(saved.revision == doc.revision() && doc.revision() == 2, "save() returns the document revision");
    check(saved.savedUnix + 2 >= before && saved.savedUnix <= after + 2 && saved.savedUnix > 0,
          "save() stamps current Unix seconds");
    check(saved.valid && !saved.backupAvailable && saved.error.empty(), "first save is valid with no backup");
    check(std::filesystem::exists(expectedSnapshot) && std::filesystem::exists(expectedSidecar),
          "snapshot and sidecar exist after save()");
    check(!std::filesystem::exists(beside(expectedSnapshot, L".bak")), "first save does not create a .bak file");
    auto info = files::inspect(expectedSnapshot);
    check(info.valid && info.revision == 2 && info.documentId == doc.documentId() && info.schemaVersion == 7,
          "snapshot is a valid schema v7 project archive");

    auto listed = store.list();
    check(listed.size() == 1, "list() returns the single saved candidate");
    const auto& rec = listed[0];
    check(rec.documentId == saved.documentId, "list() derives the document id from the file stem");
    check(rec.title == title, "list() round-trips the Chinese title");
    check(rec.originalPath == original, "list() round-trips the Chinese original path");
    check(rec.snapshotPath == expectedSnapshot, "list() reports the snapshot path");
    check(rec.revision == 2 && rec.savedUnix == saved.savedUnix, "list() reports revision and savedUnix from the sidecar");
    check(rec.valid && !rec.backupAvailable && rec.error.empty(), "list() marks the candidate valid without backup");

    auto loaded = store.load(rec);
    check(loaded.documentId() == doc.documentId() && loaded.revision() == doc.revision(),
          "load() restores document id and revision");
    check(loaded.bodies().size() == 2 && loaded.get(plate).name == L"安装板" && loaded.get(ball).name == L"球体",
          "load() restores bodies and their Chinese names");
    auto plateMetrics = loaded.get(plate).solid.metrics();
    auto ballMetrics = loaded.get(ball).solid.metrics();
    check(plateMetrics.solid_count == 1 && approx(plateMetrics.volume_mm3, 6000) &&
              approx(plateMetrics.size_mm[0], 10) && approx(plateMetrics.size_mm[1], 20) &&
              approx(plateMetrics.size_mm[2], 30),
          "load() restores the 10x20x30 box geometry");
    check(approx(ballMetrics.volume_mm3, 4.0 / 3.0 * std::numbers::pi * 125, 0.01) &&
              approx(ballMetrics.size_mm[0], 10, 1e-3),
          "load() restores the sphere geometry");
    check(!loaded.canUndo() && !loaded.canRedo(), "load() yields a clean undo history");
    check(std::filesystem::exists(expectedSnapshot) && std::filesystem::exists(expectedSidecar),
          "load() leaves snapshot and sidecar in place");
    bool staging = false;
    for (const auto& entry : std::filesystem::directory_iterator(root))
        if (entry.path().filename().wstring().ends_with(L".tmp")) staging = true;
    check(!staging, "atomic snapshot and sidecar writes leave no staging files");
}

void testBackupCycle(const files::Path& base) {
    auto root = base / L"backup";
    recovery::Store store(root);
    Document doc;
    int box = doc.add(L"底板", Solid::box(10, 20, 30));
    auto first = store.save(doc, L"零件.rad3d", L"第一版");
    auto snapshot = first.snapshotPath;
    auto backup = beside(snapshot, L".bak");
    check(first.revision == 1 && !first.backupAvailable && !std::filesystem::exists(backup),
          "first autosave is rev1 with no .bak");
    doc.rename(box, L"底板-第二版");
    check(doc.revision() == 2, "edit bumps the revision to 2");
    auto second = store.save(doc, L"零件.rad3d", L"第二版");
    check(second.documentId == first.documentId && second.revision == 2 && second.backupAvailable &&
              second.snapshotPath == snapshot,
          "second autosave returns rev2 and reports the backup");
    check(std::filesystem::exists(backup), "second autosave creates <snapshot>.bak");
    auto primaryInfo = files::inspect(snapshot);
    auto backupInfo = files::inspect(backup);
    check(primaryInfo.valid && primaryInfo.revision == 2 && primaryInfo.documentId == doc.documentId(),
          "primary snapshot holds rev2");
    check(backupInfo.valid && backupInfo.revision == 1 && backupInfo.documentId == doc.documentId(),
          "backup holds the previous valid rev1 snapshot");
    auto backupDoc = files::open(backup);
    check(backupDoc.revision() == 1 && backupDoc.get(box).name == L"底板" &&
              approx(backupDoc.get(box).solid.metrics().volume_mm3, 6000),
          "backup archive opens as the original rev1 document");
    auto listed = store.list();
    check(listed.size() == 1 && listed[0].valid && listed[0].backupAvailable && listed[0].revision == 2,
          "list() reports valid rev2 with backupAvailable");
    check(listed[0].title == L"第二版" && listed[0].savedUnix == second.savedUnix,
          "list() reports updated sidecar metadata");

    // Corrupt the primary snapshot in place; leave the backup untouched.
    {
        std::ofstream out(snapshot, std::ios::binary | std::ios::trunc);
        out << "this is not a Rad3D archive";
    }
    check(!files::inspect(snapshot).valid && files::inspect(backup).valid,
          "primary snapshot is corrupt while the backup stays valid");
    auto damaged = store.list();
    check(damaged.size() == 1, "corrupt primary snapshot is still listed");
    const auto& rec = damaged[0];
    check(rec.valid && rec.backupAvailable && rec.revision == 1 && rec.documentId == second.documentId,
          "list() reports valid rev1 from the backup after primary corruption");
    check(rec.title == L"第二版" && rec.originalPath == files::Path(L"零件.rad3d") && rec.error.empty(),
          "backup-backed candidate keeps sidecar metadata and has no error");
    auto recovered = store.load(rec);
    check(recovered.documentId() == doc.documentId() && recovered.revision() == 1,
          "load(record) falls back to .bak and returns rev1");
    check(recovered.bodies().size() == 1 && recovered.get(box).name == L"底板" &&
              approx(recovered.get(box).solid.metrics().volume_mm3, 6000),
          "backup fallback restores the original name and 10x20x30 geometry");
    auto viaOldRecord = store.load(second);
    check(viaOldRecord.revision() == 1 && viaOldRecord.get(box).name == L"底板",
          "load() with the pre-corruption rev2 record also falls back to the rev1 backup");
    check(std::filesystem::exists(snapshot) && std::filesystem::exists(backup) && files::inspect(backup).valid,
          "load() fallback neither repairs nor deletes the snapshot or backup");

    // Autosave again while the primary is corrupt: the last valid backup must survive.
    doc.rename(box, L"底板-第三版");
    auto third = store.save(doc, L"零件.rad3d", L"第三版");
    check(third.revision == 3 && third.backupAvailable, "autosave after corruption writes rev3 and keeps a backup");
    check(files::inspect(snapshot).valid && files::inspect(snapshot).revision == 3, "repaired primary holds rev3");
    check(files::inspect(backup).valid && files::inspect(backup).revision == 1,
          "autosave after corruption preserves the last valid backup instead of copying garbage");
    auto listed3 = store.list();
    check(listed3.size() == 1 && listed3[0].valid && listed3[0].backupAvailable &&
              listed3[0].revision == 3 && listed3[0].title == L"第三版",
          "list() reports rev3 with a valid backup after repair");
    auto direct = store.load(listed3[0]);
    check(direct.revision() == 3 && direct.get(box).name == L"底板-第三版" &&
              approx(direct.get(box).solid.metrics().volume_mm3, 6000),
          "rev3 primary loads directly with the updated name");

    // Once the primary is healthy again, the normal backup rotation resumes.
    doc.rename(box, L"底板-第四版");
    auto fourth = store.save(doc, L"零件.rad3d", L"第四版");
    check(fourth.revision == 4 && fourth.backupAvailable, "next autosave writes rev4 with a backup");
    check(files::inspect(snapshot).revision == 4 && files::inspect(backup).revision == 3,
          "subsequent autosave rolls rev3 into .bak");
}

void testSidecarTolerance(const files::Path& base) {
    auto root = base / L"sidecar";
    recovery::Store store(root);
    Document doc;
    int id = doc.add(L"方块", Solid::box(5, 6, 7));
    store.save(doc, L"D:\\路径\\零件.rad3d", L"原始标题");
    auto sidecar = root / (wideId(doc.documentId()) + L".json");

    files::writeAtomic(sidecar, std::string("{ this is not valid json"));
    auto l1 = store.list();
    check(l1.size() == 1 && l1[0].valid && l1[0].documentId == doc.documentId() &&
              l1[0].revision == 1 && !l1[0].backupAvailable,
          "corrupt sidecar: candidate still listed with snapshot metadata");
    check(l1[0].title == L"恢复候选", "corrupt sidecar: title falls back to 恢复候选");
    check(l1[0].originalPath.empty(), "corrupt sidecar: originalPath falls back to empty");
    {
        auto diff = l1[0].savedUnix - nowUnix();
        check(l1[0].savedUnix > 0 && diff >= -120 && diff <= 120,
              "corrupt sidecar: savedUnix falls back to the snapshot mtime");
    }
    auto loaded1 = store.load(l1[0]);
    check(loaded1.documentId() == doc.documentId() && loaded1.get(id).name == L"方块" &&
              approx(loaded1.get(id).solid.metrics().volume_mm3, 210),
          "corrupt sidecar: candidate still loads from the snapshot");

    std::filesystem::remove(sidecar);
    auto l2 = store.list();
    check(l2.size() == 1 && l2[0].title == L"恢复候选" && l2[0].originalPath.empty() &&
              l2[0].savedUnix > 0 && l2[0].valid,
          "missing sidecar: defaults to fallback title, empty path and snapshot mtime");

    files::writeAtomic(sidecar, std::string("{\"title\":\"") + "\xff\xfe" + "\"}");
    auto l3 = store.list();
    check(l3.size() == 1 && l3[0].title == L"恢复候选" && l3[0].savedUnix > 0,
          "invalid UTF-8 sidecar: tolerated with fallback title and mtime");

    files::writeAtomic(sidecar, std::string(R"({"documentId":42,"title":"","originalPath":17,"revision":"x","savedUnix":"bad"})"));
    auto l4 = store.list();
    check(l4.size() == 1 && l4[0].title == L"恢复候选" && l4[0].originalPath.empty() &&
              l4[0].savedUnix > 0 && l4[0].valid && l4[0].revision == 1,
          "wrong sidecar field types: each field falls back independently");

    files::writeAtomic(sidecar, std::string(R"({"title":"仅标题","savedUnix":1234567890})"));
    auto l5 = store.list();
    check(l5.size() == 1 && l5[0].title == L"仅标题" && l5[0].originalPath.empty() &&
              l5[0].savedUnix == 1234567890 && l5[0].revision == 1,
          "partial sidecar: valid fields are honoured and missing fields fall back");

    files::writeAtomic(sidecar, std::string("{\"documentId\":\"") + doc.documentId() +
                                   "\",\"title\":\"手动中文标题\",\"originalPath\":\"D:\\\\作品\\\\手动.rad3d\","
                                   "\"revision\":1,\"savedUnix\":42}");
    auto l6 = store.list();
    check(l6.size() == 1 && l6[0].title == L"手动中文标题" &&
              l6[0].originalPath == files::Path(L"D:\\作品\\手动.rad3d") && l6[0].savedUnix == 42,
          "sidecar UTF-8 Chinese title and path decode correctly");

    Document untitled;
    untitled.add(L"无题件", Solid::box(1, 1, 1));
    auto us = store.save(untitled, L"", L"");
    check(us.valid && us.title == L"恢复候选" && us.originalPath.empty() && us.savedUnix > 0,
          "save() with empty title and path falls back to 恢复候选 and an empty path");
    auto lu = store.list();
    const recovery::Record* ur = nullptr;
    for (const auto& record : lu)
        if (record.documentId == untitled.documentId()) ur = &record;
    check(lu.size() == 2 && ur && ur->valid && ur->title == L"恢复候选" && ur->originalPath.empty() &&
              ur->savedUnix == us.savedUnix && ur->revision == 1,
          "list() reports the empty-title candidate with the fallback title");
}

void testCorruptSnapshots(const files::Path& base) {
    auto root = base / L"corrupt";
    recovery::Store store(root);

    Document solo;
    solo.add(L"单独件", Solid::box(3, 4, 5));
    auto soloRec = store.save(solo, L"solo.rad3d", L"无备份候选");
    {
        std::ofstream out(soloRec.snapshotPath, std::ios::binary | std::ios::trunc);
        out << "garbage without backup";
    }
    check(!files::inspect(soloRec.snapshotPath).valid && !std::filesystem::exists(beside(soloRec.snapshotPath, L".bak")),
          "first candidate: primary is corrupt and no backup exists");

    Document dual;
    dual.add(L"双坏件", Solid::box(2, 2, 2));
    store.save(dual, L"both.rad3d", L"双坏候选");
    dual.rename(1, L"双坏件-改");
    auto b2 = store.save(dual, L"both.rad3d", L"双坏候选");
    auto bsnap = b2.snapshotPath;
    auto bbak = beside(bsnap, L".bak");
    check(std::filesystem::exists(bbak), "second candidate has a backup before corruption");
    {
        std::ofstream out(bsnap, std::ios::binary | std::ios::trunc);
        out << "bad primary";
    }
    {
        std::ofstream out(bbak, std::ios::binary | std::ios::trunc);
        out << "bad backup";
    }

    auto listed = store.list();
    check(listed.size() == 2, "both candidates with invalid snapshots are still listed");
    const recovery::Record* soloPtr = nullptr;
    const recovery::Record* dualRec = nullptr;
    for (const auto& record : listed) {
        if (record.documentId == soloRec.documentId) soloPtr = &record;
        if (record.documentId == b2.documentId) dualRec = &record;
    }
    check(soloPtr && dualRec, "invalid candidates are keyed by their document ids");
    check(!soloPtr->valid && !soloPtr->backupAvailable && !soloPtr->error.empty() && soloPtr->revision == 0,
          "corrupt primary without backup is reported invalid with an error");
    check(soloPtr->title == L"无备份候选" && soloPtr->originalPath == files::Path(L"solo.rad3d") &&
              soloPtr->savedUnix == soloRec.savedUnix,
          "invalid candidate still exposes sidecar metadata for the UI");
    check(!dualRec->valid && !dualRec->backupAvailable && !dualRec->error.empty(),
          "corrupt primary and corrupt backup are reported invalid with an error");
    rejects([&] { store.load(*soloPtr); }, "load() throws for an invalid record without backup");
    rejects([&] { store.load(*dualRec); }, "load() throws when both primary and backup are corrupt");
    rejects([&] { store.load(soloRec); }, "load() throws for a record whose snapshot is corrupt and has no backup");
    rejects([&] { store.load(b2); }, "load() throws when a record's primary and backup are both corrupt");

    // A valid primary with a corrupt backup is still usable and not advertised as recoverable backup.
    Document third;
    third.add(L"备份坏件", Solid::box(6, 6, 6));
    store.save(third, L"third.rad3d", L"备份损坏");
    third.rename(1, L"备份坏件-改");
    auto t2 = store.save(third, L"third.rad3d", L"备份损坏");
    auto tb = beside(t2.snapshotPath, L".bak");
    {
        std::ofstream out(tb, std::ios::binary | std::ios::trunc);
        out << "bad backup only";
    }
    auto listed3 = store.list();
    check(listed3.size() == 3, "third candidate is listed next to the invalid ones");
    const recovery::Record* tr = nullptr;
    for (const auto& record : listed3)
        if (record.documentId == third.documentId()) tr = &record;
    check(tr && tr->valid && !tr->backupAvailable && tr->revision == 2 && tr->error.empty(),
          "valid primary with corrupt backup is valid and backupAvailable=false");
    auto tl = store.load(*tr);
    check(tl.revision() == 2 && tl.get(1).name == L"备份坏件-改" && approx(tl.get(1).solid.metrics().volume_mm3, 216),
          "valid primary loads even when its backup is corrupt");
}

void testDiscard(const files::Path& base) {
    auto root = base / L"discard";
    recovery::Store store(root);
    Document doc;
    int id = doc.add(L"待放弃", Solid::box(8, 9, 10));
    store.save(doc, L"放弃.rad3d", L"放弃候选");
    doc.rename(id, L"待放弃-改");
    auto r2 = store.save(doc, L"放弃.rad3d", L"放弃候选");
    check(r2.backupAvailable, "discard fixture has a backup");
    Document keep;
    keep.add(L"保留", Solid::box(2, 2, 2));
    auto k = store.save(keep, L"保留.rad3d", L"保留候选");

    auto snapshot = r2.snapshotPath;
    auto backup = beside(snapshot, L".bak");
    auto lock = beside(snapshot, L".lock");
    auto sidecar = root / (wideId(r2.documentId) + L".json");
    if (!std::filesystem::exists(lock)) std::ofstream(lock) << "lock";
    check(std::filesystem::exists(snapshot) && std::filesystem::exists(backup) &&
              std::filesystem::exists(lock) && std::filesystem::exists(sidecar),
          "discard fixture has snapshot, backup, lock and sidecar");
    check(store.discard(r2.documentId), "discard() reports removal for an existing candidate");
    check(!std::filesystem::exists(snapshot) && !std::filesystem::exists(backup) &&
              !std::filesystem::exists(lock) && !std::filesystem::exists(sidecar),
          "discard() deletes snapshot, .bak, .lock and sidecar");
    check(!store.discard(r2.documentId), "second discard() reports nothing removed");
    check(!store.discard("never-saved-id"), "discard() returns false for an unknown valid id");
    check(!store.discard("") && !store.discard("bad id") && !store.discard("bad/id") &&
              !store.discard("..") && !store.discard(std::string(129, 'a')) && !store.discard("中文"),
          "discard() returns false for invalid ids without throwing");
    auto remaining = store.list();
    check(remaining.size() == 1 && remaining[0].documentId == k.documentId && remaining[0].valid &&
              remaining[0].title == L"保留候选",
          "discard() leaves other candidates intact");
    auto kept = store.load(remaining[0]);
    check(kept.documentId() == keep.documentId() && kept.get(1).name == L"保留" &&
              approx(kept.get(1).solid.metrics().volume_mm3, 8),
          "remaining candidate still loads after discarding another");
}

void testInvalidIdSave(const files::Path& base) {
    auto root = base / L"invalid-id";
    recovery::Store store(root);
    const std::vector<std::string> badIds = {
        "", "bad id", "bad/id", "../escape", "bad\\id", "dots.rad3d", "中文",
        std::string(129, 'a'), std::string("nul\0id", 6),
    };
    for (const auto& bad : badIds) {
        std::string shown;
        for (unsigned char c : bad) shown += (c >= 32 && c < 127) ? static_cast<char>(c) : '?';
        Document doc;
        doc.add(L"非法编号", Solid::box(1, 2, 3));
        // documentId() is a const view over a non-const member; doctoring it is
        // the only way to feed save() an id that Document itself would reject.
        const_cast<std::string&>(doc.documentId()) = bad;
        check(!validId(doc.documentId()) && doc.documentId() == bad, "doctored document carries invalid id \"" + shown + "\"");
        rejects([&] { store.save(doc, L"x.rad3d", L"非法编号"); },
                "save() rejects invalid document id \"" + shown + "\"");
    }
    check(!std::filesystem::exists(root), "invalid-id saves do not create the recovery root");
    check(!std::filesystem::exists(base / L"escape.rad3d") && !std::filesystem::exists(base / L"escape.rad3d.json") &&
              !std::filesystem::exists(base / L"escape.rad3d.lock"),
          "invalid-id saves cannot escape the recovery root");
    check(store.list().empty(), "invalid-id saves leave no candidates behind");
}

void testExplicitId(const files::Path& base) {
    auto root = base / L"explicit-id";
    recovery::Store store(root);
    Document doc = Document::restore(Document::Bodies{{7, L"旧编号零件", Solid::box(2, 3, 4), true}},
                                     8, {}, 1, "Doc-01_Az", 5);
    auto saved = store.save(doc, L"D:\\自定义.rad3d", L"自定义编号");
    check(saved.documentId == "Doc-01_Az" && saved.revision == 5, "save() keeps an explicit valid id and revision");
    check(std::filesystem::exists(root / L"Doc-01_Az.rad3d") && std::filesystem::exists(root / L"Doc-01_Az.json"),
          "snapshot and sidecar use the explicit id verbatim");
    auto listed = store.list();
    check(listed.size() == 1 && listed[0].documentId == "Doc-01_Az" && listed[0].revision == 5,
          "list() reads the explicit id and revision");
    auto loaded = store.load(listed[0]);
    check(loaded.documentId() == "Doc-01_Az" && loaded.revision() == 5 && loaded.nextBodyId() == 8 &&
              loaded.get(7).name == L"旧编号零件" && approx(loaded.get(7).solid.metrics().volume_mm3, 24),
          "load() preserves explicit id, revision, next id and geometry");
}

void testOldV3(const files::Path& base) {
    auto fixture = files::Path(RAD3D_FIXTURES) / L"v3" / L"sample-a.rad3d";
    int openVersion = 0;
    Document old = files::open(fixture, &openVersion);
    check(openVersion == 3, "v3 fixture opens as schema version 3");
    check(validId(old.documentId()) && !old.documentId().empty(), "opened v3 document receives a fresh valid documentId");
    check(old.revision() == 0, "opened v3 document starts at revision 0");

    auto root = base / L"v3";
    recovery::Store store(root);
    auto saved = store.save(old, L"D:\\旧版\\样件-a.rad3d", L"旧版 v3 恢复");
    check(saved.valid && saved.revision == 0 && saved.documentId == old.documentId(),
          "v3-origin snapshot is saved under its generated id at rev0");
    check(files::inspect(saved.snapshotPath).schemaVersion == 7, "v3-origin snapshot is written as current schema v7");
    auto listed = store.list();
    check(listed.size() == 1 && listed[0].valid && listed[0].documentId == old.documentId() &&
              listed[0].revision == 0 && listed[0].title == L"旧版 v3 恢复" &&
              listed[0].originalPath == files::Path(L"D:\\旧版\\样件-a.rad3d"),
          "list() exposes the v3-origin candidate with its generated id");
    auto loaded = store.load(listed[0]);
    check(loaded.documentId() == old.documentId() && loaded.revision() == 0,
          "load() returns the generated id and revision for the v3-origin snapshot");
    check(loaded.bodies().size() == old.bodies().size() && loaded.sketches().size() == old.sketches().size(),
          "v3 bodies and sketches survive the recovery round trip");
    bool geometry = loaded.bodies().size() == old.bodies().size();
    for (std::size_t i = 0; geometry && i < old.bodies().size(); ++i) {
        const auto& before = old.bodies()[i];
        const auto& after = loaded.bodies()[i];
        geometry = before.id == after.id && before.name == after.name && before.visible == after.visible &&
                   before.solid.metrics().solid_count == after.solid.metrics().solid_count &&
                   approx(before.solid.metrics().volume_mm3, after.solid.metrics().volume_mm3, 1e-3);
    }
    check(geometry, "v3 solid geometry round-trips through recovery");
    check(loaded.sketches().size() == old.sketches().size(), "v3 sketch count is preserved");

    if (!loaded.bodies().empty()) {
        loaded.rename(loaded.bodies()[0].id, L"旧版更改");
        auto edited = store.save(loaded, L"D:\\旧版\\样件-a.rad3d", L"旧版 v3 修改");
        check(edited.revision == 1 && edited.backupAvailable && files::inspect(beside(edited.snapshotPath, L".bak")).revision == 0,
              "v3-origin autosave cycle keeps the rev0 snapshot as .bak and advances to rev1");
        auto reread = store.load(*store.list().begin());
        check(reread.revision() == 1 && reread.get(loaded.bodies()[0].id).name == L"旧版更改",
              "edited v3-origin document loads at rev1");
    }
}

void testOrdering(const files::Path& base) {
    auto root = base / L"ordering";
    recovery::Store store(root);
    Document a;
    a.add(L"A件", Solid::box(1, 1, 1));
    Document b;
    b.add(L"B件", Solid::box(2, 2, 2));
    auto ra = store.save(a, L"a.rad3d", L"A");
    auto rb = store.save(b, L"b.rad3d", L"B");
    auto sideA = root / (wideId(ra.documentId) + L".json");
    auto sideB = root / (wideId(rb.documentId) + L".json");

    writeSidecar(sideA, ra.documentId, "A", "a.rad3d", 1, 200);
    writeSidecar(sideB, rb.documentId, "B", "b.rad3d", 1, 100);
    auto l1 = store.list();
    check(l1.size() == 2 && l1[0].documentId == ra.documentId && l1[1].documentId == rb.documentId &&
              l1[0].savedUnix == 200 && l1[1].savedUnix == 100,
          "list() sorts candidates by savedUnix descending");

    writeSidecar(sideA, ra.documentId, "A", "a.rad3d", 1, 150);
    writeSidecar(sideB, rb.documentId, "B", "b.rad3d", 1, 150);
    auto l2 = store.list();
    auto low = std::min(ra.documentId, rb.documentId);
    auto high = std::max(ra.documentId, rb.documentId);
    check(l2.size() == 2 && l2[0].documentId == low && l2[1].documentId == high &&
              l2[0].savedUnix == 150 && l2[1].savedUnix == 150,
          "list() breaks savedUnix ties by document id ascending");

    std::filesystem::create_directories(root / L"folder.rad3d");
    std::filesystem::create_directories(root / L"folder.rad3d" / L"nested.rad3d");
    std::ofstream(root / L"staging.rad3d.tmp") << "x";
    std::ofstream(root / L"notes.txt") << "x";
    std::ofstream(root / L"orphan.rad3d.bak") << "x";
    auto l3 = store.list();
    check(l3.size() == 2 && l3[0].documentId == low && l3[1].documentId == high,
          "list() ignores directories, .bak files, temp files and unrelated files");

    std::ofstream(root / L"stray name.rad3d") << "not an archive";
    auto l4 = store.list();
    bool sawStray = false;
    for (const auto& record : l4)
        if (record.documentId == "stray name")
            sawStray = !record.valid && !record.error.empty() && !record.backupAvailable;
    check(l4.size() == 3 && sawStray, "list() lists any *.rad3d file keyed by its stem and flags it invalid");
}

void testMismatch(const files::Path& base) {
    auto root = base / L"mismatch";
    recovery::Store store(root);
    Document a;
    a.add(L"A件", Solid::box(1, 1, 1));
    auto ra = store.save(a, L"a.rad3d", L"A");
    auto aSnap = root / (wideId(ra.documentId) + L".rad3d");
    auto fake = root / L"candidate-B.rad3d";

    // A real snapshot for document id "candidate-B" with a valid backup of rev4.
    Document c = Document::restore(Document::Bodies{{1, L"C件", Solid::box(3, 3, 3), true},
                                                    {2, L"C件二", Solid::box(1, 1, 2), true}},
                                   3, {}, 1, "candidate-B", 4);
    store.save(c, L"c.rad3d", L"C 第一版");
    c.rename(1, L"C件改");
    auto rc = store.save(c, L"c.rad3d", L"C 第二版");
    check(rc.revision == 5 && rc.backupAvailable && std::filesystem::exists(beside(fake, L".bak")),
          "mismatch fixture: candidate-B has rev5 primary and rev4 backup");

    // Replace only the primary with another document's snapshot: its id is wrong,
    // while the backup still belongs to candidate-B.
    std::filesystem::copy_file(aSnap, fake, std::filesystem::copy_options::overwrite_existing);
    recovery::Record stranger;
    stranger.documentId = "candidate-X";
    stranger.snapshotPath = fake;
    stranger.valid = true;
    rejects([&] { store.load(stranger); },
            "load() rejects when neither primary nor backup matches the record documentId");
    recovery::Record record;
    record.documentId = "candidate-B";
    record.snapshotPath = fake;
    record.valid = true;
    auto viaBackup = store.load(record);
    check(viaBackup.documentId() == "candidate-B" && viaBackup.revision() == 4 &&
              viaBackup.bodies().size() == 2 && viaBackup.get(1).name == L"C件",
          "load() tries the backup when the primary snapshot has the wrong documentId");
}

void testSidecarFailure(const files::Path& base) {
    auto root = base / L"sidecar-failure";
    std::filesystem::create_directories(root);
    Document doc;
    doc.add(L"侧车失败件", Solid::box(2, 3, 4));
    // A directory at the sidecar path makes the sidecar's atomic rename fail.
    auto sidecar = root / (wideId(doc.documentId()) + L".json");
    std::filesystem::create_directories(sidecar);
    recovery::Store store(root);
    rejects([&] { store.save(doc, L"fail.rad3d", L"侧车写入失败"); },
            "save() throws when the sidecar cannot be written");
    auto snapshot = root / (wideId(doc.documentId()) + L".rad3d");
    check(files::inspect(snapshot).valid && files::inspect(snapshot).revision == 1,
          "snapshot remains valid after a failed sidecar write");
    auto listed = store.list();
    check(listed.size() == 1 && listed[0].documentId == doc.documentId() && listed[0].valid &&
              listed[0].revision == 1 && listed[0].title == L"恢复候选" &&
              listed[0].originalPath.empty() && listed[0].savedUnix > 0 && !listed[0].backupAvailable,
          "list() discovers the snapshot without a sidecar after the failure");
    auto loaded = store.load(listed[0]);
    check(loaded.documentId() == doc.documentId() && loaded.get(1).name == L"侧车失败件" &&
              approx(loaded.get(1).solid.metrics().volume_mm3, 24),
          "snapshot without a sidecar still loads with geometry");
    std::error_code ec;
    std::filesystem::remove_all(sidecar, ec);
}

#ifdef _WIN32
constexpr wchar_t childRootEnv[] = L"RAD3D_RECOVERY_TEST_CHILD_ROOT";
constexpr wchar_t childStageEnv[] = L"RAD3D_RECOVERY_TEST_CHILD_STAGE";

std::wstring getEnv(const wchar_t* name) {
    DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed <= 1) return {};
    std::wstring value(needed, L'\0');
    DWORD written = GetEnvironmentVariableW(name, value.data(), needed);
    if (written == 0 || written >= needed) return {};
    value.resize(written);
    return value;
}

void setEnv(const wchar_t* name, const std::wstring& value) {
    if (value.empty()) SetEnvironmentVariableW(name, nullptr);
    else SetEnvironmentVariableW(name, value.c_str());
}
#endif

// Runs inside the child rad3d_verify.exe process. Writes the autosave(s) and
// then kills the process immediately: no destructors, no unwinding, no cleanup.
[[noreturn]] void crashChild(const files::Path& root, int stage) {
    recovery::Store store(root);
    Document doc;
    doc.add(L"强杀样件", Solid::box(10, 20, 30));
    store.save(doc, L"example.rad3d", L"自动保存样件");
    if (stage >= 2) {
        doc.add(L"第二件", Solid::box(4, 5, 6, {100, 0, 0}));
        store.save(doc, L"example.rad3d", L"自动保存样件");
    }
#ifdef _WIN32
    TerminateProcess(GetCurrentProcess(), 77);
#endif
    std::_Exit(77);
}

#ifdef _WIN32
struct ChildResult {
    DWORD exitCode = 0;
    bool started = false;
};

// Launches this same executable as `rad3d_verify.exe recovery` with the test
// root passed through the environment, so no verify.cpp mode wiring is needed.
ChildResult runVerifyProcess(const files::Path& root, int stage) {
    wchar_t module[32768];
    DWORD length = GetModuleFileNameW(nullptr, module, 32768);
    if (length == 0 || length >= 32768) throw std::runtime_error("Cannot resolve the rad3d_verify executable path");
    std::wstring command = L"\"" + std::wstring(module, length) + L"\" recovery";
    auto oldRoot = getEnv(childRootEnv);
    auto oldStage = getEnv(childStageEnv);
    if (!SetEnvironmentVariableW(childRootEnv, root.c_str()))
        throw std::runtime_error("Cannot set the recovery child environment");
    SetEnvironmentVariableW(childStageEnv, std::to_wstring(stage).c_str());
    std::vector<wchar_t> mutableCommand(command.begin(), command.end());
    mutableCommand.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    BOOL created = CreateProcessW(nullptr, mutableCommand.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                                  nullptr, nullptr, &startup, &process);
    DWORD creationError = GetLastError();
    setEnv(childRootEnv, oldRoot);
    setEnv(childStageEnv, oldStage);
    if (!created)
        throw std::runtime_error("Cannot start recovery child process (Win32 error " + std::to_string(creationError) + ")");
    CloseHandle(process.hThread);
    DWORD waited = WaitForSingleObject(process.hProcess, 60000);
    DWORD exitCode = 0;
    bool exited = waited == WAIT_OBJECT_0 && GetExitCodeProcess(process.hProcess, &exitCode);
    if (!exited) TerminateProcess(process.hProcess, 99);
    CloseHandle(process.hProcess);
    if (waited == WAIT_TIMEOUT) throw std::runtime_error("Recovery child process did not exit within 60 seconds");
    if (!exited) throw std::runtime_error("Cannot read the recovery child exit code");
    return {exitCode, true};
}

void testHardKill(const files::Path& base) {
    auto root = base / L"hard-kill";
    auto result = runVerifyProcess(root, 1);
    check(result.exitCode == 77, "child rad3d_verify.exe was hard-terminated with exit code 77 after autosave");
    recovery::Store store(root);
    auto listed = store.list();
    check(listed.size() == 1, "a brand-new Store lists the candidate left by the killed process");
    const auto rec = listed[0];
    check(rec.valid && rec.error.empty() && !rec.backupAvailable && validId(rec.documentId),
          "hard-kill candidate is valid with a generated id and no backup yet");
    check(rec.title == L"自动保存样件" && rec.originalPath == files::Path(L"example.rad3d") && rec.revision == 1,
          "hard-kill candidate carries the sidecar title, path and revision");
    check(rec.savedUnix > 0 && std::filesystem::exists(rec.snapshotPath) &&
              std::filesystem::exists(root / (wideId(rec.documentId) + L".json")),
          "snapshot and sidecar are on disk after the kill");
    auto loaded = store.load(rec);
    check(loaded.documentId() == rec.documentId && loaded.revision() == 1 && loaded.bodies().size() == 1,
          "new Store load() restores the killed process's document");
    check(loaded.get(1).name == L"强杀样件", "recovered body keeps its Chinese name");
    auto metrics = loaded.get(1).solid.metrics();
    check(metrics.solid_count == 1 && approx(metrics.volume_mm3, 6000) && approx(metrics.size_mm[0], 10) &&
              approx(metrics.size_mm[1], 20) && approx(metrics.size_mm[2], 30),
          "recovered geometry is the 10x20x30 box (volume 6000)");
    bool staging = false;
    for (const auto& entry : std::filesystem::directory_iterator(root))
        if (entry.path().filename().wstring().ends_with(L".tmp")) staging = true;
    check(!staging, "hard kill after save left no temporary staging files");
}

void testHardKillTwice(const files::Path& base) {
    auto root = base / L"hard-kill-twice";
    auto result = runVerifyProcess(root, 2);
    check(result.exitCode == 77, "second child was hard-terminated with exit code 77 after two autosaves");
    recovery::Store store(root);
    auto listed = store.list();
    check(listed.size() == 1 && listed[0].valid && listed[0].revision == 2 && listed[0].backupAvailable,
          "after kill, a new Store lists rev2 with backupAvailable");
    const auto rec = listed[0];
    auto current = store.load(rec);
    check(current.documentId() == rec.documentId && current.revision() == 2 && current.bodies().size() == 2,
          "rev2 autosave recovered from the primary snapshot");
    check(approx(current.get(1).solid.metrics().volume_mm3, 6000) && approx(current.get(2).solid.metrics().volume_mm3, 120),
          "rev2 recovery keeps both bodies' geometry");
    {
        std::ofstream out(rec.snapshotPath, std::ios::binary | std::ios::trunc);
        out << "torn primary after hard kill";
    }
    check(!files::inspect(rec.snapshotPath).valid && files::inspect(beside(rec.snapshotPath, L".bak")).valid,
          "primary snapshot torn while the backup remains valid");
    recovery::Store fresh(root);
    auto after = fresh.list();
    check(after.size() == 1 && after[0].valid && after[0].backupAvailable && after[0].revision == 1 &&
              after[0].documentId == rec.documentId,
          "new Store lists rev1 from backup with backupAvailable after tearing the primary");
    check(after[0].title == L"自动保存样件" && after[0].savedUnix == rec.savedUnix,
          "backup-backed hard-kill candidate keeps sidecar metadata");
    auto previous = fresh.load(after[0]);
    check(previous.documentId() == rec.documentId && previous.revision() == 1 && previous.bodies().size() == 1 &&
              previous.get(1).name == L"强杀样件",
          "backup fallback returns the rev1 document from before the second autosave");
    auto metrics = previous.get(1).solid.metrics();
    check(approx(metrics.volume_mm3, 6000) && approx(metrics.size_mm[0], 10) && approx(metrics.size_mm[1], 20) &&
              approx(metrics.size_mm[2], 30),
          "rev1 backup geometry is the original 10x20x30 box");
    auto old = fresh.load(rec);
    check(old.revision() == 1 && old.bodies().size() == 1,
          "load() with the rev2 record falls back to the rev1 backup");
}
#endif
}

// Child entry for the optional argv wiring in tests/core/verify.cpp:
//   rad3d_verify.exe recovery_child <root>
// Writes one rev1 autosave under <root> and kills the process with code 77.
void recoveryCrashChild(const std::string& root) {
    if (root.empty()) std::_Exit(1);
    crashChild(files::Path(root), 1);
}

void verifyRecovery() {
#ifdef _WIN32
    {
        auto childRoot = getEnv(childRootEnv);
        if (!childRoot.empty()) {
            auto stageText = getEnv(childStageEnv);
            int stage = stageText == L"2" ? 2 : 1;
            SetEnvironmentVariableW(childRootEnv, nullptr);
            SetEnvironmentVariableW(childStageEnv, nullptr);
            crashChild(files::Path(childRoot), stage);
        }
    }
#endif
    TempRoot temp;
    const auto& base = temp.path;
    testIdsAndRoot(base);
    testEmptyList(base);
    testRoundTrip(base);
    testBackupCycle(base);
    testSidecarTolerance(base);
    testCorruptSnapshots(base);
    testDiscard(base);
    testInvalidIdSave(base);
    testExplicitId(base);
    testOldV3(base);
    testOrdering(base);
    testMismatch(base);
    testSidecarFailure(base);
#ifdef _WIN32
    testHardKill(base);
    testHardKillTwice(base);
#endif
    std::cout << "recovery checks passed: " << passCount << std::endl;
}
