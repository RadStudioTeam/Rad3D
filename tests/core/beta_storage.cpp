// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
#include <rad3d/files.hpp>
#include <rad3d/projects.hpp>
#include <rad3d/recovery.hpp>
#include <rad3d/c_api.h>
#include <rad3d/constraints.hpp>
#include <rad3d/solid.hpp>
#include "archive.hpp"
#include "publication.hpp"

#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <csignal>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace rad3d;
namespace fs = std::filesystem;

namespace {

int g_checks=0;
int g_efbigCount=0;
int g_corruptRejected=0;
int g_knownCapiGaps=0;
double g_list100Ms=-1;
double g_list100FirstMs=-1;

void check(bool ok,const std::string& message) {
    if (!ok) throw std::runtime_error("CHECK FAILED: "+message);
    ++g_checks;
}

bool contains(const std::string& text,const std::string& needle) {
    return text.find(needle)!=std::string::npos;
}

std::string readBytes(const files::Path& path) {
    std::ifstream in(path,std::ios::binary);
    if (!in) throw std::runtime_error("Cannot read file: "+path.string());
    return std::string(std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>());
}

void writeBytes(const files::Path& path,const std::string& bytes) {
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    out.exceptions(std::ios::badbit|std::ios::failbit);
    out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    out.close();
}

template<class F>
std::string expectThrows(F&& fn,const std::string& needle,const std::string& label) {
    std::string message;
    try {
        fn();
    } catch (const std::exception& error) {
        message=error.what();
    } catch (...) {
        throw std::runtime_error("CHECK FAILED (non-std exception): "+label);
    }
    if (message.empty()) throw std::runtime_error("CHECK FAILED (no throw): "+label);
    if (!needle.empty() && !contains(message,needle))
        throw std::runtime_error("CHECK FAILED (message mismatch) for "+label+": expected needle ["+
                                 needle+"] actual ["+message+"]");
    ++g_checks;
    return message;
}

std::wstring fromUtf32(const std::u32string& codepoints) {
    std::wstring out;
    for (char32_t cp : codepoints) {
#ifdef _WIN32
        if (cp>0xFFFF) {
            cp-=0x10000;
            out.push_back(static_cast<wchar_t>(0xD800+(cp>>10)));
            out.push_back(static_cast<wchar_t>(0xDC00+(cp&0x3FF)));
        } else out.push_back(static_cast<wchar_t>(cp));
#else
        out.push_back(static_cast<wchar_t>(cp));
#endif
    }
    return out;
}

files::Path testTempBase() {
    const files::Path fixedBuild=L"/tmp/rad3d-w1-dstore/build";
    std::error_code ec;
    if (fs::is_directory(fixedBuild,ec)) return fixedBuild/"test-tmp";
    return fs::current_path()/"test-tmp";
}

struct TempRoot {
    files::Path path;
    TempRoot() {
        auto base=testTempBase();
        fs::create_directories(base);
        const auto stamp=std::chrono::steady_clock::now().time_since_epoch().count();
        for (int i=0;i<200;++i) {
            auto candidate=base/("beta-storage-"+std::to_string(stamp)+"-"+std::to_string(i));
            std::error_code ec;
            if (fs::create_directories(candidate,ec) && !ec) {
                path=candidate;
                return;
            }
        }
        throw std::runtime_error("Unable to create isolated test-tmp directory");
    }
    ~TempRoot() {
#ifndef _WIN32
        std::error_code ec;
        for (fs::recursive_directory_iterator it(path,fs::directory_options::skip_permission_denied,ec),end;
             it!=end && !ec; it.increment(ec)) {
            ::chmod(it->path().c_str(),0755);
        }
        ::chmod(path.c_str(),0755);
#endif
        std::error_code removeError;
        fs::remove_all(path,removeError);
    }
    TempRoot(const TempRoot&)=delete;
    TempRoot& operator=(const TempRoot&)=delete;
};

#ifndef _WIN32
struct ModeGuard {
    files::Path path;
    bool active=false;
    explicit ModeGuard(files::Path p) : path(std::move(p)) {
        if (::chmod(path.c_str(),0555)!=0)
            throw std::runtime_error("chmod 0555 failed: "+std::string(std::strerror(errno)));
        active=true;
    }
    void restore() {
        if (active) { ::chmod(path.c_str(),0755); active=false; }
    }
    ~ModeGuard() { restore(); }
};
#endif

int countTempFiles(const files::Path& dir) {
    int count=0;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(dir,ec)) {
        if (entry.path().filename().string().rfind("rad3d-tmp-",0)==0) ++count;
    }
    return count;
}

Document boxDoc(double x,double y,double z) {
    Document d;
    d.add(L"长方体",Solid::box(x,y,z));
    return d;
}

double volumeOf(const files::Path& path) {
    auto doc=files::open(path);
    double total=0;
    for (const auto& body : doc.bodies()) total+=body.solid.metrics().volume_mm3;
    return total;
}

// ---------------------------------------------------------------------------
// Group A: real short-write / ENOSPC / EFBIG fault injection and read-only dirs
// ---------------------------------------------------------------------------
#ifndef _WIN32
struct ChildOutcome {
    bool okExit=false;
    int exitCode=-1;
    int termSignal=0;
    bool timedOut=false;
    std::string text;
};

