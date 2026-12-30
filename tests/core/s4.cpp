// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/document.hpp>
#include <rad3d/files.hpp>
#include "archive.hpp"

#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <system_error>
#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

using namespace rad3d;

namespace {
void check(bool ok,const char* what) {
    if (!ok) throw std::runtime_error(what);
    std::cout<<"PASS "<<what<<std::endl;
}
std::string bytes(const files::Path& path) {
    std::ifstream in(path,std::ios::binary);
    return {std::istreambuf_iterator<char>(in),{}};
}
bool rejected(const auto& action) {
    try { action(); } catch (const std::exception&) { return true; }
    return false;
}
files::Path backup(const files::Path& path) {
    auto b=path;
    b+=L".bak";
    return b;
}
}

void verifyS4() {
    using files::SaveOptions;
    Document a,b;
    check(!a.documentId().empty() && !b.documentId().empty() && a.documentId()!=b.documentId() &&
          a.revision()==0 && b.revision()==0,"S4 documents get unique identities and revision zero");
    a.add(L"A",Solid::box(10,10,10));
    check(a.revision()==1,"S4 commit increments revision");
    a.undo();
    check(a.revision()==2,"S4 undo increments revision");
    a.redo();
    check(a.revision()==3,"S4 redo increments revision");
    a.rename(1,L"B");
    check(a.revision()==4 && a.documentId()==a.documentId(),"S4 rename increments revision");
    auto copy=a;
    check(copy.documentId()==a.documentId() && copy.revision()==a.revision(),"S4 document snapshot keeps identity");
    auto restored=Document::restore(a.bodies(),a.nextBodyId(),a.sketches(),a.nextSketchId(),a.documentId(),a.revision());
    check(restored.documentId()==a.documentId() && restored.revision()==a.revision() &&
          restored.get(1).name==a.get(1).name,"S4 restore keeps identity and revision");

    files::Path dir=L"s4-files";
    std::error_code ec;
    std::filesystem::remove_all(dir,ec);
    std::filesystem::create_directories(dir);
    auto path=dir/L"guarded.rad3d";
    auto state=files::inspect(path);
    check(!state.exists && !state.valid,"S4 inspect missing file");

    Document d;
    d.add(L"底座",Solid::box(20,10,5));
    auto receipt=files::save(d,path);
    check(receipt.revision==1 && receipt.documentId==d.documentId() && !receipt.backupWritten &&
          !std::filesystem::exists(backup(path)),"S4 first save has no backup");
    auto info=files::inspect(path);
    check(info.exists && info.valid && info.schemaVersion==23 && info.documentId==d.documentId() &&
          info.revision==1 && info.bytes==bytes(path).size(),"S4 inspect reads v23 manifest");
    auto reopened=files::open(path);
    check(reopened.documentId()==d.documentId() && reopened.revision()==1 &&
          reopened.bodies().size()==1,"S4 saved v23 identity and revision reopen");

    d.add(L"凸台",Solid::box(5,5,5,{10,0,5}));
    SaveOptions guarded;
    guarded.expectedRevision=1;
    guarded.expectedDocumentId=d.documentId();
    receipt=files::save(d,path,guarded);
    check(receipt.revision==2 && receipt.backupWritten && std::filesystem::exists(backup(path)) &&
          files::inspect(backup(path)).valid && files::inspect(backup(path)).revision==1,
          "S4 guarded save keeps previous valid revision as backup");
    auto currentBytes=bytes(path);
    auto backupBytes=bytes(backup(path));
    check(files::inspect(path).revision==2 && files::inspect(path).documentId==d.documentId(),
          "S4 guarded save advances file revision");

    auto stale=files::open(backup(path)); // same identity, revision 1
    SaveOptions staleOptions;
    staleOptions.expectedRevision=1;
    staleOptions.expectedDocumentId=stale.documentId();
    check(rejected([&]{files::save(stale,path,staleOptions);}) && bytes(path)==currentBytes &&
          files::inspect(path).revision==2,"S4 stale revision writer is rejected without touching newer file");
    SaveOptions wrongDocument;
    wrongDocument.expectedRevision=2;
    wrongDocument.expectedDocumentId=Document{}.documentId();
    check(rejected([&]{files::save(d,path,wrongDocument);}) && bytes(path)==currentBytes,
          "S4 different document id is rejected without overwriting");
    SaveOptions collide;
    collide.mustNotExist=true;
    check(rejected([&]{files::save(d,path,collide);}) && bytes(path)==currentBytes,
          "S4 mustNotExist rejects an existing project name");

    auto newest=files::open(path);
    newest.add(L"第三件",Solid::box(3,3,3,{30,0,0}));
    SaveOptions next;
    next.expectedRevision=2;
    next.expectedDocumentId=newest.documentId();
    receipt=files::save(newest,path,next);
    check(receipt.revision==3 && files::inspect(path).revision==3 &&
          files::inspect(backup(path)).revision==2,"S4 second guarded save rotates backup and revision");
    check(files::open(backup(path)).bodies().size()==2,"S4 backup holds previous geometry");

    // Writing into a missing directory or with a blocked backup fails and
    // leaves the last valid project untouched.
    auto missing=dir/L"no-such-dir"/L"x.rad3d";
    check(rejected([&]{files::save(newest,missing);}) && !std::filesystem::exists(missing),
          "S4 missing destination directory fails");
    auto blockedBackup=dir/L"blocked.rad3d";
    files::save(newest,blockedBackup);
    std::filesystem::create_directory(backup(blockedBackup));
    auto beforeBlocked=bytes(blockedBackup);
    check(rejected([&]{files::save(newest,blockedBackup);}) && bytes(blockedBackup)==beforeBlocked &&
          files::inspect(blockedBackup).valid,"S4 failed backup write leaves destination untouched");
    std::filesystem::remove_all(backup(blockedBackup));

#if defined(_WIN32) || defined(__APPLE__)
    auto lockedPath=dir/L"locked.rad3d";
    files::save(newest,lockedPath);
#ifdef _WIN32
    auto held=CreateFileW((lockedPath.wstring()+L".lock").c_str(),GENERIC_READ|GENERIC_WRITE,0,
                          nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    check(held!=INVALID_HANDLE_VALUE,"S4 acquire save lock for contention test");
#else
    int held=::open((lockedPath.string()+".lock").c_str(),O_RDWR);
    check(held>=0 && ::flock(held,LOCK_EX|LOCK_NB)==0,"S4 acquire Apple save lock");
#endif
    auto beforeLocked=bytes(lockedPath);
    check(rejected([&]{files::save(newest,lockedPath);}) && bytes(lockedPath)==beforeLocked,
          "S4 concurrent writer lock rejects with destination intact");
#ifdef _WIN32
    CloseHandle(held);
#else
    ::close(held);
#endif
    files::save(newest,lockedPath);
#endif

    auto corrupt=dir/L"corrupt.rad3d";
    files::save(newest,corrupt);
    {
        std::fstream out(corrupt,std::ios::binary|std::ios::in|std::ios::out);
        out.seekp(40);
        out.put(char(0x5a));
    }
    auto corruptBytes=bytes(corrupt);
    check(!files::inspect(corrupt).valid && files::inspect(corrupt).exists,
          "S4 corrupt project inspect reports invalid");
    check(rejected([&]{files::open(corrupt);}),"S4 corrupt project cannot be opened");
    SaveOptions corruptGuard;
    corruptGuard.expectedRevision=0;
    corruptGuard.expectedDocumentId=newest.documentId();
    check(rejected([&]{files::save(newest,corrupt,corruptGuard);}) && bytes(corrupt)==corruptBytes,
          "S4 guarded save refuses to overwrite unreadable file");
    auto future=dir/L"future.rad3d";
    std::ofstream(future,std::ios::binary)<<archive::pack({
        {"manifest.json",R"({"schemaVersion":999,"units":"mm","nextId":1,"objects":[]})"}});
    auto futureBytes=bytes(future);
    check(!files::inspect(future).valid,"S4 future schema is reported invalid");
    check(rejected([&]{files::open(future);}) && bytes(future)==futureBytes,
          "S4 future schema cannot be opened or overwritten by open");

    files::writeAtomic(dir/L"atomic.txt","first");
    files::writeAtomic(dir/L"atomic.txt","second");
    check(bytes(dir/L"atomic.txt")=="second","S4 writeAtomic replaces metadata atomically");
    std::cout<<"S4 document revision="<<newest.revision()<<" backup_revision="
             <<files::inspect(backup(path)).revision<<" stale_writer=blocked"<<std::endl;
}