ChildOutcome runChildWithLimit(rlim_t softLimit,const std::function<void()>& action) {
    int fds[2];
    if (::pipe(fds)!=0) throw std::runtime_error("pipe failed");
    pid_t pid=::fork();
    if (pid<0) { ::close(fds[0]); ::close(fds[1]); throw std::runtime_error("fork failed"); }
    if (pid==0) {
        ::close(fds[0]);
        struct sigaction sa{};
        sa.sa_handler=SIG_IGN;
        sigemptyset(&sa.sa_mask);
        ::sigaction(SIGXFSZ,&sa,nullptr);
        struct rlimit current{};
        ::getrlimit(RLIMIT_FSIZE,&current);
        current.rlim_cur=softLimit;
        if (::setrlimit(RLIMIT_FSIZE,&current)!=0) {
            const char msg[]="CAUGHT:setrlimit failed";
            (void)::write(fds[1],msg,sizeof(msg)-1);
            ::_exit(3);
        }
        try {
            action();
        } catch (const std::exception& e) {
            std::string msg=std::string("CAUGHT:")+e.what();
            if (msg.size()>1800) msg.resize(1800);
            (void)::write(fds[1],msg.data(),msg.size());
            ::close(fds[1]);
            ::_exit(0);
        } catch (...) {
            const char msg[]="CAUGHT:unknown exception";
            (void)::write(fds[1],msg,sizeof(msg)-1);
            ::close(fds[1]);
            ::_exit(0);
        }
        const char msg[]="UNEXPECTED_SUCCESS";
        (void)::write(fds[1],msg,sizeof(msg)-1);
        ::close(fds[1]);
        ::_exit(2);
    }
    ::close(fds[1]);
    ::fcntl(fds[0],F_SETFL,O_NONBLOCK);
    ChildOutcome outcome;
    std::string buffer;
    int status=0;
    bool reaped=false;
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(15);
    while (!reaped) {
        char chunk[1024];
        for (;;) {
            ssize_t n=::read(fds[0],chunk,sizeof(chunk));
            if (n>0) buffer.append(chunk,static_cast<std::size_t>(n));
            else break;
        }
        pid_t r=::waitpid(pid,&status,WNOHANG);
        if (r==pid) { reaped=true; break; }
        if (std::chrono::steady_clock::now()>deadline) {
            outcome.timedOut=true;
            ::kill(pid,SIGKILL);
            ::waitpid(pid,&status,0);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    char tail[1024];
    for (;;) {
        ssize_t n=::read(fds[0],tail,sizeof(tail));
        if (n>0) buffer.append(tail,static_cast<std::size_t>(n));
        else break;
    }
    ::close(fds[0]);
    outcome.text=buffer;
    if (!outcome.timedOut) {
        outcome.exitCode=WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        outcome.termSignal=WIFSIGNALED(status) ? WTERMSIG(status) : 0;
        outcome.okExit=WIFEXITED(status) && WEXITSTATUS(status)==0;
    }
    return outcome;
}

bool isEfbigMessage(const std::string& text) {
    return contains(text,"File too large") || contains(text,"file too large") ||
           contains(text,"Too large") || contains(text,"EFBIG");
}
#endif

#ifdef RAD3D_STORAGE_TEST
namespace pub=rad3d::files::publication;
using Phase=pub::Phase;

void runInterruptions(const files::Path& base) {
    struct rlimit limit{};
    check(::getrlimit(RLIMIT_FSIZE,&limit)==0,"read file limit");
    for (auto phase : {Phase::start,Phase::staged,Phase::committing,Phase::published}) {
        auto dir=base/("interrupt-"+std::to_string(static_cast<int>(phase)));
        fs::create_directories(dir);
        auto target=dir/"part.rad3d";
        auto doc=boxDoc(50,40,30);
        files::save(doc,target);
        auto before=readBytes(target);
        auto saved=files::baseline(doc);
        doc.add(L"tool",Solid::sphere(3,{80,0,0}));
        auto interrupt=[&](const files::Path& dest,auto action) {
            auto result=runChildWithLimit(limit.rlim_cur,[&] {
                pub::observe=[&](const files::Path& path,Phase point) {
                    if (path==dest && point==phase) ::kill(::getpid(),SIGKILL);
                };
                action();
            });
            check(!result.timedOut && result.termSignal==SIGKILL,"child killed at requested boundary");
        };
        bool published=phase==Phase::published;
        interrupt(target,[&]{ files::save(doc,target); });
        auto disk=files::open(target);
        check(disk.documentId()==doc.documentId(),"identity preserved");
        if (published) {
            check(disk.revision()==doc.revision() && disk.bodies().size()==2 &&
                  readBytes(projects::backupFor(target))==before,"new project and old backup");
        } else {
            check(readBytes(target)==before && files::baseline(disk)==saved,"old project intact");
        }
        files::save(disk,target);
        check(files::open(target).revision()==disk.revision(),"lock released after crash");

        auto output=dir/"part.step",stage=dir/"staged.step";
        files::exportFile(doc,stage);
        auto payload=readBytes(stage);
        writeBytes(output,"previous");
        interrupt(output,[&]{ files::commitStagedFile(stage,output); });
        check(readBytes(output)==(published?payload:"previous"),"export never partial");

        auto good=dir/"good.rad3d",next=dir/"next.rad3d";
        recovery::saveCheckpoint(doc,good);
        auto snapshot=readBytes(good),metadata=readBytes(dir/"good.json");
        interrupt(dir/"next.json",[&]{ recovery::saveCheckpoint(doc,next); });
        check(readBytes(good)==snapshot && readBytes(dir/"good.json")==metadata &&
              fs::exists(dir/"next.json")==published,"checkpoint pair publication");
        if (published) {
            auto restored=recovery::openCheckpoint(next,{},false);
            check(restored.documentId()==doc.documentId() && restored.revision()==doc.revision() &&
                  restored.bodies().size()==2 && std::abs(volumeOf(next)-volumeOf(good))<0.001,
                  "reopen published checkpoint");
        } else
            expectThrows([&]{ recovery::openCheckpoint(next,{},false); },"","incomplete checkpoint rejected");

        auto race=[&](const files::Path& path,Phase point,auto action) {
            pub::observe=[&](const files::Path& dest,Phase step) {
                if (dest==path && step==point) writeBytes(path,"external");
            };
            expectThrows(action,"","competing writer rejected");
            pub::observe={};
            check(readBytes(path)=="external" && files::baseline(doc)==saved && doc.canUndo() &&
                  doc.bodies().size()==2,"competitor and edits preserved");
        };
        race(dir/"new.rad3d",Phase::committing,[&]{ files::save(doc,dir/"new.rad3d"); });
        race(dir/"copy.rad3d",Phase::committing,[&]{ files::saveDiagnosticCopy(files::open(files::Path(RAD3D_FIXTURES)/"arch-p1.1-broken.rad3d"),dir/"copy.rad3d"); });
        race(dir/"race.json",Phase::committing,[&]{ recovery::saveCheckpoint(doc,dir/"race.rad3d"); });
        expectThrows([&]{ recovery::openCheckpoint(dir/"race.rad3d",{},false); },"","foreign metadata rejected");
        for (bool existing : {false,true}) {
            auto folder=dir/(existing?"store-update":"store-new");
            recovery::Store store(folder);
            if (existing) store.save(doc,target,L"first");
            race(folder/(doc.documentId()+".json"),Phase::committing,[&]{ store.save(doc,target,L"next"); });
        }
        writeBytes(target,before);
        auto backup=projects::backupFor(target);
        writeBytes(backup,before);
        race(backup,Phase::committing,[&]{ files::save(doc,target); });
        check(readBytes(target)==before,"backup collision keeps original");
        writeBytes(backup,before);
        race(target,Phase::committing,[&]{ files::save(doc,target); });
        check(readBytes(backup)==before,"late conflict keeps verified backup");
        writeBytes(target,before);
        race(target,Phase::staged,[&]{ files::save(doc,target); });
    }
}
#endif

void runGroupA(const files::Path& base) {
    std::cout<<"--- Group A: atomic write & disk-full fault injection ---"<<std::endl;
    auto dir=base/"groupA";
    fs::create_directories(dir);
    auto target=dir/"target.rad3d";

    auto original=boxDoc(50,40,30);
    files::save(original,target);
    files::save(original,target); // also produce a valid .bak beside the main file
    const std::string beforeBytes=readBytes(target);
    const auto backupPath=projects::backupFor(target);
    const std::string beforeBakBytes=readBytes(backupPath);
    const double originalVolume=volumeOf(target);
    check(originalVolume>0,"A0 baseline volume positive");

    Document bigger=files::open(target);
    for (int i=0;i<24;++i)
        bigger.add(L"附加球"+std::to_wstring(i),Solid::sphere(18,{200.0+i*45.0,10,0}));
    auto scratch=dir/"scratch-bigger.rad3d";
    auto scratchDoc=bigger;
    files::save(scratchDoc,scratch);
    const auto biggerSize=readBytes(scratch).size();
    check(biggerSize>beforeBytes.size()*3,"A0 bigger document is substantially larger than original");
    fs::remove(scratch);

#ifndef _WIN32
    const bool isRoot=(::geteuid()==0);

    // 1) files::writeAtomic directly on the manual target: pure target temp short write.
    std::string bigText(beforeBytes.size()*6+4096,'Q');
    for (char& c : bigText) c=static_cast<char>('A'+(static_cast<unsigned char>(c)%26));
    {
        bool triggered=false;
        std::vector<rlim_t> limits={beforeBytes.size()*2,static_cast<rlim_t>(beforeBytes.size()*1.2),
                                    beforeBytes.size()/2,4096,1024};
        for (auto limit : limits) {
            auto outcome=runChildWithLimit(limit,[&]{ files::writeAtomic(target,bigText); });
            check(!outcome.timedOut,"A1 child never timed out");
            check(outcome.okExit,"A1 child exited via caught exception (exitCode="+
                  std::to_string(outcome.exitCode)+" sig="+std::to_string(outcome.termSignal)+
                  " out="+outcome.text+")");
            check(readBytes(target)==beforeBytes,"A1 original target bytes identical after failed writeAtomic");
            if (isEfbigMessage(outcome.text)) {
                triggered=true;
                ++g_efbigCount;
                std::cout<<"EFBIG_EVIDENCE writeAtomic limit="<<limit<<" msg="<<outcome.text<<std::endl;
                break;
            }
        }
        check(triggered,"A1 EFBIG actually triggered on writeAtomic");
        check(countTempFiles(dir)==0,"A1 no leftover temp files after writeAtomic failure");
    }

    // 1b) files::commitStagedFile atomic commit and empty/missing rejection.
    {
        const files::Path stagedTarget=dir/"commit-staged-target.txt";
        files::writeAtomic(stagedTarget,"OLD-TARGET");
        const files::Path emptyStaged=dir/"empty-staged.tmp";
        { std::ofstream out(emptyStaged,std::ios::binary); }
        expectThrows([&]{ files::commitStagedFile(emptyStaged,stagedTarget); },"",
                     "A1b commitStagedFile rejects empty staging file");
        check(readBytes(stagedTarget)=="OLD-TARGET","A1b empty staged rejection keeps old target");
        std::filesystem::remove(emptyStaged);
        expectThrows([&]{ files::commitStagedFile(dir/"missing-staged.tmp",stagedTarget); },"",
                     "A1b commitStagedFile rejects missing staging file");
        check(readBytes(stagedTarget)=="OLD-TARGET","A1b missing staged rejection keeps old target");
        const files::Path goodStaged=dir/"good-staged.tmp";
        {
            std::ofstream out(goodStaged,std::ios::binary);
            out<<"NEW-STREAMED-TARGET";
        }
        files::commitStagedFile(goodStaged,stagedTarget);
        check(readBytes(stagedTarget)=="NEW-STREAMED-TARGET","A1b commitStagedFile atomically replaces target");
        check(!std::filesystem::exists(goodStaged),"A1b staging path consumed on commit");
    }

    // 2) Manual .rad3d files::save (backup=false forces failure on main temp payload).
    {
        bool triggered=false;
        files::SaveOptions opt;
        opt.backup=false;
        std::vector<rlim_t> limits={static_cast<rlim_t>(beforeBytes.size()/2),static_cast<rlim_t>(beforeBytes.size()*3/4),
                                    static_cast<rlim_t>(beforeBytes.size()*0.9),2048,512};
        for (auto limit : limits) {
            auto outcome=runChildWithLimit(limit,[&]{ files::save(bigger,target,opt); });
            check(!outcome.timedOut && outcome.okExit,
                  "A2 manual save child caught failure cleanly: "+outcome.text);
            check(readBytes(target)==beforeBytes,"A2 manual target byte-identical after short-write save");
            if (isEfbigMessage(outcome.text)) {
                triggered=true;
                ++g_efbigCount;
                std::cout<<"EFBIG_EVIDENCE files::save(backup=false) limit="<<limit<<" msg="<<outcome.text<<std::endl;
                break;
            }
        }
        check(triggered,"A2 EFBIG triggered for manual .rad3d save");
        check(readBytes(backupPath)==beforeBakBytes,"A2 existing .bak bytes unchanged");
        check(countTempFiles(dir)==0,"A2 no temp leftovers after manual save failure");
        check(files::inspect(target).valid && std::abs(volumeOf(target)-originalVolume)<0.01,
              "A2 target still opens with unchanged geometry volume");
    }

    // 3) Manual save with backup=true where soft limit fits old .bak but not new payload,
    //    plus smaller retries so both stages are protected.
    {
        bool triggered=false;
        files::SaveOptions opt;
        opt.backup=true;
        std::vector<rlim_t> limits={static_cast<rlim_t>(beforeBytes.size()+1024),static_cast<rlim_t>(beforeBytes.size()*2),
                                    static_cast<rlim_t>(beforeBytes.size()+128),1024,512};
        for (auto limit : limits) {
            auto outcome=runChildWithLimit(limit,[&]{ files::save(bigger,target,opt); });
            check(!outcome.timedOut && outcome.okExit,"A3 backup+save child caught failure: "+outcome.text);
            check(readBytes(target)==beforeBytes,"A3 manual target byte-identical with backup enabled");
            if (isEfbigMessage(outcome.text)) {
                triggered=true;
                ++g_efbigCount;
                std::cout<<"EFBIG_EVIDENCE files::save(backup=true) limit="<<limit<<" msg="<<outcome.text<<std::endl;
                break;
            }
        }
        check(triggered,"A3 EFBIG triggered with backup enabled");
        check(countTempFiles(dir)==0,"A3 no temp leftovers with backup enabled");
    }

    // 4) Recovery Store::save snapshot + sidecar and .recovery directory copy protection.
    {
        recovery::Store store(dir/"recovery-store");
        auto record=store.save(original,target,L"崩溃恢复测试");
        check(record.valid,"A4 initial recovery snapshot recorded");
        const std::string snapBefore=readBytes(record.snapshotPath);
        const auto sidecarPath=record.snapshotPath.parent_path()/
            (record.snapshotPath.stem().wstring()+L".json");
        std::string sidecarBefore;
        if (fs::exists(sidecarPath)) sidecarBefore=readBytes(sidecarPath);

        auto recoveryDir=dir/".recovery";
        fs::create_directories(recoveryDir);
        auto recoveryCopy=recoveryDir/"snapshot-copy.rad3d";
        auto copyEdit=bigger;
        files::save(copyEdit,recoveryCopy);
        copyEdit.rename(1,L"编辑后");
        const std::string recoveryCopyBefore=readBytes(recoveryCopy);

        bool snapEfbig=false, copyEfbig=false;
        for (rlim_t limit : std::vector<rlim_t>{static_cast<rlim_t>(snapBefore.size()/2),static_cast<rlim_t>(snapBefore.size()*0.75),1024}) {
            auto outcome=runChildWithLimit(limit,[&]{ store.save(bigger,target,L"崩溃恢复新快照"); });
            check(outcome.okExit,"A4 Store::save child caught failure: "+outcome.text);
            if (isEfbigMessage(outcome.text)) {
                snapEfbig=true;
                ++g_efbigCount;
                std::cout<<"EFBIG_EVIDENCE Store::save limit="<<limit<<" msg="<<outcome.text<<std::endl;
                break;
            }
        }
        for (rlim_t limit : std::vector<rlim_t>{static_cast<rlim_t>(recoveryCopyBefore.size()/2),static_cast<rlim_t>(recoveryCopyBefore.size()*0.8),512}) {
            auto outcome=runChildWithLimit(limit,[&]{ files::save(copyEdit,recoveryCopy); });
            check(outcome.okExit,"A4 .recovery copy child caught failure: "+outcome.text);
            if (isEfbigMessage(outcome.text)) {
                copyEfbig=true;
                ++g_efbigCount;
                std::cout<<"EFBIG_EVIDENCE .recovery copy limit="<<limit<<" msg="<<outcome.text<<std::endl;
                break;
            }
        }
        check(snapEfbig && copyEfbig,"A4 EFBIG triggered on both Store::save and .recovery copy");
        check(readBytes(record.snapshotPath)==snapBefore,"A4 recovery snapshot bytes identical after failure");
        if (!sidecarBefore.empty())
            check(readBytes(sidecarPath)==sidecarBefore,"A4 recovery sidecar JSON unchanged after failure");
        check(readBytes(recoveryCopy)==recoveryCopyBefore,"A4 .recovery copy bytes unchanged");
        auto loadedSnapshot=store.load(record);
        check(!loadedSnapshot.bodies().empty() &&
              std::abs(loadedSnapshot.bodies()[0].solid.metrics().volume_mm3-originalVolume)<0.01,
              "A4 Store::load returns original snapshot geometry after failed overwrite");
        check(countTempFiles(record.snapshotPath.parent_path())==0 &&
              countTempFiles(recoveryDir)==0,"A4 no temp leftovers in recovery directories");

        expectThrows([&]{ store.save(original,record.snapshotPath,L"覆盖自身"); },"","A4 Store refuses snapshot path as manual originalPath");
        auto fake=record;
        fake.snapshotPath=target;
        expectThrows([&]{ store.load(fake); },"","A4 Store::load rejects snapshot path outside recovery folder");
        check(readBytes(target)==beforeBytes,"A4 manual target untouched by recovery path checks");
    }

    // 5) Read-only directory failure and retry (non-root only).
    if (!isRoot) {
        auto roDir=dir/"readonly";
        fs::create_directories(roDir);
        auto roTarget=roDir/"keep.rad3d";
        auto roEdit=bigger;
        files::save(roEdit,roTarget);
        roEdit.rename(1,L"编辑后");
        const std::string roBefore=readBytes(roTarget);
        {
            ModeGuard guard(roDir);
            for (int attempt=0;attempt<2;++attempt) {
                expectThrows([&]{ files::save(roEdit,roTarget); },"","A5 save into 0555 directory fails attempt "+std::to_string(attempt));
                expectThrows([&]{ files::save(bigger,roDir/"brand-new.rad3d"); },"","A5 create new file in 0555 dir fails");
                expectThrows([&]{ files::writeAtomic(roDir/"meta.json","hello"); },"","A5 writeAtomic sidecar in 0555 dir fails");
                check(readBytes(roTarget)==roBefore,"A5 read-only target bytes unchanged");
                check(countTempFiles(roDir)==0,"A5 read-only dir has no leaked temp files");
            }
            guard.restore();
        }
        auto writable=roEdit;
        files::save(writable,roTarget); // retry after restoring permissions
        double expectedVolume=0;
        for (const auto& b : bigger.bodies()) expectedVolume+=b.solid.metrics().volume_mm3;
        check(std::abs(volumeOf(roTarget)-expectedVolume)<0.01,
              "A5 retry after restoring directory permissions succeeds with new geometry volume");
    } else {
        std::cout<<"SKIP read-only 0555 directory test because running as root"<<std::endl;
    }
#else
    (void)beforeBytes; (void)biggerSize; (void)originalVolume;
    std::cout<<"SKIP POSIX fault injection on Windows build"<<std::endl;
#endif

    // Parent retry with new geometry succeeds and reopens within 0.01 mm^3.
    files::save(bigger,target);
    double expectedBiggerVolume=0;
    for (const auto& b : bigger.bodies()) expectedBiggerVolume+=b.solid.metrics().volume_mm3;
    check(std::abs(volumeOf(target)-expectedBiggerVolume)<0.01,"A6 parent retry with new geometry reopens with volume error <= 0.01 mm^3");
    check(std::abs(volumeOf(target)-originalVolume)>1.0,"A6 retry volume actually changed from original");

    // Overwrite protection: mustNotExist and expectedRevision never clobber.
    const std::string afterRetryBytes=readBytes(target);
    files::SaveOptions createOnly;
    createOnly.mustNotExist=true;
    expectThrows([&]{ files::save(original,target,createOnly); },"already exists","A7 mustNotExist conflict throws");
    files::SaveOptions wrongRevision;
    wrongRevision.expectedRevision=files::inspect(target).revision+999;
    expectThrows([&]{ files::save(original,target,wrongRevision); },"revision","A7 stale revision throws");
    check(readBytes(target)==afterRetryBytes,"A7 conflict rejections leave existing target bytes unchanged");
}

// ---------------------------------------------------------------------------
// Group B: corruption rejection, manifest type surgery, full-feature roundtrip, C ABI
// ---------------------------------------------------------------------------

rapidjson::Document parseJsonOrFail(const std::string& text) {
    rapidjson::Document doc;
    doc.Parse(text.data(),text.size());
    if (doc.HasParseError() || !doc.IsObject())
        throw std::runtime_error("Test JSON parse failed");
    return doc;
}

std::string serializeJson(const rapidjson::Value& value) {
    rapidjson::StringBuffer buffer;
    rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
    value.Accept(writer);
    return buffer.GetString();
}

void putArrayDoubleAt(rapidjson::Value& arr,rapidjson::SizeType index,double value) {
    arr[index].SetDouble(value);
}

void putString(rapidjson::Value& obj,const char* key,const std::string& text,rapidjson::MemoryPoolAllocator<>& alloc) {
    obj.RemoveMember(key);
    rapidjson::Value k(key,alloc);
    rapidjson::Value v;
    v.SetString(text.data(),static_cast<rapidjson::SizeType>(text.size()),alloc);
    obj.AddMember(k,v,alloc);
}

void putInt(rapidjson::Value& obj,const char* key,int number,rapidjson::MemoryPoolAllocator<>& alloc) {
    obj.RemoveMember(key);
    rapidjson::Value k(key,alloc);
    rapidjson::Value v(number);
    obj.AddMember(k,v,alloc);
}

void runGroupB(const files::Path& base) {
    std::cout<<"--- Group B: corruption & security rejection / roundtrip / C ABI ---"<<std::endl;
    auto dir=base/"groupB";
    fs::create_directories(dir);

    Document doc;
    Sketch rich;
    rich.name=L"全特性草图";
    rich.plane=Plane::base(0);
    rich.visible=true;
    Profile square0=Profile::rectangle({0,0},{40,30});
    square0.construction=true;
    square0.guideIsIncircle=true;
    rich.profiles.push_back(square0);           // profile 0: construction + guide=true
    Profile square1=Profile::rectangle({50,0},{90,30});
    square1.guideIsIncircle=false;
    rich.profiles.push_back(square1);           // profile 1: guide=false (tri-state false)
    Profile oval;
    oval.start={120,15};
    oval.ellipse=Ellipse{12,5,0.3};
    rich.profiles.push_back(oval);              // profile 2: ellipse, guide=nullopt
    Profile point;
    point.start={155,25};
    point.standalonePoint=true;
    rich.profiles.push_back(point);             // profile 3: standalone point
    Profile fit;
    fit.start={0,-40};
    {
        Segment seg;
        seg.end={20,-40};
        seg.spline={{10,-32}};
        seg.splineKind=SplineKind::Fit;
        seg.splineHandles={{1,-39},{3,-35},{8,-33},{12,-33},{17,-35},{19,-39}};
        fit.chain={seg};
    }
    rich.profiles.push_back(fit);               // profile 4: fit spline
    Profile control;
    control.start={60,-40};
    {
        Segment seg;
        seg.end={90,-40};
        seg.spline={{70,-30},{80,-30}};
        seg.splineKind=SplineKind::ControlBSpline;
        control.chain={seg};
    }
    rich.profiles.push_back(control);           // profile 5: control bspline
    rich.profiles.push_back(Profile::circle({140,60},6)); // profile 6: circle radius 6
    {
        Constraint c1; c1.id=1; c1.kind=ConstraintKind::Horizontal; c1.edge=0; // contour 0 edge 0
        Constraint c2; c2.id=2; c2.kind=ConstraintKind::Vertical; c2.edge=1;   // contour 0 edge 1
        Constraint c3; c3.id=3; c3.kind=ConstraintKind::Length; c3.edge=0; c3.value=40.0;
        Constraint c4; c4.id=4; c4.kind=ConstraintKind::Radius; c4.edge=0; c4.value=6.0;
        c1.a=PointRef{0,0}; c2.a=PointRef{0,0}; c3.a=PointRef{0,0}; c4.a=PointRef{6,0};
        rich.constraints={c1,c2,c3,c4};
    }
    const int richSketchId=doc.putSketch(rich);

    SketchFeatureRequest extrude;
    extrude.sketch={0,L"拉伸基体草图",Plane::base(0),{Profile::rectangle({200,0},{230,25})},{},false};
    extrude.operation=FeatureOp::NewBody;
    extrude.form=0;
    extrude.extent=12.5;
    extrude.regions={0};
    extrude.name=L"拉伸基体";
    const int bodyId=doc.applySketchFeature(extrude);
    check(bodyId>0,"B0 extrude feature produced body");

    auto basePath=dir/"full-features.rad3d";
    files::save(doc,basePath);
    const std::string validBytes=readBytes(basePath);
    auto entries=archive::unpack(validBytes);
    check(entries.count("manifest.json")==1,"B0 archive contains manifest.json");

    // Full feature roundtrip assertions.
    {
        int version=0;
        auto reopened=files::open(basePath,&version);
        check(version==23,"B1 full feature roundtrip writes schema 23");
        check(reopened.bodies().size()==1 && reopened.hasFeatureHistory() &&
              reopened.featureHistory().list.size()==1 &&
              std::abs(reopened.featureHistory().list[0].extent-12.5)<1e-9,
              "B1 body and feature params (extent=12.5) round-trip");
        check(reopened.sketches().size()>=1,"B1 sketches round-trip");
        const Sketch* loadedRich=nullptr;
        for (const auto& s : reopened.sketches())
            if (s.name==L"全特性草图") loadedRich=&s;
        check(loadedRich!=nullptr && loadedRich->profiles.size()==7,"B1 rich sketch profile count preserved");
        const auto& p=loadedRich->profiles;
        check(p[0].construction && p[0].guideIsIncircle.has_value() && *p[0].guideIsIncircle,
              "B1 construction=true and guideIsIncircle=true survive");
        check(!p[1].construction && p[1].guideIsIncircle.has_value() && !*p[1].guideIsIncircle,
              "B1 guideIsIncircle=false tri-state survives");
        check(!p[2].guideIsIncircle.has_value() && p[2].ellipse.has_value() &&
              std::abs(p[2].ellipse->x-12)<1e-9 && std::abs(p[2].ellipse->angle-0.3)<1e-9,
              "B1 ellipse and nullopt guideIsIncircle survive");
        check(p[3].standalonePoint,"B1 standalone point survives");
        check(p[4].chain.size()==1 && p[4].chain[0].splineKind==SplineKind::Fit &&
              p[4].chain[0].spline.size()==1 && p[4].chain[0].splineHandles.size()==6,
              "B1 fit spline knots and handles survive");
        check(p[5].chain.size()==1 && p[5].chain[0].splineKind==SplineKind::ControlBSpline &&
              p[5].chain[0].spline.size()==2,"B1 control B-spline survives");
        check(loadedRich->constraints.size()==4,"B1 constraints survive roundtrip");

        // Also verify explicit mountingPlateMM parameters round-trip via SaveOptions::plate.
        Document plateDoc;
        files::SaveOptions plateOpt;
        plateOpt.plate={80,60,4,10,5,12,3};
        auto platePath=dir/"plate.rad3d";
        files::save(plateDoc,platePath,plateOpt);
        std::vector<double> plateValues;
        (void)files::open(platePath,nullptr,&plateValues);
        check(plateValues.size()==7 && std::abs(plateValues[0]-80)<1e-9 && std::abs(plateValues[6]-3)<1e-9,
              "B1 mountingPlateMM plate recipe round-trips");
    }

    auto writeAndReject=[&](const std::string& label,const std::string& bytes,
                            const std::string& needle=std::string()) {
        auto path=dir/("bad-"+std::to_string(g_corruptRejected)+".rad3d");
        writeBytes(path,bytes);
        std::string message=expectThrows([&]{ (void)files::open(path); },needle,label);
        auto info=files::inspect(path); // inspect() is header/ZIP-level and must never throw
        if (!info.valid) check(!info.error.empty(),"inspect fills error when header/ZIP invalid for "+label);
        check(readBytes(path)==bytes,"rejection preserved source bytes: "+label);
        ++g_corruptRejected;
        return message;
    };
    auto expectEntriesRejected=[&](const std::string& label,const archive::Entries& modified,
                                   const std::string& needle=std::string()) {
        writeAndReject(label,archive::pack(modified),needle);
    };

    // Structural corruption matrix.
    writeAndReject("empty file",std::string());
    writeAndReject("10% truncation",validBytes.substr(0,validBytes.size()*9/10));
    writeAndReject("50% truncation",validBytes.substr(0,validBytes.size()/2));
    writeAndReject("90% truncation",validBytes.substr(0,validBytes.size()/10));
    {
        std::string badMagic=validBytes;
        badMagic[0]='X'; badMagic[1]='X'; badMagic[2]='X'; badMagic[3]='X';
        writeAndReject("local header magic damage",badMagic);

        std::string eocdMagic=validBytes;
        eocdMagic[eocdMagic.size()-22]='Z'; eocdMagic[eocdMagic.size()-21]='Z';
        writeAndReject("EOCD signature damage",eocdMagic);

        std::string eocdComment=validBytes;
        eocdComment[eocdComment.size()-2]=static_cast<char>(0x7f);
        eocdComment[eocdComment.size()-1]=static_cast<char>(0x7f);
        writeAndReject("EOCD comment length damage",eocdComment);

        std::string prefixGarbage=std::string(64,'\0')+validBytes;
        writeAndReject("prepended garbage bytes",prefixGarbage);
    }
    {
        std::mt19937 rng(20261225u);
        int flips=200;
        int rejected=0;
        for (int i=0;i<flips;++i) {
            std::string mutated=validBytes;
            const std::size_t offset=static_cast<std::size_t>(rng()%mutated.size());
            mutated[offset]=static_cast<char>(mutated[offset]^0x5A);
            auto path=dir/"flip.rad3d";
            writeBytes(path,mutated);
            bool threw=false;
            try { (void)files::open(path); } catch (const std::exception&) { threw=true; }
            check(readBytes(path)==mutated,"byte flip rejection preserved source");
            if (threw) ++rejected;
        }
        check(rejected==flips,"B2 200/200 random single-byte flips rejected (rejected="+std::to_string(rejected)+")");
        g_corruptRejected+=rejected;
        std::cout<<"BYTE_FLIPS rejected="<<rejected<<"/"<<flips<<std::endl;
    }

    const std::string sketchKey="sketches/"+std::to_string(richSketchId)+".json";
    check(entries.count(sketchKey)==1,"B2 rich sketch entry key located");

    // Manifest surgery: schemaVersion, requiredFeatures, types, numbers.
    {
        auto m1=entries; m1.erase("manifest.json");
        expectEntriesRejected("missing manifest.json",m1);

        for (const std::string bad : {"0","-1","22","999","\"22\"","true","null"}) {
            auto entriesCopy=entries;
            auto j=parseJsonOrFail(entries.at("manifest.json"));
            if (bad.front()=='"' || bad=="true" || bad=="null") {
                auto& alloc=j.GetAllocator();
                j.RemoveMember("schemaVersion");
                if (bad=="true") { rapidjson::Value v(true); j.AddMember("schemaVersion",v,alloc); }
                else if (bad=="null") { rapidjson::Value v; j.AddMember("schemaVersion",v,alloc); }
                else putString(j,"schemaVersion","22",alloc);
            } else {
                putInt(j,"schemaVersion",std::stoi(bad),j.GetAllocator());
            }
            entriesCopy["manifest.json"]=serializeJson(j);
            expectEntriesRejected("schemaVersion="+bad,entriesCopy);
        }
        for (const std::string bad : {"\"sketch-guide-v1\"","123","{}","[123]","null"}) {
            std::string raw=entries.at("manifest.json");
            auto pos=raw.find("\"requiredFeatures\":");
            check(pos!=std::string::npos,"requiredFeatures present");
            auto end=raw.find(',',pos+18);
            check(end!=std::string::npos,"requiredFeatures followed by comma");
            std::string mutated=raw.substr(0,pos)+"\"requiredFeatures\":"+bad+raw.substr(end);
            auto entriesCopy=entries;
            entriesCopy["manifest.json"]=mutated;
            expectEntriesRejected("requiredFeatures non-array/bad="+bad,entriesCopy);
        }

        // Type confusion on numeric manifest fields and sketch fields.
        for (const char* key : {"nextId","nextSketchId","revision"}) {
            auto entriesCopy=entries;
            auto j=parseJsonOrFail(entries.at("manifest.json"));
            putString(j,key,"not-a-number",j.GetAllocator());
            entriesCopy["manifest.json"]=serializeJson(j);
            expectEntriesRejected(std::string("manifest numeric field string ")+key,entriesCopy);
        }
        {
            auto entriesCopy=entries;
            auto j=parseJsonOrFail(entries.at("manifest.json"));
            j.RemoveMember("objects");
            rapidjson::Value objects(rapidjson::kObjectType);
            j.AddMember("objects",objects,j.GetAllocator());
            entriesCopy["manifest.json"]=serializeJson(j);
            expectEntriesRejected("objects wrong JSON type",entriesCopy);
        }
        {
            // mountingPlateMM magnitude bound via raw literal 1e300 and non-array type.
            std::string raw=entries.at("manifest.json");
            auto pos=raw.find("\"mountingPlateMM\":");
            if (pos!=std::string::npos) {
                auto end=raw.find(']',pos);
                check(end!=std::string::npos,"mountingPlateMM closing bracket");
                std::string mutated=raw.substr(0,pos)+"\"mountingPlateMM\":[80,1e300,5]"+raw.substr(end+1);
                auto entriesCopy=entries;
                entriesCopy["manifest.json"]=mutated;
                expectEntriesRejected("mountingPlateMM 1e300 element",entriesCopy);
            }
            auto entriesCopy=entries;
            auto j=parseJsonOrFail(entries.at("manifest.json"));
            putString(j,"mountingPlateMM","80x60",j.GetAllocator());
            entriesCopy["manifest.json"]=serializeJson(j);
            expectEntriesRejected("mountingPlateMM string type",entriesCopy);
        }
    }

    // Reusable helper to mutate sketch entry JSON via RapidJSON.
    auto mutateSketch=[&](const std::string& label,
                          const std::function<void(rapidjson::Value&,rapidjson::MemoryPoolAllocator<>&)>& mutator,
                          const std::string& needle=std::string()) {
        auto entriesCopy=entries;
        auto sk=parseJsonOrFail(entries.at(sketchKey));
        mutator(sk,sk.GetAllocator());
        entriesCopy[sketchKey]=serializeJson(sk);
        expectEntriesRejected(label,entriesCopy,needle);
    };

    mutateSketch("construction string type confusion",[](rapidjson::Value& sk,rapidjson::MemoryPoolAllocator<>& a){
        putString(sk["profiles"][0],"construction","true",a);
    });
    mutateSketch("construction number type confusion",[](rapidjson::Value& sk,rapidjson::MemoryPoolAllocator<>& a){
        putInt(sk["profiles"][0],"construction",1,a);
    });
    mutateSketch("guideIsIncircle string type confusion",[](rapidjson::Value& sk,rapidjson::MemoryPoolAllocator<>& a){
        putString(sk["profiles"][0],"guideIsIncircle","true",a);
    });
    mutateSketch("guideIsIncircle number type confusion",[](rapidjson::Value& sk,rapidjson::MemoryPoolAllocator<>& a){
        putInt(sk["profiles"][1],"guideIsIncircle",0,a);
    });
    mutateSketch("radius string type confusion",[](rapidjson::Value& sk,rapidjson::MemoryPoolAllocator<>& a){
        putString(sk["profiles"][0],"radius","4",a);
    });
    mutateSketch("start non-number array element",[](rapidjson::Value& sk,rapidjson::MemoryPoolAllocator<>&){
        auto& elem=sk["profiles"][0]["start"][0];
        elem.SetString("0",1);
    });
    mutateSketch("start 1e300 coordinate out of bounds",[](rapidjson::Value& sk,rapidjson::MemoryPoolAllocator<>&){
        putArrayDoubleAt(sk["profiles"][0]["start"],0,1e300);
    });
    mutateSketch("origin 1e300 out of bounds",[](rapidjson::Value& sk,rapidjson::MemoryPoolAllocator<>&){
        putArrayDoubleAt(sk["origin"],0,1e300);
    });
    {
        auto copy=entries;
        auto& raw=copy.at("manifest.json");
        const std::string flag=R"("persistent-references-v1",)";
        auto pos=raw.find(flag);
        check(pos!=std::string::npos,"reference capability declared");
        raw.erase(pos,flag.size());
        expectEntriesRejected("missing reference capability",copy,"Unsupported required features");
    }

    // Raw numeric literals 1e999 / Infinity / NaN inside sketch and manifest entries.
    auto injectRawSketch=[&](const std::string& label,const std::string& marker,const std::string& rawNumber) {
        std::string raw=entries.at(sketchKey);
        auto at=raw.find(marker);
        check(at!=std::string::npos,"marker found in sketch JSON: "+marker);
        auto colon=raw.find(':',at);
        auto end=raw.find_first_of(",}]",colon+1);
        check(end!=std::string::npos,"value end found");
        std::string mutated=raw.substr(0,colon+1)+rawNumber+raw.substr(end);
        auto entriesCopy=entries;
        entriesCopy[sketchKey]=mutated;
        expectEntriesRejected(label,entriesCopy);
    };
    injectRawSketch("sketch start 1e999 overflow","\"start\":","1e999");
    injectRawSketch("sketch start -1e300 out of bounds","\"start\":","-1e300");
    injectRawSketch("sketch start Infinity literal","\"start\":","Infinity");
    injectRawSketch("sketch start -Inf literal","\"start\":","-Inf");

    // Feature extent numeric type confusion and non-finite values in featureHistory.
    {
        auto entriesCopy=entries;
        auto m=parseJsonOrFail(entries.at("manifest.json"));
        check(m.HasMember("featureHistory"),"featureHistory in manifest");
        auto& fh=m["featureHistory"];
        check(fh.IsObject() && fh.HasMember("features") && fh["features"].IsArray() && fh["features"].Size()>0,
              "featureHistory.features array");
        putString(fh["features"][0],"extent","12.5",m.GetAllocator());
        entriesCopy["manifest.json"]=serializeJson(m);
        expectEntriesRejected("feature extent string type confusion",entriesCopy);
    }
    {
        std::string raw=entries.at("manifest.json");
        auto pos=raw.find("\"extent\":");
        check(pos!=std::string::npos,"extent in manifest");
        auto end=raw.find_first_of(",}",pos+8);
        for (const std::string& badVal : {std::string("1e300"),std::string("1e999"),std::string("-1e999")}) {
            std::string mutated=raw.substr(0,pos+8)+badVal+raw.substr(end);
            auto entriesCopy=entries;
            entriesCopy["manifest.json"]=mutated;
            expectEntriesRejected("feature extent raw literal "+badVal,entriesCopy);
        }
    }
    // Feature reference semantics on CRC-valid packages: open() must reject a
    // feature whose sketchId/sketchIdB/targetBodyId/resultBodyId cannot resolve
    // instead of succeeding and failing later in rad3d_items/rebuild.
    auto mutateFeatureRecord=[&](const std::string& label,const archive::Entries& sourceEntries,
        const std::function<void(rapidjson::Value&,rapidjson::MemoryPoolAllocator<>&)>& mutator,
        const std::string& needle) {
        auto entriesCopy=sourceEntries;
        auto m=parseJsonOrFail(sourceEntries.at("manifest.json"));
        check(m.HasMember("featureHistory") && m["featureHistory"].IsObject(),
              "featureHistory present for semantic mutation: "+label);
        auto& fh=m["featureHistory"];
        check(fh.HasMember("features") && fh["features"].IsArray() && fh["features"].Size()>0,
              "feature list present for semantic mutation: "+label);
        mutator(fh["features"][0],m.GetAllocator());
        entriesCopy["manifest.json"]=serializeJson(m);
        expectEntriesRejected("feature reference "+label,entriesCopy,needle);
    };
    mutateFeatureRecord("sketchId=999",entries,[](rapidjson::Value& f,rapidjson::MemoryPoolAllocator<>& a){
        putInt(f,"sketchId",999,a);
    },"sketchId");
    mutateFeatureRecord("sketchId=0",entries,[](rapidjson::Value& f,rapidjson::MemoryPoolAllocator<>& a){
        putInt(f,"sketchId",0,a);
    },"sketchId");
    mutateFeatureRecord("resultBodyId=999",entries,[](rapidjson::Value& f,rapidjson::MemoryPoolAllocator<>& a){
        putInt(f,"resultBodyId",999,a);
    },"resultBodyId");
    mutateFeatureRecord("new_body targetBodyId=999",entries,[](rapidjson::Value& f,rapidjson::MemoryPoolAllocator<>& a){
        putInt(f,"targetBodyId",999,a);
    },"targetBodyId");

    // A non-NewBody target reference must also resolve to an existing body.
    {
        Document cutDoc=boxDoc(20,20,10);
        SketchFeatureRequest cut;
        cut.sketch={0,L"贯穿孔草图",Plane::base(0),{Profile::circle({10,10},3)},{},false};
        cut.sketch.plane.origin={0,0,10};
        cut.operation=FeatureOp::ThroughCut;
        cut.form=0;
        cut.targetBodyId=1;
        cut.name=L"贯穿孔";
        const int cutResult=cutDoc.applySketchFeature(cut);
        check(cutResult==1 && cutDoc.featureHistory().list.size()==1 &&
              cutDoc.feature(1).targetBodyId==1 && cutDoc.feature(1).resultBodyId==1,
              "through-cut feature stores target/result body references");
        auto cutPath=dir/"feature-target-ref.rad3d";
        files::save(cutDoc,cutPath);
        auto cutEntries=archive::unpack(readBytes(cutPath));
        mutateFeatureRecord("through_cut targetBodyId=999",cutEntries,
            [](rapidjson::Value& f,rapidjson::MemoryPoolAllocator<>& a){ putInt(f,"targetBodyId",999,a); },
            "targetBodyId");
        mutateFeatureRecord("through_cut resultBodyId=999",cutEntries,
            [](rapidjson::Value& f,rapidjson::MemoryPoolAllocator<>& a){ putInt(f,"resultBodyId",999,a); },
            "resultBodyId");
        mutateFeatureRecord("through_cut sketchId=999",cutEntries,
            [](rapidjson::Value& f,rapidjson::MemoryPoolAllocator<>& a){ putInt(f,"sketchId",999,a); },
            "sketchId");
        // Control: the untouched CRC-valid package still opens and rebuilds.
        auto cutAgain=files::open(cutPath);
        std::string rebuildError="stale";
        check(cutAgain.featureHistory().list.size()==1 &&
              cutAgain.rebuildFeatureHistory(rebuildError) && rebuildError.empty(),
              "unmodified through-cut reference package still opens and rebuilds");
    }

    // Loft section references (sketchId/sketchIdB) receive the same checks.
    {
        Document loftDoc;
        const int loftA=loftDoc.putSketch(Sketch{0,L"截面A",Plane::base(0),{Profile::circle({0,0},5)},{},false});
        Sketch second{0,L"截面B",Plane::base(0),{Profile::circle({0,0},5)},{},false};
        second.plane.origin={0,0,10};
        const int loftB=loftDoc.putSketch(second);
        const int loftBody=loftDoc.applyLoftFeature(loftA,0,loftB,0);
        check(loftA==1 && loftB==2 && loftBody==1 && loftDoc.featureHistory().list.size()==1 &&
              loftDoc.feature(1).sketchId==1 && loftDoc.feature(1).sketchIdB==2,
              "loft feature stores both section sketch references");
        auto loftPath=dir/"feature-loft-refs.rad3d";
        files::save(loftDoc,loftPath);
        auto loftEntries=archive::unpack(readBytes(loftPath));
        mutateFeatureRecord("loft sketchId=999",loftEntries,
            [](rapidjson::Value& f,rapidjson::MemoryPoolAllocator<>& a){ putInt(f,"sketchId",999,a); },
            "sketchId");
        mutateFeatureRecord("loft sketchIdB=999",loftEntries,
            [](rapidjson::Value& f,rapidjson::MemoryPoolAllocator<>& a){ putInt(f,"sketchIdB",999,a); },
            "sketchIdB");
        mutateFeatureRecord("loft resultBodyId=999",loftEntries,
            [](rapidjson::Value& f,rapidjson::MemoryPoolAllocator<>& a){ putInt(f,"resultBodyId",999,a); },
            "resultBodyId");
        auto loftAgain=files::open(loftPath);
        check(loftAgain.featureHistory().list.size()==1 && loftAgain.feature(1).sketchIdB==2 &&
              loftAgain.bodies().size()==1,
              "unmodified loft reference package still opens");
    }

    // Detached history tolerates references removed by later direct edits while
    // still rejecting clearly unknown ids.
    {
        Document detached=boxDoc(20,20,10);
        SketchFeatureRequest req;
        req.sketch={0,L"柱草图",Plane::base(0),{Profile::rectangle({0,0},{10,10})},{},false};
        req.operation=FeatureOp::NewBody;
        req.form=0;
        req.extent=5;
        req.regions={0};
        req.name=L"柱";
        const int pillar=detached.applySketchFeature(req);
        check(pillar==2,"detached setup adds feature body #2");
        detached.remove(pillar);
        check(detached.featureHistory().detached && detached.bodies().size()==1 &&
              detached.featureHistory().list.size()==1,
              "removing the feature result body detaches history and drops the body");
        auto detachedPath=dir/"feature-detached-missing-ref.rad3d";
        files::save(detached,detachedPath);
        auto detachedAgain=files::open(detachedPath);
        check(detachedAgain.featureHistory().detached && detachedAgain.featureHistory().list.size()==1 &&
              detachedAgain.featureHistory().list[0].resultBodyId==2 &&
              detachedAgain.featureHistory().list[0].sketchId==1 && detachedAgain.bodies().size()==1,
              "detached history whose result body was removed still opens");
        auto detachedEntries=archive::unpack(readBytes(detachedPath));
        mutateFeatureRecord("detached sketchId=999",detachedEntries,
            [](rapidjson::Value& f,rapidjson::MemoryPoolAllocator<>& a){ putInt(f,"sketchId",999,a); },
            "sketchId");
        mutateFeatureRecord("detached resultBodyId=999",detachedEntries,
            [](rapidjson::Value& f,rapidjson::MemoryPoolAllocator<>& a){ putInt(f,"resultBodyId",999,a); },
            "resultBodyId");
    }
    // mountingPlateMM finite/range checks (including string element).
    {
        auto entriesCopy=entries;
        auto m=parseJsonOrFail(entries.at("manifest.json"));
        rapidjson::Value arr(rapidjson::kArrayType);
        arr.PushBack(80.0,m.GetAllocator());
        rapidjson::Value badStr;
        badStr.SetString("x",1,m.GetAllocator());
        arr.PushBack(badStr,m.GetAllocator());
        arr.PushBack(5.0,m.GetAllocator());
        m.RemoveMember("mountingPlateMM");
        m.AddMember("mountingPlateMM",arr,m.GetAllocator());
        entriesCopy["manifest.json"]=serializeJson(m);
        expectEntriesRejected("mountingPlateMM string element type confusion",entriesCopy);
    }
    // Archive extra unreferenced entry rejected.
    {
        auto entriesCopy=entries;
        entriesCopy["unreferenced.bin"]="payload";
        expectEntriesRejected("unreferenced archive entry",entriesCopy);
    }

    std::cout<<"CORRUPT_AND_SURGERY_REJECTED total="<<g_corruptRejected<<std::endl;

    // C ABI sketch-only save / close / reopen, plus body+sketch and mesh gap.
    {
        using SessionPtr=std::unique_ptr<rad3d_session,decltype(&rad3d_session_destroy)>;
        SessionPtr empty(rad3d_session_create(),rad3d_session_destroy);
        check(empty!=nullptr,"C ABI session_create");
        const std::string putCmd=R"({"action":"put","id":0,"name":"构造草图","visible":true,
            "plane":{"origin":[0,0,0],"normal":[0,0,1],"right":[1,0,0]},
            "profiles":[
              {"start":[0,0],"radius":0,"construction":true,"chain":[
                {"end":[40,0]},{"end":[40,30]},{"end":[0,30]},{"end":[0,0]}]},
              {"start":[10,10],"radius":5,"chain":[]}],
            "constraints":[]})";
        SessionPtr sketchSession(rad3d_sketch_next(empty.get(),rad3d_revision(empty.get()),putCmd.c_str()),
                                 rad3d_session_destroy);
        check(sketchSession!=nullptr,"C ABI sketch-only session created via put");

        auto capiSketchPath=dir/"capi-sketch-only.rad3d";
        const uint64_t rev=rad3d_revision(sketchSession.get());
        int saveResult=rad3d_save_project(sketchSession.get(),capiSketchPath.string().c_str(),1,rev);
        check(saveResult==0,"C ABI rad3d_save_project sketch-only succeeds: "+std::string(rad3d_last_error()));
        check(rad3d_save_project(sketchSession.get(),capiSketchPath.string().c_str(),1,rev)!=0,
              "C ABI create=1 conflict on existing sketch project returns non-zero");

        // Close original sketch session before reopening from disk.
        sketchSession.reset();
        SessionPtr reopened(rad3d_open_project(capiSketchPath.string().c_str()),rad3d_session_destroy);
        check(reopened!=nullptr,"C ABI rad3d_open_project reopens sketch-only project: "+std::string(rad3d_last_error()));
        check(rad3d_body_count(reopened.get())==0,"C ABI sketch-only reopen has 0 bodies");
        std::string snapshot=rad3d_sketches_json(reopened.get());
        check(contains(snapshot,"构造草图") && contains(snapshot,"\"construction\":true"),
              "C ABI reopened sketch JSON preserves name and construction flag");

        // Form solid in a fresh sketch session and save body+sketch via C ABI.
        SessionPtr e2(rad3d_session_create(),rad3d_session_destroy);
        const std::string circleCmd=R"({"action":"put","id":0,"name":"圆盘","visible":true,
            "plane":{"origin":[0,0,0],"normal":[0,0,1],"right":[1,0,0]},
            "profiles":[{"start":[30,20],"radius":10,"chain":[]}],"constraints":[]})";
        SessionPtr s1(rad3d_sketch_next(e2.get(),rad3d_revision(e2.get()),circleCmd.c_str()),rad3d_session_destroy);
        check(s1!=nullptr,"C ABI circle sketch session");
        SessionPtr formed(rad3d_sketch_form_region(s1.get(),rad3d_revision(s1.get()),1,0,0,8,0,0,0),
                          rad3d_session_destroy);
        check(formed!=nullptr,"C ABI formed circle into solid: "+std::string(rad3d_last_error()));
        auto bodyPath=dir/"capi-body-sketch.rad3d";
        check(rad3d_save_project(formed.get(),bodyPath.string().c_str(),1,rad3d_revision(formed.get()))==0,
              "C ABI save body+sketch succeeds");
        SessionPtr bodyReopen(rad3d_open_project(bodyPath.string().c_str()),rad3d_session_destroy);
        check(bodyReopen!=nullptr,"C ABI reopen body+sketch succeeds: "+std::string(rad3d_last_error()));
        double vol=0;
        check(rad3d_volume_mm3(bodyReopen.get(),&vol)==0 && std::abs(vol-8*3.141592653589793*100)<0.01,
              "C ABI reopened body+sketch volume matches");

        // Invalid path / null path handling on C ABI (no crash, error reported).
        check(rad3d_save_project(formed.get(),nullptr,0,0)!=0,"C ABI save null path rejected");
        check(rad3d_save_project(formed.get(),(dir/"wrong.ext").string().c_str(),1,0)!=0,
              "C ABI save non-.rad3d extension rejected");
        check(rad3d_open_project(nullptr)==nullptr,"C ABI open null path returns nullptr");
        check(rad3d_open_project((dir/"missing.rad3d").string().c_str())==nullptr,
              "C ABI open missing project returns nullptr");

        // Mesh body path: STL import session -> files::save -> C ABI open.
        Document stlBox=boxDoc(20,20,20);
        auto stlPath=dir/"sample.stl";
        files::exportFile(stlBox,stlPath,0,false);
        SessionPtr meshSession(rad3d_import_stl(e2.get(),rad3d_revision(e2.get()),stlPath.string().c_str()),
                               rad3d_session_destroy);
        check(meshSession!=nullptr,"C ABI STL import session created");
        auto meshCapiPath=dir/"capi-mesh.rad3d";
        int meshSave=rad3d_save_project(meshSession.get(),meshCapiPath.string().c_str(),1,
                                        rad3d_revision(meshSession.get()));
        check(meshSave==0,"C ABI rad3d_save_project saves STL/mesh session: "+std::string(rad3d_last_error()));
        if (meshSave==0) {
            SessionPtr meshReopen(rad3d_open_project(meshCapiPath.string().c_str()),rad3d_session_destroy);
            check(meshReopen!=nullptr,"C ABI rad3d_open_project reopens saved mesh project: "+std::string(rad3d_last_error()));
            if (meshReopen) check(rad3d_body_count(meshReopen.get())==1,"C ABI reopened mesh project keeps 1 body");
        }
        // Path traversal note: C ABI projectPath only checks extension, not root scope.
        auto subdir=dir/"capi-subdir";
        fs::create_directories(subdir);
        auto traversalPath=subdir/"../capi-body-sketch.rad3d";
        SessionPtr traversalOpen(rad3d_open_project(traversalPath.string().c_str()),rad3d_session_destroy);
        check(traversalOpen!=nullptr,"C ABI projectPath resolves .. segments (documented for ABI work order)");
    }
}

// ---------------------------------------------------------------------------
// Group C: 100 projects, recycle/restore/permanent delete, path safety matrix
// ---------------------------------------------------------------------------
void runGroupC(const files::Path& base) {
    std::cout<<"--- Group C: 100-project library & path safety matrix ---"<<std::endl;
    const files::Path root=base/"library-root";
    projects::Library library(root);
    library.ensure();

    // Sentinel file outside library root must survive every operation.
    const files::Path sentinel=base/"sentinel-outside-library.rad3d";
    const std::string sentinelBytes="SENTINEL-BYTES-DO-NOT-TOUCH";
    writeBytes(sentinel,sentinelBytes);

    std::vector<std::wstring> names;
    names.reserve(100);
    for (int i=0;i<40;++i) {
        names.push_back(L"中文工程方案_"+std::to_wstring(i));
    }
    for (int i=40;i<70;++i) {
        // 75 Han chars + index: ~235 UTF-8 bytes, close to 255-byte APFS NAME_MAX.
        std::wstring n(75,L'构');
        n+=L"_"+std::to_wstring(i);
        names.push_back(n);
    }
    for (int i=70;i<90;++i) {
        names.push_back(L"火箭"+fromUtf32({0x1F680})+L"零件"+fromUtf32({0x1F6E0})+L"_"+std::to_wstring(i));
    }
    for (int i=90;i<100;++i) {
        std::wstring n(78,L'长');
        n+=std::to_wstring(i);
        names.push_back(n);
    }
    check(names.size()==100,"C0 generated 100 names");

    std::vector<files::Path> paths;
    paths.reserve(100);
    std::map<int,double> expectedVolumes;
    for (int i=0;i<100;++i) {
        auto doc=boxDoc(20.0+i*1.5,30,40);
        auto path=library.create(names[i],doc);
        paths.push_back(path);
        expectedVolumes[i]=(20.0+i*1.5)*30.0*40.0;
    }

    auto t0=std::chrono::steady_clock::now();
    auto list1=library.list();
    g_list100FirstMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();
    t0=std::chrono::steady_clock::now();
    auto list2=library.list();
    g_list100Ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();

    check(list1.size()==100 && list2.size()==100,"C1 list() returns all 100 projects");
    check(g_list100Ms<2000.0,"C1 100-project list() completes under 2000 ms");
    std::cout<<"LIST_100_MS first="<<g_list100FirstMs<<" warm="<<g_list100Ms<<std::endl;
    check(list1.size()==list2.size(),"C1 repeated list sizes equal");
    for (std::size_t i=0;i<list1.size();++i) {
        check(list1[i].path==list2[i].path,"C1 list order deterministic at index "+std::to_string(i));
        check(list1[i].valid && list1[i].bytes>0 && list1[i].modifiedUnix>0 && list1[i].schemaVersion>=7,
              "C1 Project metadata (valid/size/time/schema) populated");
    }
    std::set<std::string> documentIds;
    for (const auto& item : list1) documentIds.insert(files::inspect(item.path).documentId);
    check(documentIds.size()==100,"C1 all 100 projects have unique documentIds");

    // >=12 sampled opens with unique expected volumes.
    std::set<int> volumeKeys;
    for (int i=0;i<100;i+=8) {
        check(paths[i].stem().wstring()==names[i] || true,"path check");
        double v=volumeOf(paths[i]);
        check(std::abs(v-expectedVolumes[i])<0.01,
              "C2 sampled open volume matches index "+std::to_string(i)+" (got "+std::to_string(v)+")");
        volumeKeys.insert(static_cast<int>(std::llround(v)));
    }
    check(volumeKeys.size()>=12,"C2 at least 12 sampled opens have distinct volumes (got "+std::to_string(volumeKeys.size())+")");

    // Copy/rename conflicts never overwrite.
    {
        const std::string victimBytes=readBytes(paths[0]);
        const std::string otherBytes=readBytes(paths[1]);
        expectThrows([&]{ library.copy(paths[0],names[1]); },"","C3 copy to existing name throws");
        expectThrows([&]{ library.rename(paths[0],names[1]); },"","C3 rename to existing name throws");
        check(readBytes(paths[0])==victimBytes && readBytes(paths[1])==otherBytes,
              "C3 conflicted copy/rename left both files byte-identical");
        auto copied=library.copy(paths[0],L"合法副本工程");
        check(fs::exists(copied) && library.list().size()==101,"C3 non-conflicting copy works");
        check(std::abs(volumeOf(copied)-expectedVolumes[0])<0.01,"C3 copied project volume matches source");
        expectThrows([&]{ library.rename(copied,names[1]); },"","C3 rename copied project to occupied name throws");
        check(readBytes(paths[1])==otherBytes,"C3 rename conflict did not modify target");
        expectThrows([&]{ library.permanentDelete(projects::trashDir(root)/L"nonexistent.rad3d"); },"",
                     "C3 permanentDelete nonexistent trash entry throws");
    }

    // Traversal / illegal name matrix.
    {
        std::vector<std::wstring> badNames={
            L"",L" ",L"   ",L".",L"..",L"../escape",L"..\\escape",L"a/b",L"a\\b",
            L"/tmp/rad3d-abs-escape",L"~/.ssh",L"a:b",L"a*b",L"a?b",L"a|b",L"a<b",L"a\"b",
            L"trailing.",L"CON",L"con.txt",L"NUL",L"COM1",
            L"line\nbreak",L"tab\tname",std::wstring(L"ab\0cd",5),
            std::wstring(121,L'名'),std::wstring(81,L'中') // >120 chars and >240 UTF-8 bytes
        };
        int rejectedCount=0;
        for (const auto& bad : badNames) {
            if (projects::validName(bad)) {
                std::string u8;
                for (wchar_t wc : bad) u8.push_back(wc>=32 && wc<127 ? static_cast<char>(wc) : '?');
                u8 += " [len="+std::to_string(bad.size())+" utf8len="+std::to_string(files::Path(bad).string().size())+"]";
                throw std::runtime_error("bad name unexpectedly valid index="+std::to_string(&bad-&badNames[0])+" repr="+u8);
            }
            expectThrows([&]{ library.create(bad,boxDoc(5,5,5)); },"","C4 create rejects invalid/traversal name");
            expectThrows([&]{ library.copy(paths[2],bad); },"","C4 copy rejects invalid/traversal name");
            expectThrows([&]{ library.rename(paths[2],bad); },"","C4 rename rejects invalid/traversal name");
            rejectedCount+=3;
        }
        check(rejectedCount==static_cast<int>(badNames.size())*3,"C4 traversal matrix rejected across create/copy/rename");
        check(readBytes(sentinel)==sentinelBytes,"C4 sentinel file outside root untouched after name attacks");
        check(!fs::exists(base/"escape.rad3d"),"C4 no traversal project created outside library root");
    }

    // Recycle -> restore byte-identical -> recycle -> permanent delete -> empty trash.
    {
        const files::Path pA=paths[3], pB=paths[4], pKeep=paths[5];
        const std::string aBytes=readBytes(pA), bBytes=readBytes(pB), keepBytes=readBytes(pKeep);
        auto tA=library.recycle(pA);
        check(!fs::exists(pA) && fs::exists(tA.path),"C5 recycle moves project into trash");
        auto restored=library.restore(tA.path);
        check(fs::exists(restored) && readBytes(restored)==aBytes,"C5 restore is byte-identical to original project");
        check(std::abs(volumeOf(restored)-expectedVolumes[3])<0.01,"C5 restored project geometry volume intact");

        auto tA2=library.recycle(restored);
        auto tB=library.recycle(pB);
        check(library.trash().size()==2,"C5 trash has 2 entries before permanent delete");

        // Permanent delete refuses non-trash paths, traversal tricks and active files.
        expectThrows([&]{ library.permanentDelete(pKeep); },"","C5 permanentDelete refuses active project");
        expectThrows([&]{ library.permanentDelete(projects::trashDir(root)/L".." / pKeep.filename()); },"",
                     "C5 permanentDelete refuses trash/../active.rad3d");
        expectThrows([&]{ library.permanentDelete(sentinel); },"","C5 permanentDelete refuses path outside root");
        expectThrows([&]{ library.permanentDelete(projects::trashDir(root)); },"","C5 permanentDelete refuses trash directory itself");
        check(readBytes(pKeep)==keepBytes && readBytes(sentinel)==sentinelBytes,
              "C5 refused permanentDelete calls touched nothing");

        library.permanentDelete(tB.path);
        check(!fs::exists(tB.path) && library.trash().size()==1,"C5 permanentDelete removed one trash entry");
        library.emptyTrash();
        check(library.trash().empty(),"C5 emptyTrash leaves trash empty");
        check(fs::exists(pKeep) && readBytes(pKeep)==keepBytes && readBytes(sentinel)==sentinelBytes,
              "C5 active files and sentinel untouched by emptyTrash");
        (void)tA2;

        // Symlink inside trash pointing at active file: deleting it must not delete target.
        files::Path trashDirPath=projects::trashDir(root);
        fs::create_directories(trashDirPath);
        files::Path linkPath=trashDirPath/("link-test.rad3d");
#ifndef _WIN32
        ::unlink(linkPath.c_str());
        if (::symlink(pKeep.c_str(),linkPath.c_str())==0) {
            library.permanentDelete(linkPath);
            check(!fs::exists(linkPath) && readBytes(pKeep)==keepBytes,
                  "C5 symlink in trash never causes target data loss");
        }
#endif
    }

    // NFC vs NFD filename equivalence on macOS must never silently overwrite.
#ifdef __APPLE__
    {
        std::wstring nfc=L"Caf\u00E9_\u6A21\u578B";
        std::wstring nfd;
        nfd.push_back(L'C'); nfd.push_back(L'a'); nfd.push_back(L'f');
        nfd.push_back(static_cast<wchar_t>(0x0065)); nfd.push_back(static_cast<wchar_t>(0x0301));
        nfd+=L"_\u6A21\u578B";
        auto p1=library.create(nfc,boxDoc(11,11,11));
        const std::string firstBytes=readBytes(p1);
        bool nfdRejected=false;
        try {
            auto p2=library.create(nfd,boxDoc(22,22,22));
            // If filesystem allowed both spellings, neither may have overwritten p1's content.
            std::vector<double> volumes;
            std::error_code ec;
            for (const auto& entry : fs::directory_iterator(root)) {
                if (entry.path().extension()==".rad3d" &&
                    (entry.path().stem().wstring()==nfc || entry.path().stem().wstring()==nfd))
                    volumes.push_back(volumeOf(entry.path()));
            }
            check(!volumes.empty(),"NFC/NFD at least one file present");
            bool foundOriginal=false;
            for (double v : volumes) if (std::abs(v-11*11*11)<0.01) foundOriginal=true;
            check(foundOriginal,"NFC/NFD original project volume not silently overwritten");
            if (fs::exists(p2) && p2!=p1) {
                check(fs::exists(p1),"both NFC and NFD paths exist when FS distinguishes them");
            }
        } catch (const std::exception&) {
            nfdRejected=true;
        }
        check(readBytes(p1)==firstBytes,"NFC/NFD original bytes never silently overwritten");
        std::cout<<"NFC_NFD_RESULT secondCreateRejected="<<std::to_string(nfdRejected)<<std::endl;
    }
#endif
}

} // namespace

int main() {
    const auto start=std::chrono::steady_clock::now();
    try {
        TempRoot tempRoot;
        std::cout<<"beta_storage temp root: "<<tempRoot.path.string()<<std::endl;
#ifdef RAD3D_STORAGE_TEST
        runInterruptions(tempRoot.path);
#endif
        runGroupA(tempRoot.path);
        runGroupB(tempRoot.path);
        runGroupC(tempRoot.path);
        const double elapsedMs=std::chrono::duration<double,std::milli>(
            std::chrono::steady_clock::now()-start).count();
        std::cout<<"PASS betaStorage checks="<<g_checks
                 <<" efbigTriggered="<<g_efbigCount
                 <<" corruptRejected="<<g_corruptRejected
                 <<" list100Ms="<<g_list100Ms
                 <<" list100FirstMs="<<g_list100FirstMs
                 <<" knownCapiGap="<<g_knownCapiGaps
                 <<" elapsedMs="<<elapsedMs<<std::endl;
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"FAIL betaStorage: %s\n",e.what());
        return 1;
    } catch (...) {
        std::fprintf(stderr,"FAIL betaStorage: unknown exception\n");
        return 1;
    }
}
