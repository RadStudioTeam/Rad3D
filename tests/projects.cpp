#include <rad3d/projects.hpp>
#include <rad3d/document.hpp>
#include <rad3d/files.hpp>
#include "../core/storage/archive.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <optional>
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
using namespace rad3d::projects;

namespace {
int passed=0;
void check(bool ok,const char* what) {
    if (!ok) throw std::runtime_error(what);
    ++passed;
    std::cout<<"PASS "<<what<<std::endl;
}
template<class F> void rejects(F action,const char* what) {
    try {
        action();
    } catch (const std::exception&) {
        check(true,what);
        return;
    }
    throw std::runtime_error(what);
}
bool closeTo(double a,double b,double tolerance=1e-6) {
    return std::abs(a-b)<=tolerance;
}
std::string readBytes(const files::Path& path) {
    std::ifstream in(path,std::ios::binary);
    if (!in) throw std::runtime_error("Cannot read file");
    return {std::istreambuf_iterator<char>(in),{}};
}
void writeBytes(const files::Path& path,const std::string& bytes) {
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    out.exceptions(std::ios::failbit|std::ios::badbit);
    out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    out.close();
}
double volume(const Document& document) {
    double total=0;
    for (const auto& body:document.bodies()) total+=body.solid.metrics().volume_mm3;
    return total;
}
std::optional<Project> findProject(const std::vector<Project>& items,const std::wstring& name) {
    for (const auto& item:items)
        if (item.name==name) return item;
    return std::nullopt;
}
std::optional<TrashEntry> findTrash(const std::vector<TrashEntry>& items,const std::wstring& name) {
    for (const auto& item:items)
        if (item.name==name) return item;
    return std::nullopt;
}
files::Path sidecarFor(const files::Path& payload) {
    auto sidecar=payload;
    sidecar.replace_extension(L".json");
    return sidecar;
}
// Writes a sidecar the same shape the library writes; names passed here are ASCII.
void writeSidecarFor(const files::Path& payload,const std::string& name,std::int64_t deletedAt) {
    writeBytes(sidecarFor(payload),
               "{\"name\":\""+name+"\",\"deletedAt\":"+std::to_string(deletedAt)+"}");
}
std::int64_t jsonInt(const std::string& json,const std::string& key) {
    auto keyText="\""+key+"\"";
    auto position=json.find(keyText);
    if (position==std::string::npos) throw std::runtime_error("Missing sidecar key");
    position=json.find(':',position+keyText.size());
    if (position==std::string::npos) throw std::runtime_error("Malformed sidecar key");
    ++position;
    while (position<json.size() && (json[position]==' ' || json[position]=='\t')) ++position;
    bool negative=false;
    if (position<json.size() && json[position]=='-') { negative=true; ++position; }
    std::int64_t value=0;
    bool digits=false;
    while (position<json.size() && json[position]>='0' && json[position]<='9') {
        value=value*10+(json[position]-'0');
        ++position;
        digits=true;
    }
    if (!digits) throw std::runtime_error("Malformed sidecar integer");
    return negative ? -value : value;
}
std::vector<std::wstring> entryNames(const files::Path& directory) {
    std::vector<std::wstring> names;
    std::error_code error;
    for (std::filesystem::directory_iterator it(directory,error),end; !error && it!=end; it.increment(error))
        names.push_back(it->path().filename().wstring());
    return names;
}
bool hasExactEntry(const files::Path& directory,const std::wstring& name) {
    for (const auto& entry:entryNames(directory))
        if (entry==name) return true;
    return false;
}
// Builds a valid uncompressed 24-bit BMP with a 54-byte BITMAPINFOHEADER and
// deterministic non-uniform pixels; rows are BGR padded to 4 bytes.
std::string makeBmp(int width,int height,unsigned char seed) {
    const std::size_t row=((static_cast<std::size_t>(width)*3u+3u)/4u)*4u;
    const std::size_t total=54u+row*static_cast<std::size_t>(height);
    std::string bytes(total,'\0');
    auto put16=[&](std::size_t offset,std::uint16_t value) {
        bytes[offset]=static_cast<char>(value&0xffu);
        bytes[offset+1]=static_cast<char>((value>>8)&0xffu);
    };
    auto put32=[&](std::size_t offset,std::uint32_t value) {
        for (int i=0;i<4;++i) bytes[offset+static_cast<std::size_t>(i)]=static_cast<char>((value>>(8*i))&0xffu);
    };
    bytes[0]='B'; bytes[1]='M';
    put32(2,static_cast<std::uint32_t>(total));
    put32(10,54);
    put32(14,40);
    put32(18,static_cast<std::uint32_t>(width));
    put32(22,static_cast<std::uint32_t>(height));
    put16(26,1);
    put16(28,24);
    put32(30,0);
    put32(34,static_cast<std::uint32_t>(row*static_cast<std::size_t>(height)));
    for (int y=0;y<height;++y) {
        auto* line=reinterpret_cast<unsigned char*>(bytes.data()+54u+row*static_cast<std::size_t>(y));
        for (int x=0;x<width;++x) {
            line[x*3]=static_cast<unsigned char>(seed+3*x+y);
            line[x*3+1]=static_cast<unsigned char>(seed+x+5*y);
            line[x*3+2]=static_cast<unsigned char>(seed+7*x+2*y);
        }
    }
    return bytes;
}
void patch32(std::string& bytes,std::size_t offset,std::uint32_t value) {
    if (offset+4>bytes.size()) throw std::runtime_error("BMP patch out of range");
    for (int i=0;i<4;++i) bytes[offset+static_cast<std::size_t>(i)]=static_cast<char>((value>>(8*i))&0xffu);
}
struct TempCleanup {
    files::Path path;
    ~TempCleanup() {
        std::error_code error;
        std::filesystem::remove_all(path,error);
    }
};
#ifdef _WIN32
struct EnvGuard {
    const wchar_t* name;
    std::wstring saved;
    bool had=false;
    explicit EnvGuard(const wchar_t* variable) : name(variable) {
        DWORD required=GetEnvironmentVariableW(name,nullptr,0);
        if (required>0) {
            saved.resize(required);
            DWORD written=GetEnvironmentVariableW(name,saved.data(),required);
            if (written>0 && written<required) {
                saved.resize(written);
                had=true;
            }
        }
    }
    ~EnvGuard() { SetEnvironmentVariableW(name,had ? saved.c_str() : nullptr); }
};
#endif
} // namespace

void verifyProjects() {
    auto temp=std::filesystem::temp_directory_path();
#ifdef _WIN32
    auto base=temp/(L"rad3d-projects-test-"+std::to_wstring(GetCurrentProcessId()));
#else
    auto base=temp/L"rad3d-projects-test";
#endif
    std::error_code cleanupError;
    std::filesystem::remove_all(base,cleanupError);
    std::filesystem::create_directories(base);
    TempCleanup cleanup{base};
    passed=0;

    // ------------------------------------------------------------------
    // 1. Empty library, default roots, environment handling.
    // ------------------------------------------------------------------
    Library missing(base/L"missing-library");
    check(missing.list().empty(),"list returns empty for a missing library root");
    check(missing.trash().empty(),"trash returns empty for a missing library root");
    check(!std::filesystem::exists(missing.root()),"read-only list/trash do not create the library root");
    Library defaultLibrary;
    check(!defaultLibrary.root().empty() && defaultLibrary.root()==projects::defaultRoot() &&
          defaultLibrary.root().filename()==L"projects","default Library root is <data root>/projects");
    check(projects::defaultRoot()==projects::defaultDataRoot()/L"projects" &&
          projects::defaultRoot().is_absolute(),"defaultRoot is an absolute projects folder under defaultDataRoot");
#ifdef _WIN32
    {
        EnvGuard guard(L"LOCALAPPDATA");
        auto local=base/L"localappdata";
        check(SetEnvironmentVariableW(L"LOCALAPPDATA",local.c_str())!=0,"LOCALAPPDATA can be overridden for the default-root test");
        check(projects::defaultDataRoot()==local/L"Rad3D" &&
              projects::defaultRoot()==local/L"Rad3D"/L"projects","defaultDataRoot follows LOCALAPPDATA");
        SetEnvironmentVariableW(L"LOCALAPPDATA",nullptr);
        check(projects::defaultDataRoot()==std::filesystem::temp_directory_path()/L"Rad3D" &&
              projects::defaultRoot()==std::filesystem::temp_directory_path()/L"Rad3D"/L"projects",
              "defaultDataRoot falls back to the temp directory without LOCALAPPDATA");
        SetEnvironmentVariableW(L"LOCALAPPDATA",L"");
        check(projects::defaultDataRoot()==std::filesystem::temp_directory_path()/L"Rad3D",
              "an empty LOCALAPPDATA also uses the temp fallback");
    }
#endif

    // ------------------------------------------------------------------
    // 2. Name normalization and validation.
    // ------------------------------------------------------------------
    check(projects::normalizeName(L"  我的工程.rad3d  ")==L"我的工程","normalizeName trims whitespace and strips .rad3d");
    check(projects::normalizeName(L"\tAlpha.RAD3D\r\n")==L"Alpha","normalizeName strips .rad3d case-insensitively");
    check(projects::normalizeName(L"  plain name  ")==L"plain name","normalizeName trims surrounding whitespace");
    check(projects::normalizeName(L"")==L"" && projects::normalizeName(L"   ")==L"" &&
          projects::normalizeName(L".rad3d")==L"","normalizeName maps empty and suffix-only input to empty");
    check(projects::normalizeName(L"v1.2-final")==L"v1.2-final","normalizeName keeps inner dots and hyphens");
    check(projects::validName(L"我的工程") && projects::validName(L"  padded  ") &&
          projects::validName(L"report.rad3d") && projects::validName(L"v1.2-final") &&
          projects::validName(L"a b") && projects::validName(L"x") && projects::validName(L"UPPER"),
          "validName accepts legal names including padded and .rad3d-suffixed input");
    check(projects::validName(std::wstring(120,L'a')) &&
          projects::validName(std::wstring(120,L'a')+L".rad3d"),"validName accepts names up to 120 characters");
    check(!projects::validName(std::wstring(121,L'a')) &&
          !projects::validName(std::wstring(120,L'a')+L"b.rad3d"),"validName rejects names over 120 characters");
    check(!projects::validName(L"") && !projects::validName(L"   ") &&
          !projects::validName(L".") && !projects::validName(L".."),"validName rejects empty and dot-only names");
    check(!projects::validName(L"a/b") && !projects::validName(L"a\\b") && !projects::validName(L"a:b") &&
          !projects::validName(L"a*b") && !projects::validName(L"a?b") && !projects::validName(L"a\"b") &&
          !projects::validName(L"a<b") && !projects::validName(L"a>b") && !projects::validName(L"a|b"),
          "validName rejects path separators and Windows-invalid characters");
    check(!projects::validName(L"tab\tname") && !projects::validName(L"line\nbreak") &&
          !projects::validName(L"cr\rname") && !projects::validName(std::wstring(L"del")+wchar_t(0x7f)) &&
          !projects::validName(std::wstring(L"nul")+wchar_t(0)+L"byte"),
          "validName rejects control characters and embedded NULs");
    check(!projects::validName(L"trail.") && !projects::validName(L"trail .") &&
          !projects::validName(L"trail.rad3d.") && projects::validName(L"trail "),
          "validName rejects trailing dots while trimming trailing spaces");
    check(!projects::validName(std::wstring(1,wchar_t(0xD800))) &&
          !projects::validName(std::wstring(1,wchar_t(0xDC00))) &&
          !projects::validName(std::wstring(L"ok")+wchar_t(0xD800)),"validName rejects malformed UTF-16");
    check(!projects::validName(L"CON") && !projects::validName(L"con") && !projects::validName(L"Prn") &&
          !projects::validName(L"AUX") && !projects::validName(L"NUL"),
          "validName rejects reserved device names case-insensitively");
    check(!projects::validName(L"COM1") && !projects::validName(L"com9") && !projects::validName(L"LPT1") &&
          !projects::validName(L"lpt9") && !projects::validName(L"COM1.rad3d") &&
          !projects::validName(L"nul.txt") && !projects::validName(L"NUL .rad3d"),
          "validName rejects reserved COM/LPT names including extension forms");
    check(projects::validName(L"COM0") && projects::validName(L"LPT10") &&
          projects::validName(L"CONSOLE") && projects::validName(L"nul_ok"),
          "validName allows names that merely resemble reserved devices");
    check(projects::validName(L"回收工程") && projects::validName(L"工程 2026") &&
          projects::normalizeName(L"回收工程.rad3d")==L"回收工程","Unicode names normalize and validate");

    // ------------------------------------------------------------------
    // 3. create + list.
    // ------------------------------------------------------------------
    {
        const auto root=base/L"library";
        Library lib(root);
        check(lib.ensure()==root && std::filesystem::is_directory(root) &&
              std::filesystem::is_directory(root/L"trash"),"ensure creates and returns the root with its trash folder");
        check(lib.ensure()==root,"ensure is idempotent");

        Document source;
        source.add(L"底座",Solid::box(20,10,5));
        source.add(L"凸台",Solid::box(5,5,5,{10,0,10}));
        check(source.revision()==2,"source document has history before creation");
        auto sourceId=source.documentId();
        auto alpha=lib.create(L"  Alpha.rad3d  ",source);
        auto beta=lib.create(L"Beta",source);
        check(alpha==root/L"Alpha.rad3d" && std::filesystem::exists(alpha),
              "create normalizes the name and writes <root>/Alpha.rad3d");
        check(beta==root/L"Beta.rad3d" && std::filesystem::exists(beta),
              "create writes the second project under its normalized name");
        auto infoA=files::inspect(alpha), infoB=files::inspect(beta);
        check(infoA.valid && infoB.valid && infoA.schemaVersion==7 && infoB.schemaVersion==7,
              "create writes schema version 7 projects");
        check(infoA.revision==0 && infoB.revision==0 && source.revision()==2,
              "create starts new projects at revision zero without touching the source");
        check(!infoA.documentId.empty() && !infoB.documentId.empty() &&
              infoA.documentId!=infoB.documentId && infoA.documentId!=sourceId && infoB.documentId!=sourceId,
              "each created project receives a fresh independent documentId");
        check(!std::filesystem::exists(projects::backupFor(alpha)) &&
              !std::filesystem::exists(projects::backupFor(beta)),"create does not create a backup for a new project");
        check(closeTo(volume(lib.open(alpha)),1125.0) && closeTo(volume(lib.open(beta)),1125.0),
              "created projects open with the source geometry");

        writeBytes(root/L"junk.rad3d.bak",std::string("junk backup"));
        writeBytes(root/L"junk.rad3d.lock",std::string());
        std::filesystem::create_directories(root/L"folder.rad3d");
        writeBytes(root/L"notes.txt",std::string("notes"));
        auto futurePath=root/L"future.rad3d";
        writeBytes(futurePath,archive::pack({{"manifest.json",
            R"({"schemaVersion":999,"units":"mm","nextId":1,"objects":[]})"}}));
        auto futureBytes=readBytes(futurePath);
        auto now=std::filesystem::file_time_type::clock::now();
        std::filesystem::last_write_time(futurePath,now-std::chrono::seconds(200));
        std::filesystem::last_write_time(alpha,now-std::chrono::seconds(100));
        std::filesystem::last_write_time(beta,now-std::chrono::seconds(50));

        auto items=lib.list();
        check(items.size()==3 && items[0].name==L"Beta" && items[1].name==L"Alpha" && items[2].name==L"future",
              "list skips non-project entries and sorts by modification time descending");
        check(items[1].path==alpha && items[0].path==beta && items[0].schemaVersion==7 &&
              items[0].revision==0 && items[0].bytes==infoB.bytes && items[0].valid && items[1].valid &&
              items[0].error.empty(),"list reports path, schema, revision, bytes, and validity");
        check(!items[0].backupAvailable && !items[1].backupAvailable,
              "list reports backup availability for active projects");
        auto delta=items[0].modifiedUnix-items[1].modifiedUnix;
        check(items[0].modifiedUnix>0 && items[1].modifiedUnix>0 && delta>=49 && delta<=51,
              "list reports modification times as Unix seconds in descending order");
        check(!items[2].valid && items[2].schemaVersion==0 && items[2].revision==0 &&
              !items[2].error.empty() && items[2].bytes==futureBytes.size() && !items[2].backupAvailable,
              "list reports a future-schema project as invalid without dropping it");

        std::filesystem::last_write_time(alpha,now-std::chrono::seconds(100));
        std::filesystem::last_write_time(beta,now-std::chrono::seconds(100));
        auto tied=lib.list();
        check(tied.size()==3 && tied[0].name==L"Alpha" && tied[1].name==L"Beta" && tied[2].name==L"future",
              "list breaks equal modification times by case-insensitive name");

        auto alphaBytes=readBytes(alpha);
        rejects([&]{ lib.create(L"alpha",source); },"create rejects an existing name case-insensitively");
        rejects([&]{ lib.create(L"  ALPHA.rad3d ",source); },"create rejects an existing name after normalization");
        rejects([&]{ lib.create(L"future",source); },"create never overwrites an invalid project file");
        auto conflictMessage=std::string();
        try { lib.create(L"Beta",source); }
        catch (const std::exception& error) { conflictMessage=error.what(); }
        check(conflictMessage.find("exists")!=std::string::npos,
              "duplicate-name errors explain that the name already exists");
        check(readBytes(alpha)==alphaBytes && std::filesystem::exists(alpha) && readBytes(futurePath)==futureBytes,
              "rejected create requests leave existing files byte-identical");
        auto entriesBeforeInvalid=entryNames(root);
        rejects([&]{ lib.create(L"bad/name",source); },"create rejects names containing path separators");
        rejects([&]{ lib.create(L"CON",source); },"create rejects reserved device names");
        rejects([&]{ lib.create(L"   ",source); },"create rejects blank names");
        rejects([&]{ lib.create(std::wstring(121,L'x'),source); },"create rejects over-long names");
        check(lib.list().size()==3 && entryNames(root)==entriesBeforeInvalid,
              "invalid names create no files and leave the library unchanged");
    }

    // ------------------------------------------------------------------
    // 4. copy: fresh identity, source bytes untouched, edit isolation.
    // ------------------------------------------------------------------
    {
        const auto root=base/L"copy";
        Library lib(root);
        lib.ensure();
        Document seed;
        seed.add(L"底座",Solid::box(20,10,5));
        seed.add(L"凸台",Solid::box(5,5,5,{10,0,10}));
        auto original=lib.create(L"Original",seed);
        {
            auto doc=lib.open(original);
            doc.add(L"附加",Solid::box(2,2,2,{30,0,0}));
            files::save(doc,original);
        }
        auto originalBak=projects::backupFor(original);
        check(files::inspect(original).valid && files::inspect(originalBak).valid,
              "copy setup produces a project with a valid backup");
        auto originalBytes=readBytes(original), originalBakBytes=readBytes(originalBak);
        auto originalInfo=files::inspect(original);
        auto originalVolume=volume(files::open(original));
        check(originalInfo.revision==1,"copy setup persisted revision one");

        auto duplicate=lib.copy(original,L"  CopyOfOriginal.rad3d  ");
        auto dupInfo=files::inspect(duplicate);
        check(duplicate==root/L"CopyOfOriginal.rad3d" && std::filesystem::exists(duplicate),
              "copy normalizes the new name and writes a new project");
        check(dupInfo.valid && dupInfo.schemaVersion==7 && dupInfo.revision==0 &&
              !dupInfo.documentId.empty() && dupInfo.documentId!=originalInfo.documentId,
              "copy creates a valid v7 project with an independent documentId at revision zero");
        check(!std::filesystem::exists(projects::backupFor(duplicate)),"copy creates no backup for the new project");
        check(readBytes(original)==originalBytes && readBytes(originalBak)==originalBakBytes,
              "copy leaves the source main file and its backup byte-identical");
        auto copied=lib.open(duplicate);
        check(copied.bodies().size()==3 && closeTo(volume(copied),originalVolume) &&
              copied.documentId()==dupInfo.documentId && copied.revision()==0,
              "copied project opens with the source geometry and its own identity");

        copied.add(L"副本新增",Solid::box(3,3,3,{40,0,0}));
        files::save(copied,duplicate);
        auto duplicateBytes=readBytes(duplicate);
        auto rereadOriginal=lib.open(original);
        auto rereadCopy=lib.open(duplicate);
        check(rereadOriginal.bodies().size()==3 && closeTo(volume(rereadOriginal),originalVolume) &&
              rereadOriginal.revision()==originalInfo.revision,
              "editing the copy does not change the original project");
        check(rereadCopy.bodies().size()==4 && closeTo(volume(rereadCopy),originalVolume+27) &&
              rereadCopy.revision()==1,"the modified copy persists its own changes");
        check(readBytes(original)==originalBytes && readBytes(originalBak)==originalBakBytes,
              "saving the copy leaves the original files byte-identical");

        rejects([&]{ lib.copy(original,L"copyoforiginal"); },"copy rejects an existing target name case-insensitively");
        rejects([&]{ lib.copy(original,L"Original"); },"copy rejects the source project's own name");
        check(readBytes(duplicate)==duplicateBytes && readBytes(original)==originalBytes &&
              readBytes(originalBak)==originalBakBytes,"rejected copy leaves every project byte-identical");
        rejects([&]{ lib.copy(original,L"bad/name"); },"copy rejects invalid target names");
        rejects([&]{ lib.copy(original,L"CON"); },"copy rejects reserved target names");
        rejects([&]{ lib.copy(root/L"NoSuchProject.rad3d",L"Ghost"); },"copy rejects a missing source");
        auto broken=root/L"Broken.rad3d";
        writeBytes(broken,std::string("this is not a rad3d archive"));
        auto brokenBytes=readBytes(broken);
        rejects([&]{ lib.copy(broken,L"BrokenCopy"); },"copy rejects a damaged source without a valid backup");
        check(!std::filesystem::exists(root/L"Ghost.rad3d") && !std::filesystem::exists(root/L"BrokenCopy.rad3d") &&
              readBytes(broken)==brokenBytes,"failed copies create no project and leave the source untouched");
    }

    // ------------------------------------------------------------------
    // 5. rename: names, backups, conflicts, case-only, damaged projects.
    // ------------------------------------------------------------------
    {
        const auto root=base/L"rename";
        Library lib(root);
        lib.ensure();
        Document seed;
        seed.add(L"座",Solid::box(6,6,6));
        auto one=lib.create(L"One",seed);
        auto two=lib.create(L"Two",seed);
        {
            auto doc=lib.open(one);
            doc.add(L"新块",Solid::box(2,2,2,{10,0,0}));
            files::save(doc,one);
        }
        check(std::filesystem::exists(projects::backupFor(one)) && !std::filesystem::exists(projects::backupFor(two)),
              "rename setup has one project with a backup and one without");
        auto oneBytes=readBytes(one), oneBakBytes=readBytes(projects::backupFor(one)), twoBytes=readBytes(two);

        auto uno=lib.rename(one,L"  Uno.rad3d  ");
        check(uno==root/L"Uno.rad3d" && std::filesystem::exists(uno) && !std::filesystem::exists(one) &&
              !std::filesystem::exists(projects::backupFor(one)),
              "rename moves the project and its backup to the normalized name");
        check(readBytes(uno)==oneBytes && readBytes(projects::backupFor(uno))==oneBakBytes &&
              readBytes(two)==twoBytes,"rename preserves payload, backup, and unrelated projects");
        auto renamedList=lib.list();
        check(!findProject(renamedList,L"One") && findProject(renamedList,L"Uno") && findProject(renamedList,L"Two"),
              "rename updates the active project list");
        auto renamedDoc=lib.open(uno);
        check(renamedDoc.bodies().size()==2 && renamedDoc.revision()==1 && closeTo(volume(renamedDoc),224.0),
              "renamed project opens with its content and revision");
        auto unoBytes=readBytes(uno);

        rejects([&]{ lib.rename(uno,L"Two"); },"rename rejects an existing target name");
        rejects([&]{ lib.rename(uno,L"tWo.rad3d"); },"rename rejects an existing target name case-insensitively");
        rejects([&]{ lib.rename(two,L"UNO"); },"rename rejects a target colliding case-insensitively with another project");
        check(std::filesystem::exists(uno) && std::filesystem::exists(projects::backupFor(uno)) &&
              std::filesystem::exists(two) && readBytes(uno)==unoBytes &&
              readBytes(projects::backupFor(uno))==oneBakBytes && readBytes(two)==twoBytes,
              "conflicting rename leaves source and target untouched");
        rejects([&]{ lib.rename(uno,L"bad/name"); },"rename rejects invalid target names");
        rejects([&]{ lib.rename(uno,L"CON"); },"rename rejects reserved target names");
        rejects([&]{ lib.rename(uno,L"   "); },"rename rejects blank target names");
        rejects([&]{ lib.rename(root/L"Ghost.rad3d",L"Ghost2"); },"rename rejects a missing source");
        check(std::filesystem::exists(uno) && readBytes(uno)==unoBytes &&
              !std::filesystem::exists(root/L"Ghost2.rad3d"),
              "failed rename requests leave the source untouched");

        auto noop=lib.rename(uno,L"Uno");
        check(noop==uno && hasExactEntry(root,L"Uno.rad3d") && hasExactEntry(root,L"Uno.rad3d.bak") &&
              readBytes(uno)==unoBytes,"renaming a project to its current name is a no-op");
        auto cased=lib.rename(uno,L"uNo");
        check(cased==root/L"uNo.rad3d" && hasExactEntry(root,L"uNo.rad3d") &&
              hasExactEntry(root,L"uNo.rad3d.bak") && !hasExactEntry(root,L"Uno.rad3d") &&
              !hasExactEntry(root,L"Uno.rad3d.bak"),
              "rename supports a case-only change for the project and its backup");
        check(readBytes(cased)==unoBytes && readBytes(projects::backupFor(cased))==oneBakBytes &&
              closeTo(volume(lib.open(cased)),224.0),"case-only rename preserves payload, backup, and content");

        auto deux=lib.rename(two,L"Deux");
        check(deux==root/L"Deux.rad3d" && std::filesystem::exists(deux) && !std::filesystem::exists(two) &&
              !std::filesystem::exists(projects::backupFor(deux)) && readBytes(deux)==twoBytes,
              "renaming a project without a backup does not invent one");

        auto broken=root/L"Broken.rad3d";
        writeBytes(broken,std::string("not a rad3d archive"));
        writeBytes(projects::backupFor(broken),unoBytes);
        auto brokenBytes=readBytes(broken), brokenBackup=readBytes(projects::backupFor(broken));
        auto broken2=lib.rename(broken,L"Broken2");
        check(broken2==root/L"Broken2.rad3d" && std::filesystem::exists(broken2) && !std::filesystem::exists(broken) &&
              std::filesystem::exists(projects::backupFor(broken2)) && readBytes(broken2)==brokenBytes &&
              readBytes(projects::backupFor(broken2))==brokenBackup,
              "rename moves a damaged project together with its backup without reading it");
        int version=0;
        bool usedBackup=false;
        auto rescued=lib.open(broken2,&version,&usedBackup);
        check(usedBackup && version==7 && rescued.bodies().size()==2 && closeTo(volume(rescued),224.0),
              "renamed damaged project still falls back to its backup");
    }

    // ------------------------------------------------------------------
    // 6. recycle + trash + restore.
    // ------------------------------------------------------------------
    {
        const auto root=base/L"recycle";
        Library lib(root);
        lib.ensure();
        auto trashRoot=root/L"trash";
        Document seed;
        seed.add(L"底座",Solid::box(20,10,5));
        seed.add(L"凸台",Solid::box(5,5,5,{10,0,10}));
        auto p1=lib.create(L"RecycleMe",seed);
        {
            auto doc=lib.open(p1);
            doc.add(L"第三件",Solid::box(4,4,4,{25,0,0}));
            files::save(doc,p1);
        }
        auto p1Bak=projects::backupFor(p1);
        check(std::filesystem::exists(p1Bak) && files::inspect(p1Bak).valid,
              "recycle setup produces a project with a valid backup");
        auto p1Bytes=readBytes(p1), p1BakBytes=readBytes(p1Bak);
        auto p1Volume=volume(files::open(p1));

        auto entry1=lib.recycle(p1);
        check(entry1.name==L"RecycleMe" && entry1.path.parent_path()==trashRoot &&
              entry1.path.extension()==L".rad3d" && entry1.path.filename()!=L"RecycleMe.rad3d",
              "recycle returns a trash entry with a unique payload name");
        check(!std::filesystem::exists(p1) && !std::filesystem::exists(p1Bak),
              "recycle removes the active project and its backup from the root");
        auto trashedBak1=projects::backupFor(entry1.path);
        check(std::filesystem::exists(entry1.path) && readBytes(entry1.path)==p1Bytes &&
              entry1.bytes==p1Bytes.size() && entry1.deletedUnix>0,
              "recycle moves the payload into the trash and reports its size and time");
        check(std::filesystem::exists(trashedBak1) && readBytes(trashedBak1)==p1BakBytes && entry1.backupAvailable,
              "recycle moves the backup alongside the project");
        auto sidecar1=sidecarFor(entry1.path);
        check(std::filesystem::exists(sidecar1) && sidecar1.parent_path()==trashRoot,
              "recycle writes a JSON sidecar in the trash directory");
        auto json1=readBytes(sidecar1);
        check(json1.find("\"name\"")!=std::string::npos && json1.find("RecycleMe")!=std::string::npos &&
              jsonInt(json1,"deletedAt")==entry1.deletedUnix,
              "trash sidecar records the original name and deletion time");
        check(!findProject(lib.list(),L"RecycleMe"),"a recycled project leaves the active list");
        auto trashList=lib.trash();
        check(trashList.size()==1 && trashList[0].name==L"RecycleMe" && trashList[0].path==entry1.path &&
              trashList[0].deletedUnix==entry1.deletedUnix && trashList[0].bytes==entry1.bytes &&
              trashList[0].backupAvailable,"trash lists the recycled project from its sidecar");
        check(closeTo(volume(lib.open(entry1.path)),p1Volume),"the project in the trash can still be opened");
        rejects([&]{ lib.recycle(entry1.path); },"recycle rejects a project that is already in the trash");
        rejects([&]{ lib.recycle(p1); },"recycle rejects a source that no longer exists in the root");
        rejects([&]{ lib.recycle(trashedBak1); },"recycle rejects a backup file");
        check(std::filesystem::exists(entry1.path) && std::filesystem::exists(trashedBak1) &&
              std::filesystem::exists(sidecar1),"rejected recycles leave the trash entry intact");

        Document second;
        second.add(L"球",Solid::sphere(4));
        auto p2=lib.create(L"Second",second);
        auto p2Volume=volume(files::open(p2));
        auto entry2=lib.recycle(p2);
        check(entry2.name==L"Second" && !entry2.backupAvailable &&
              !std::filesystem::exists(projects::backupFor(entry2.path)) && entry2.path!=entry1.path,
              "recycling a second project allocates a distinct id and reports the missing backup");
        check(!std::filesystem::exists(p2) && lib.trash().size()==2,"both recycled projects are listed in the trash");
        check(lib.trash()[0].deletedUnix>=lib.trash()[1].deletedUnix,"trash is ordered by deletion time descending");

        Document third;
        third.add(L"底板",Solid::box(8,8,2));
        auto p3=lib.create(L"回收工程",third);
        {
            auto doc=lib.open(p3);
            doc.add(L"孔柱",Solid::box(2,2,8,{3,3,2}));
            files::save(doc,p3);
        }
        auto entry3=lib.recycle(p3);
        auto sidecar3=sidecarFor(entry3.path);
        auto json3=readBytes(sidecar3);
        std::u8string utf8Name=u8"回收工程";
        auto utf8Needle=std::string(reinterpret_cast<const char*>(utf8Name.data()),utf8Name.size());
        check(entry3.name==L"回收工程" && json3.find(utf8Needle)!=std::string::npos &&
              jsonInt(json3,"deletedAt")==entry3.deletedUnix,
              "sidecar stores a non-ASCII original name as UTF-8");
        auto thirdList=lib.trash();
        auto thirdEntry=findTrash(thirdList,L"回收工程");
        check(thirdEntry && thirdEntry->path==entry3.path && thirdEntry->backupAvailable &&
              thirdEntry->bytes==files::inspect(entry3.path).bytes,
              "trash reads a UTF-8 sidecar back into the original name");

        // Controlled sidecar times, plus hand-made records that must be ignored.
        writeSidecarFor(entry1.path,"RecycleMe",1000);
        writeSidecarFor(entry2.path,"Second",2000);
        writeBytes(trashRoot/L"handmade.rad3d.bak",p1BakBytes);
        writeSidecarFor(trashRoot/L"handmade.rad3d","Handmade",3000);
        writeBytes(trashRoot/L"garbage.rad3d",p1Bytes);
        writeBytes(trashRoot/L"garbage.json",std::string("{not valid json"));
        writeBytes(trashRoot/L"orphan.json",std::string("{\"name\":\"Orphan\",\"deletedAt\":4000}"));
        writeBytes(trashRoot/L"evil.rad3d",p1Bytes);
        writeBytes(trashRoot/L"evil.json",std::string("{\"name\":\"../evil\",\"deletedAt\":5000}"));
        writeBytes(trashRoot/L"nosidecar.rad3d",p1Bytes);
        auto mixed=lib.trash();
        check(mixed.size()==4,"trash ignores malformed, orphaned, and untracked files");
        check(mixed.size()==4 && mixed[0].name==L"回收工程" && mixed[1].name==L"Handmade" &&
              mixed[2].name==L"Second" && mixed[3].name==L"RecycleMe",
              "trash sorts entries by recorded deletion time descending");
        check(mixed.size()==4 && mixed[0].deletedUnix>3000 && mixed[1].deletedUnix==3000 &&
              mixed[2].deletedUnix==2000 && mixed[3].deletedUnix==1000,
              "trash exposes the sidecar deletion times");
        auto handmade=findTrash(mixed,L"Handmade");
        check(handmade && handmade->path==trashRoot/L"handmade.rad3d" &&
              !std::filesystem::exists(handmade->path) && handmade->backupAvailable &&
              handmade->bytes==p1BakBytes.size(),
              "trash includes a backup-only entry and reports its payload size");
        check(!findTrash(mixed,L"Orphan") && !findTrash(mixed,L"evil") &&
              !findTrash(mixed,L"Garbage") && !findTrash(mixed,L"nosidecar"),
              "invalid trash records are omitted");

        // Restore with the recorded name.
        auto restored3=lib.restore(entry3.path);
        check(restored3==root/L"回收工程.rad3d" && std::filesystem::exists(restored3) &&
              !std::filesystem::exists(entry3.path) && !std::filesystem::exists(sidecar3) &&
              !std::filesystem::exists(projects::backupFor(entry3.path)),
              "restore moves the payload and backup back to the root and clears the sidecar");
        check(std::filesystem::exists(projects::backupFor(restored3)) && files::inspect(restored3).valid,
              "restored project keeps a valid backup");
        int version=0;
        bool usedBackup=true;
        auto restoredDoc=lib.open(restored3,&version,&usedBackup);
        check(version==7 && !usedBackup && restoredDoc.bodies().size()==2 &&
              restoredDoc.get(1).name==L"底板" && restoredDoc.get(2).name==L"孔柱" &&
              closeTo(volume(restoredDoc),160.0),"restored project opens normally with its geometry");
        auto listAfterRestore=lib.list();
        auto listedRestored=findProject(listAfterRestore,L"回收工程");
        check(listedRestored && listedRestored->valid && listedRestored->backupAvailable &&
              listedRestored->name==L"回收工程","restored project reappears in the active list with its backup");
        check(lib.trash().size()==3,"the restored record disappears from the trash list");

        // A replacement active project with the old name blocks the restore.
        Document placeholder;
        placeholder.add(L"新工程",Solid::box(2,3,4));
        auto replacement=lib.create(L"RecycleMe",placeholder);
        auto replacementBytes=readBytes(replacement);
        rejects([&]{ lib.restore(entry1.path); },"restore rejects the recorded name when a project with that name exists");
        check(readBytes(replacement)==replacementBytes && std::filesystem::exists(entry1.path) &&
              std::filesystem::exists(sidecar1) && std::filesystem::exists(trashedBak1),
              "conflicting restore leaves both the active project and the trash entry untouched");
        auto trashAfterConflict=lib.trash();
        check(findTrash(trashAfterConflict,L"RecycleMe") && findTrash(trashAfterConflict,L"Handmade") &&
              findTrash(trashAfterConflict,L"Second"),"conflicting restore keeps the entry listed in the trash");

        auto recovered=lib.restore(entry1.path,L"  Recovered.rad3d  ");
        check(recovered==root/L"Recovered.rad3d" && std::filesystem::exists(recovered) &&
              !std::filesystem::exists(entry1.path) && !std::filesystem::exists(sidecar1),
              "restore accepts an explicit replacement name");
        check(readBytes(recovered)==p1Bytes && std::filesystem::exists(projects::backupFor(recovered)) &&
              readBytes(projects::backupFor(recovered))==p1BakBytes,
              "restore with a replacement name preserves payload and backup bytes");
        auto recoveredDoc=lib.open(recovered,&version,&usedBackup);
        check(version==7 && !usedBackup && recoveredDoc.bodies().size()==3 &&
              closeTo(volume(recoveredDoc),p1Volume),"project restored under a new name opens with its original geometry");

        rejects([&]{ lib.restore(entry2.path,L"bad/name"); },"restore rejects an invalid replacement name");
        rejects([&]{ lib.restore(entry2.path,L"CON"); },"restore rejects a reserved replacement name");
        rejects([&]{ lib.restore(entry2.path,L"   "); },"restore rejects a blank replacement name");
        check(std::filesystem::exists(entry2.path) && std::filesystem::exists(sidecarFor(entry2.path)) &&
              !std::filesystem::exists(root/L"bad"),"failed restore with an invalid name leaves the trash entry intact");
        rejects([&]{ lib.restore(recovered); },"restore rejects an active project path");
        rejects([&]{ lib.restore(trashRoot/L"nosidecar.rad3d"); },"restore rejects a payload without a sidecar");
        rejects([&]{ lib.restore(trashRoot/L"garbage.rad3d"); },"restore rejects a malformed sidecar");
        rejects([&]{ lib.restore(trashRoot/L"evil.rad3d"); },"restore rejects a sidecar with an invalid project name");
        rejects([&]{ lib.restore(trashRoot/L"orphan.rad3d"); },"restore rejects a record whose payload is missing");
        rejects([&]{ lib.restore(base/L"external"/L"outside.rad3d"); },"restore rejects paths outside the trash");
        check(std::filesystem::exists(trashRoot/L"nosidecar.rad3d") && std::filesystem::exists(trashRoot/L"garbage.rad3d") &&
              std::filesystem::exists(trashRoot/L"evil.rad3d") && std::filesystem::exists(trashRoot/L"orphan.json") &&
              std::filesystem::exists(entry2.path),"rejected restores do not move or delete files");

        // Restore from a backup-only record, then restore the last regular entry.
        auto handmadePath=trashRoot/L"handmade.rad3d";
        auto handmadeBak=projects::backupFor(handmadePath);
        auto handmadeBytes=readBytes(handmadeBak);
        auto restoredBackup=lib.restore(handmadePath);
        check(restoredBackup==root/L"Handmade.rad3d" && std::filesystem::exists(restoredBackup) &&
              !std::filesystem::exists(handmadePath) && !std::filesystem::exists(handmadeBak) &&
              !std::filesystem::exists(trashRoot/L"handmade.json"),
              "restore promotes a backup-only trash entry into the root");
        check(readBytes(restoredBackup)==handmadeBytes && files::inspect(restoredBackup).valid &&
              files::open(restoredBackup).bodies().size()==2,
              "backup-only restore yields a valid project with the backup payload");
        auto restoredSecond=lib.restore(entry2.path,L"SecondRenamed");
        check(restoredSecond==root/L"SecondRenamed.rad3d" && std::filesystem::exists(restoredSecond) &&
              !std::filesystem::exists(entry2.path) && !std::filesystem::exists(projects::backupFor(restoredSecond)) &&
              closeTo(volume(lib.open(restoredSecond)),p2Volume),
              "restore with a new name works for a project without a backup");
        check(lib.trash().empty(),"valid trash entries are all restored while untracked junk remains ignored");
        auto finalList=lib.list();
        check(findProject(finalList,L"回收工程") && findProject(finalList,L"RecycleMe") &&
              findProject(finalList,L"Recovered") && findProject(finalList,L"Handmade") &&
              findProject(finalList,L"SecondRenamed") && !findProject(finalList,L"Second"),
              "restored projects coexist with the replacement active project");
    }

    // ------------------------------------------------------------------
    // 7. Backup fallback: corrupt / truncated main, untouched files, copy.
    // ------------------------------------------------------------------
    {
        const auto root=base/L"backup";
        Library lib(root);
        lib.ensure();
        Document seed;
        seed.add(L"底座",Solid::box(20,10,5));
        auto guarded=lib.create(L"Guarded",seed);
        auto bak=projects::backupFor(guarded);
        check(files::inspect(guarded).valid && files::inspect(guarded).revision==0 &&
              !std::filesystem::exists(bak),"create starts at revision zero without a backup");
        int version=0;
        bool usedBackup=true;
        auto editable=lib.open(guarded,&version,&usedBackup);
        check(version==7 && !usedBackup && editable.revision()==0 &&
              editable.documentId()==files::inspect(guarded).documentId,
              "healthy open reports version 7 and does not use a backup");
        editable.add(L"凸台",Solid::box(5,5,5,{10,0,10}));
        files::SaveOptions options;
        options.expectedRevision=0;
        options.expectedDocumentId=editable.documentId();
        auto receipt=files::save(editable,guarded,options);
        check(receipt.revision==1 && receipt.backupWritten && files::inspect(guarded).valid &&
              files::inspect(guarded).revision==1 && files::inspect(bak).valid && files::inspect(bak).revision==0,
              "guarded save advances the project and keeps the previous revision as backup");
        auto healthyList=lib.list();
        auto healthy=findProject(healthyList,L"Guarded");
        check(healthy && healthy->valid && healthy->schemaVersion==7 && healthy->revision==1 &&
              healthy->backupAvailable && closeTo(volume(lib.open(guarded)),1125.0),
              "list reports the healthy project's revision, backup availability, and geometry");

        auto mainBytes=readBytes(guarded), backupBytes=readBytes(bak);
        auto corrupt=mainBytes;
        corrupt[corrupt.size()/2]=static_cast<char>(corrupt[corrupt.size()/2]^0x5a);
        writeBytes(guarded,corrupt);
        auto damaged=files::inspect(guarded);
        check(damaged.exists && !damaged.valid && !damaged.error.empty() && damaged.bytes==corrupt.size(),
              "corrupting the main file makes inspect report invalid");
        rejects([&]{ files::open(guarded); },"files::open rejects the corrupt main file");
        auto damagedList=lib.list();
        auto damagedItem=findProject(damagedList,L"Guarded");
        check(damagedItem && !damagedItem->valid && damagedItem->backupAvailable && !damagedItem->error.empty(),
              "list marks the corrupt project invalid while reporting its valid backup");
        check(readBytes(guarded)==corrupt && readBytes(bak)==backupBytes,
              "listing a damaged project does not write any file");
        auto recovered=lib.open(guarded,&version,&usedBackup);
        check(usedBackup && version==7 && recovered.bodies().size()==1 && recovered.revision()==0 &&
              recovered.documentId()==editable.documentId() && closeTo(volume(recovered),1000.0),
              "Library::open falls back to the previous valid revision in the backup when the main file is corrupt");
        check(readBytes(guarded)==corrupt && readBytes(bak)==backupBytes && !files::inspect(guarded).valid,
              "backup fallback leaves the corrupt main and the backup untouched");
        auto rescued=lib.copy(guarded,L"Rescued");
        auto rescuedInfo=files::inspect(rescued);
        check(rescued==root/L"Rescued.rad3d" && rescuedInfo.valid && rescuedInfo.schemaVersion==7 &&
              rescuedInfo.revision==0 && !rescuedInfo.documentId.empty() &&
              rescuedInfo.documentId!=editable.documentId() && !std::filesystem::exists(projects::backupFor(rescued)),
              "copy of a damaged project falls back to its backup and creates a fresh v7 project");
        auto rescuedDoc=lib.open(rescued);
        check(rescuedDoc.bodies().size()==1 && closeTo(volume(rescuedDoc),1000.0) && rescuedDoc.revision()==0 &&
              rescuedDoc.documentId()==rescuedInfo.documentId,
              "backup-derived copy opens with the recovered geometry and a new identity");
        check(readBytes(guarded)==corrupt && readBytes(bak)==backupBytes,
              "copying a damaged project leaves the source main and backup untouched");
        auto rescuedList=lib.list();
        auto rescuedItem=findProject(rescuedList,L"Rescued");
        check(rescuedItem && rescuedItem->valid && !rescuedItem->backupAvailable && rescuedItem->revision==0,
              "list reports the rescued copy as valid without a backup");

        auto truncated=lib.create(L"Truncated",seed);
        {
            auto doc=lib.open(truncated);
            doc.add(L"凸台",Solid::box(5,5,5,{10,0,10}));
            files::save(doc,truncated);
        }
        check(files::inspect(projects::backupFor(truncated)).valid,"second project gets a backup before truncation");
        std::filesystem::resize_file(truncated,17);
        auto truncatedInfo=files::inspect(truncated);
        check(truncatedInfo.exists && !truncatedInfo.valid && truncatedInfo.bytes==17,
              "truncated main file is reported invalid");
        auto cutDoc=lib.open(truncated,&version,&usedBackup);
        check(usedBackup && version==7 && cutDoc.bodies().size()==1 && closeTo(volume(cutDoc),1000.0),
              "Library::open recovers a truncated main file from its backup");

        auto bothBad=lib.create(L"BothBad",seed);
        {
            auto doc=lib.open(bothBad);
            doc.add(L"凸台",Solid::box(5,5,5,{10,0,10}));
            files::save(doc,bothBad);
        }
        auto bothBak=projects::backupFor(bothBad);
        writeBytes(bothBad,std::string("garbage main"));
        writeBytes(bothBak,std::string("garbage backup"));
        auto bothMainBytes=readBytes(bothBad), bothBakBytes=readBytes(bothBak);
        usedBackup=true;
        rejects([&]{ lib.open(bothBad,&version,&usedBackup); },
                "open fails when both the main file and the backup are unreadable");
        check(usedBackup==false,"failed open reports that no backup was used");
        check(readBytes(bothBad)==bothMainBytes && readBytes(bothBak)==bothBakBytes,
              "failed open does not rewrite either file");
        rejects([&]{ lib.copy(bothBad,L"BothBadCopy"); },
                "copy fails when neither the main file nor its backup is readable");
        check(!std::filesystem::exists(root/L"BothBadCopy.rad3d"),"failed copy creates no project");
        rejects([&]{ lib.open(root/L"Missing.rad3d"); },"open rejects a missing project without a backup");
    }

    // ------------------------------------------------------------------
    // 8. Future versions, corrupt packages, and v3 fixtures.
    // ------------------------------------------------------------------
    {
        const auto root=base/L"versions";
        Library lib(root);
        lib.ensure();
        auto futurePath=root/L"future.rad3d";
        writeBytes(futurePath,archive::pack({{"manifest.json",
            R"({"schemaVersion":999,"units":"mm","nextId":1,"objects":[]})"}}));
        auto futureBytes=readBytes(futurePath);
        auto unsupportedPath=root/L"unsupported.rad3d";
        writeBytes(unsupportedPath,archive::pack({{"manifest.json",
            R"({"schemaVersion":4,"requiredFeatures":["future-geometry"],"units":"mm","nextId":1,"objects":[]})"}}));
        auto unsupportedBytes=readBytes(unsupportedPath);
        auto badPath=root/L"bad.rad3d";
        writeBytes(badPath,std::string("PK\x03\x04 this is not a usable archive"));
        auto badBytes=readBytes(badPath);

        auto listing=lib.list();
        check(listing.size()==3,"list includes unreadable project files");
        auto futureItem=findProject(listing,L"future");
        check(futureItem && !futureItem->valid && futureItem->schemaVersion==0 && futureItem->revision==0 &&
              !futureItem->error.empty() && futureItem->bytes==futureBytes.size() && !futureItem->backupAvailable,
              "list marks a future schema as invalid");
        auto unsupportedItem=findProject(listing,L"unsupported");
        check(unsupportedItem && !unsupportedItem->valid && !unsupportedItem->error.empty() &&
              unsupportedItem->bytes==unsupportedBytes.size(),"list marks a package requiring unknown features as invalid");
        auto badItem=findProject(listing,L"bad");
        check(badItem && !badItem->valid && !badItem->error.empty(),"list marks a corrupt package as invalid");
        rejects([&]{ lib.open(futurePath); },"Library::open rejects a future schema version");
        rejects([&]{ lib.open(unsupportedPath); },"Library::open rejects unknown required features");
        rejects([&]{ lib.open(badPath); },"Library::open rejects a corrupt package");
        check(readBytes(futurePath)==futureBytes && readBytes(unsupportedPath)==unsupportedBytes &&
              readBytes(badPath)==badBytes,"rejected opens do not modify the files");
        rejects([&]{ lib.copy(futurePath,L"FutureCopy"); },"copy rejects a future-version project");
        rejects([&]{ lib.copy(unsupportedPath,L"UnsupportedCopy"); },"copy rejects a package with unknown required features");
        rejects([&]{ lib.copy(badPath,L"BadCopy"); },"copy rejects a corrupt package without a backup");
        check(!std::filesystem::exists(root/L"FutureCopy.rad3d") &&
              !std::filesystem::exists(root/L"UnsupportedCopy.rad3d") &&
              !std::filesystem::exists(root/L"BadCopy.rad3d"),"rejected copies create no projects");

        auto fixtures=files::Path(RAD3D_FIXTURES)/L"v3";
        auto sample=fixtures/L"sample-a.rad3d";
        check(std::filesystem::exists(sample),"v3 fixture is available");
        auto sampleBytes=readBytes(sample);
        int version=0;
        bool usedBackup=true;
        auto legacy=lib.open(sample,&version,&usedBackup);
        check(version==3 && !usedBackup && legacy.bodies().size()==1 && legacy.sketches().size()==2 &&
              legacy.revision()==0 && !legacy.documentId().empty(),
              "Library::open reads the v3 fixture and reports version 3");
        check(readBytes(sample)==sampleBytes,"opening a v3 fixture does not write to it");
        auto legacyAgain=lib.open(sample,&version,&usedBackup);
        check(!usedBackup && version==3 && legacyAgain.documentId()!=legacy.documentId(),
              "each open of a legacy project allocates a fresh document id");
        auto constrained=lib.open(fixtures/L"constrained.rad3d",&version,&usedBackup);
        check(version==3 && !usedBackup && constrained.bodies().empty() && constrained.sketches().size()==1,
              "Library::open reads the constrained v3 fixture");
        auto legacyVolume=volume(legacy);
        check(legacyVolume>0,"v3 fixture geometry is loaded");

        auto upgraded=lib.copy(sample,L"SampleCopy");
        auto upgradeInfo=files::inspect(upgraded);
        check(upgraded==root/L"SampleCopy.rad3d" && upgradeInfo.valid && upgradeInfo.schemaVersion==7 &&
              upgradeInfo.revision==0 && !upgradeInfo.documentId.empty() &&
              upgradeInfo.documentId!=legacy.documentId(),
              "copy converts a v3 fixture into a fresh v7 project");
        check(readBytes(sample)==sampleBytes,"copying a v3 fixture leaves the source untouched");
        auto upgradeList=lib.list();
        auto upgradeItem=findProject(upgradeList,L"SampleCopy");
        check(upgradeItem && upgradeItem->valid && upgradeItem->schemaVersion==7 && upgradeItem->revision==0 &&
              !upgradeItem->backupAvailable,"list reports the migrated copy as valid schema 7 at revision zero");
        auto upgradedDoc=lib.open(upgraded,&version,&usedBackup);
        check(version==7 && !usedBackup && upgradedDoc.bodies().size()==1 && upgradedDoc.sketches().size()==2 &&
              closeTo(volume(upgradedDoc),legacyVolume,1e-3) && upgradedDoc.documentId()==upgradeInfo.documentId,
              "copied v3 geometry is readable as v7");
        upgradedDoc.add(L"新增块",Solid::box(4,4,4));
        files::save(upgradedDoc,upgraded);
        check(files::inspect(upgraded).revision==1 && files::inspect(upgraded).schemaVersion==7 &&
              std::filesystem::exists(projects::backupFor(upgraded)),
              "the migrated copy can be edited and saved as v7 with a backup");
        auto savedUpgrade=files::open(upgraded,&version);
        check(version==7 && savedUpgrade.bodies().size()==2 && savedUpgrade.sketches().size()==2 &&
              closeTo(volume(savedUpgrade),legacyVolume+64.0,1e-3),
              "saved v7 migration retains old and new geometry");
        check(readBytes(sample)==sampleBytes,"source v3 fixture remains byte-identical after migration");

        auto legacyPath=root/L"Legacy.rad3d";
        writeBytes(legacyPath,sampleBytes);
        auto legacyList=lib.list();
        auto legacyItem=findProject(legacyList,L"Legacy");
        check(legacyItem && legacyItem->valid && legacyItem->schemaVersion==3 && legacyItem->revision==0 &&
              !legacyItem->backupAvailable,"list reports a v3 project as valid schema 3 at revision zero");
        auto legacyDoc=lib.open(legacyPath,&version,&usedBackup);
        check(version==3 && !usedBackup && legacyDoc.bodies().size()==1 &&
              closeTo(volume(legacyDoc),legacyVolume,1e-3) && readBytes(legacyPath)==sampleBytes,
              "a v3 project inside the library opens with version 3 without being rewritten");

        auto v4fixtures=files::Path(RAD3D_FIXTURES)/L"v4";
        auto v4sample=v4fixtures/L"sample-a.rad3d";
        auto v4sampleBytes=readBytes(v4sample);
        auto v4constrainedBytes=readBytes(v4fixtures/L"constrained.rad3d");
        check(v4sampleBytes.size()==9000 && v4constrainedBytes.size()==1028,"v4 fixtures are available");
        int v4version=0;
        bool v4Backup=true;
        auto v4doc=lib.open(v4sample,&v4version,&v4Backup);
        check(v4version==4 && !v4Backup && v4doc.bodies().size()==1 && v4doc.sketches().size()==2 &&
              v4doc.revision()==0 && !v4doc.documentId().empty(),
              "Library::open reads the v4 fixture and reports version 4 without a backup");
        check(readBytes(v4sample)==v4sampleBytes,"opening a v4 fixture does not write to it");
        auto v4copy=lib.copy(v4sample,L"V4SampleCopy");
        auto v4copyInfo=files::inspect(v4copy);
        check(v4copy==root/L"V4SampleCopy.rad3d" && v4copyInfo.valid && v4copyInfo.schemaVersion==7 &&
              v4copyInfo.revision==0 && !v4copyInfo.documentId.empty() &&
              v4copyInfo.documentId!=v4doc.documentId(),
              "copy converts a v4 fixture into a fresh v7 project with an independent identity");
        auto v4copyDoc=lib.open(v4copy,&v4version,&v4Backup);
        check(v4version==7 && !v4Backup && v4copyDoc.bodies().size()==1 && v4copyDoc.sketches().size()==2 &&
              closeTo(volume(v4copyDoc),23482.4071053,1e-3),
              "copied v4 fixture content is readable as v7");
        check(readBytes(v4sample)==v4sampleBytes,"copying a v4 fixture leaves the source byte-identical");
        auto v4copyItem=findProject(lib.list(),L"V4SampleCopy");
        check(v4copyItem && v4copyItem->valid && v4copyItem->schemaVersion==7 && v4copyItem->revision==0 &&
              !v4copyItem->backupAvailable,
              "list reports the v4-migrated copy as valid schema 7 at revision zero");
        auto legacyV4=root/L"LegacyV4.rad3d";
        writeBytes(legacyV4,v4constrainedBytes);
        auto legacyV4Item=findProject(lib.list(),L"LegacyV4");
        check(legacyV4Item && legacyV4Item->valid && legacyV4Item->schemaVersion==4 &&
              legacyV4Item->revision==0 && !legacyV4Item->backupAvailable,
              "list reports a v4 project as valid schema 4 at revision zero");
        auto legacyV4Doc=lib.open(legacyV4,&v4version,&v4Backup);
        check(v4version==4 && !v4Backup && legacyV4Doc.bodies().empty() &&
              legacyV4Doc.sketches().size()==1 && legacyV4Doc.sketches()[0].constraints.size()==6 &&
              readBytes(legacyV4)==v4constrainedBytes,
              "a v4 project inside the library opens as version 4 without being rewritten");
    }

    // ------------------------------------------------------------------
    // 9. Path confinement: external files and trash internals are rejected.
    // ------------------------------------------------------------------
    {
        const auto root=base/L"security";
        Library lib(root);
        lib.ensure();
        auto external=base/L"external";
        std::filesystem::create_directories(external);
        auto outside=external/L"Outside.rad3d";
        {
            Document doc;
            doc.add(L"外部",Solid::box(9,9,9));
            files::save(doc,outside);
        }
        auto outsideBytes=readBytes(outside);
        Document insideSeed;
        insideSeed.add(L"内部",Solid::box(5,5,5));
        auto inside=lib.create(L"Inside",insideSeed);
        auto insideBytes=readBytes(inside);

        rejects([&]{ lib.recycle(outside); },"recycle rejects a project outside the library root");
        check(std::filesystem::exists(outside) && readBytes(outside)==outsideBytes && lib.trash().empty(),
              "external project is untouched by a rejected recycle");
        rejects([&]{ lib.rename(outside,L"Stolen"); },"rename rejects a source outside the library root");
        check(std::filesystem::exists(outside) && !std::filesystem::exists(external/L"Stolen.rad3d") &&
              !std::filesystem::exists(root/L"Stolen.rad3d"),"external project is untouched by a rejected rename");

        auto entry=lib.recycle(inside);
        auto entrySidecar=sidecarFor(entry.path);
        auto entryBackup=projects::backupFor(entry.path);
        rejects([&]{ lib.recycle(entry.path); },"recycle rejects a project already in the trash");
        rejects([&]{ lib.recycle(inside); },"recycle rejects an active path that no longer exists");
        check(std::filesystem::exists(entry.path) && std::filesystem::exists(entrySidecar) &&
              !std::filesystem::exists(inside),"rejected recycles leave the trash entry intact");
        rejects([&]{ lib.rename(entry.path,L"Escaped"); },"rename rejects a source inside the trash");
        rejects([&]{ lib.rename(entryBackup,L"Escaped"); },"rename rejects a backup file as a source");
        check(std::filesystem::exists(entry.path) && !std::filesystem::exists(root/L"Escaped.rad3d") &&
              !std::filesystem::exists(root/L"Escaped.rad3d.bak"),
              "trash entry is untouched by rejected rename requests");

        rejects([&]{ lib.create(L"../Evil",insideSeed); },"create rejects parent-directory traversal names");
        rejects([&]{ lib.create(L"sub/Evil",insideSeed); },"create rejects names containing a forward slash");
        rejects([&]{ lib.create(L"sub\\Evil",insideSeed); },"create rejects names containing a backslash");
        rejects([&]{ lib.create(L"..",insideSeed); },"create rejects dot-dot");
        rejects([&]{ lib.copy(outside,L"../Evil"); },"copy rejects traversal target names");
        rejects([&]{ lib.copy(outside,L"a/b"); },"copy rejects separator target names");
        rejects([&]{ lib.rename(outside,L"../Evil"); },"rename rejects traversal target names");
        rejects([&]{ lib.restore(entry.path,L"../Evil"); },"restore rejects traversal replacement names");
        rejects([&]{ lib.restore(entry.path,L"..\\Evil"); },"restore rejects backslash replacement names");
        check(!std::filesystem::exists(base/L"Evil.rad3d") && !std::filesystem::exists(root.parent_path()/L"Evil.rad3d") &&
              !std::filesystem::exists(root/L"Evil.rad3d") && std::filesystem::exists(entry.path) &&
              std::filesystem::exists(entrySidecar),
              "traversal attempts create nothing and leave the trash entry intact");

        rejects([&]{ lib.restore(outside); },"restore rejects a path outside the trash");
        rejects([&]{ lib.restore(root/L"Inside.rad3d"); },"restore rejects an active project path");
        rejects([&]{ lib.restore(root/L"trash"/L"missing.rad3d"); },"restore rejects a missing trash entry");
        check(std::filesystem::exists(outside) && readBytes(outside)==outsideBytes,
              "rejected restores leave external files untouched");

        std::filesystem::create_directories(root/L"DirProject.rad3d");
        rejects([&]{ lib.recycle(root/L"DirProject.rad3d"); },"recycle rejects a directory that merely ends in .rad3d");
        rejects([&]{ lib.rename(root/L"DirProject.rad3d",L"Other"); },"rename rejects a directory that merely ends in .rad3d");
        check(!findProject(lib.list(),L"DirProject") && std::filesystem::is_directory(root/L"DirProject.rad3d"),
              "directories named like projects are ignored by list and left in place");

        auto restored=lib.restore(entry.path);
        check(restored==root/L"Inside.rad3d" && std::filesystem::exists(restored) &&
              readBytes(restored)==insideBytes && lib.trash().empty(),
              "valid trash entries can still be restored after rejected requests");
        rejects([&]{ lib.recycle(root/L"Outside.rad3d"); },"recycle does not accept a non-existent root-relative path");
    }

    // ------------------------------------------------------------------
    // 10. R20 thumbnail sidecars: validation, list flags, copy, rename,
    //     recycle and restore consistency.
    // ------------------------------------------------------------------
    {
        const auto root=base/L"thumbs-api";
        Library lib(root);
        lib.ensure();
        Document seed;
        seed.add(L"底座",Solid::box(20,10,5));
        auto bmpA=makeBmp(240,160,17);
        auto bmpB=makeBmp(240,160,91);
        auto tinyBmp=makeBmp(1,1,5);
        check(bmpA.size()==54u+720u*160u && tinyBmp.size()==58u,
              "thumbnail BMP fixtures have the canonical 24-bit padded layout");

        auto probe=root/L"Sample.rad3d";
        auto probeThumb=projects::thumbnailFor(probe);
        check(probeThumb==root/L"Sample.rad3d.thumb.bmp" && probeThumb.parent_path()==root,
              "thumbnailFor appends .thumb.bmp beside the project file");
        check(projects::thumbnailFor(root/L"sub"/L"A.rad3d")==root/L"sub"/L"A.rad3d.thumb.bmp" &&
              projects::thumbnailFor(probe)!=projects::backupFor(probe),
              "thumbnailFor preserves the project directory and differs from the backup sidecar");
        check(!projects::hasThumbnail(probe) && !std::filesystem::exists(probeThumb),
              "a project without a sidecar reports no thumbnail");

        projects::writeThumbnail(probe,tinyBmp);
        check(std::filesystem::exists(probeThumb) && readBytes(probeThumb)==tinyBmp &&
              projects::hasThumbnail(probe),
              "writeThumbnail accepts a minimal valid 24-bit BMP and writes the sidecar byte-for-byte");
        projects::writeThumbnail(probe,bmpA);
        check(readBytes(probeThumb)==bmpA && projects::hasThumbnail(probe),
              "writeThumbnail atomically replaces an existing sidecar with the new BMP");

        rejects([&]{ projects::writeThumbnail(probe,std::string()); },
                "writeThumbnail rejects empty data");
        rejects([&]{ projects::writeThumbnail(probe,std::string("BM")); },
                "writeThumbnail rejects a truncated header");
        rejects([&]{ projects::writeThumbnail(probe,std::string("this is not a bitmap file but it is long enough to pass a naive length check....")); },
                "writeThumbnail rejects garbage that lacks the BM magic");
        auto badMagic=bmpA; badMagic[0]='X';
        rejects([&]{ projects::writeThumbnail(probe,badMagic); },
                "writeThumbnail rejects corrupted magic");
        rejects([&]{ projects::writeThumbnail(probe,bmpA.substr(0,bmpA.size()-1)); },
                "writeThumbnail rejects a truncated BMP");
        rejects([&]{ projects::writeThumbnail(probe,bmpA+std::string(1,'\0')); },
                "writeThumbnail rejects trailing bytes after the pixel data");
        auto badBpp=bmpA; badBpp[28]=32; badBpp[29]=0;
        rejects([&]{ projects::writeThumbnail(probe,badBpp); },
                "writeThumbnail rejects non-24-bit BMP data");
        auto badWidth=bmpA; patch32(badWidth,18,0);
        rejects([&]{ projects::writeThumbnail(probe,badWidth); },
                "writeThumbnail rejects a zero-width BMP");
        auto badHeight=bmpA; patch32(badHeight,22,0xFFFF0000u);
        rejects([&]{ projects::writeThumbnail(probe,badHeight); },
                "writeThumbnail rejects an impossible height");
        auto huge=bmpA; patch32(huge,18,4096);
        rejects([&]{ projects::writeThumbnail(probe,huge); },
                "writeThumbnail rejects BMP dimensions beyond the thumbnail limit");
        auto badOffset=bmpA; patch32(badOffset,10,600000);
        rejects([&]{ projects::writeThumbnail(probe,badOffset); },
                "writeThumbnail rejects a pixel offset outside the buffer");
        auto badHeader=bmpA; patch32(badHeader,14,12);
        rejects([&]{ projects::writeThumbnail(probe,badHeader); },
                "writeThumbnail rejects a BMP without a BITMAPINFOHEADER");
        auto wrongDeclared=bmpA; patch32(wrongDeclared,2,static_cast<std::uint32_t>(bmpA.size()-4));
        rejects([&]{ projects::writeThumbnail(probe,wrongDeclared); },
                "writeThumbnail rejects a declared size that disagrees with its bytes");
        auto badImageSize=bmpA; patch32(badImageSize,34,16);
        rejects([&]{ projects::writeThumbnail(probe,badImageSize); },
                "writeThumbnail rejects an image size that disagrees with its dimensions");
        rejects([&]{ projects::writeThumbnail(root,bmpA); },
                "writeThumbnail rejects a directory path");
        rejects([&]{ projects::writeThumbnail(root/L"plain.txt",bmpA); },
                "writeThumbnail rejects a non-project file name");
        check(readBytes(probeThumb)==bmpA && projects::hasThumbnail(probe),
              "rejected thumbnail writes leave the previous sidecar intact");
        auto dirBlocked=root/L"DirBlocked.rad3d";
        auto dirBlockedThumb=projects::thumbnailFor(dirBlocked);
        std::filesystem::create_directory(dirBlockedThumb);
        auto entriesBeforeBlockedWrite=entryNames(root);
        rejects([&]{ projects::writeThumbnail(dirBlocked,bmpA); },
                "writeThumbnail reports a write failure when the sidecar path cannot be committed");
        check(std::filesystem::is_directory(dirBlockedThumb) && !projects::hasThumbnail(dirBlocked) &&
              entryNames(root)==entriesBeforeBlockedWrite,
              "a blocked sidecar path is left intact with no staging files after a failed write");
        std::filesystem::remove_all(dirBlockedThumb);

        auto corruptProbe=root/L"CorruptProbe.rad3d";
        auto corruptSidecar=projects::thumbnailFor(corruptProbe);
        writeBytes(corruptSidecar,std::string("BM this is not a valid bitmap sidecar"));
        check(!projects::hasThumbnail(corruptProbe),
              "hasThumbnail rejects a non-empty corrupt sidecar");
        writeBytes(corruptSidecar,std::string());
        check(!projects::hasThumbnail(corruptProbe),
              "hasThumbnail rejects an empty sidecar");
        writeBytes(corruptSidecar,bmpB.substr(0,bmpB.size()/2));
        check(!projects::hasThumbnail(corruptProbe),
              "hasThumbnail rejects a truncated BMP sidecar");
        writeBytes(corruptSidecar,bmpB);
        check(projects::hasThumbnail(corruptProbe),
              "hasThumbnail accepts a complete valid sidecar");

        auto alpha=lib.create(L"Alpha",seed);
        auto beta=lib.create(L"Beta",seed);
        auto gamma=lib.create(L"Gamma",seed);
        check(!projects::hasThumbnail(alpha) && !projects::hasThumbnail(beta) &&
              !projects::hasThumbnail(gamma) && !std::filesystem::exists(projects::thumbnailFor(gamma)),
              "create writes no thumbnail sidecar on its own");
        auto alphaBytes=readBytes(alpha);
        projects::writeThumbnail(alpha,bmpA);
        projects::writeThumbnail(beta,bmpB);
        auto listed=lib.list();
        auto listedAlpha=findProject(listed,L"Alpha");
        auto listedBeta=findProject(listed,L"Beta");
        auto listedGamma=findProject(listed,L"Gamma");
        check(listed.size()==3 && listedAlpha && listedBeta && listedGamma &&
              listedAlpha->hasThumbnail && listedBeta->hasThumbnail && !listedGamma->hasThumbnail,
              "list reports hasThumbnail from valid sidecars and false when none exists");
        check(listedAlpha->valid && listedBeta->valid && listedGamma->valid &&
              listedAlpha->revision==0 && listedAlpha->bytes==files::inspect(alpha).bytes &&
              listedAlpha->path==alpha && listedAlpha->name==L"Alpha",
              "thumbnail sidecars do not alter the project metadata reported by list");
        check(readBytes(alpha)==alphaBytes && projects::hasThumbnail(alpha),
              "writing thumbnail sidecars leaves the project payload byte-identical");

        auto orphan=root/L"Orphan.rad3d.thumb.bmp";
        writeBytes(orphan,bmpA);
        rejects([&]{ lib.create(L"Orphan",seed); },
                "create rejects a name with an orphaned thumbnail sidecar");
        rejects([&]{ lib.copy(alpha,L"Orphan"); },
                "copy rejects a target with an orphaned thumbnail sidecar");
        check(!std::filesystem::exists(root/L"Orphan.rad3d") && readBytes(orphan)==bmpA,
              "orphaned thumbnail sidecars block name reuse without being modified");
        check(!findProject(lib.list(),L"Orphan") && !findTrash(lib.trash(),L"Orphan"),
              "an orphaned thumbnail sidecar is never listed as a project or trash entry");

        auto alphaCopy=lib.copy(alpha,L"AlphaCopy");
        check(projects::hasThumbnail(alphaCopy) &&
              readBytes(projects::thumbnailFor(alphaCopy))==bmpA &&
              readBytes(projects::thumbnailFor(alpha))==bmpA && readBytes(alpha)==alphaBytes,
              "copy carries a valid thumbnail sidecar byte-for-byte and leaves the source untouched");
        auto listedCopy=findProject(lib.list(),L"AlphaCopy");
        check(listedCopy && listedCopy->hasThumbnail && listedCopy->valid && listedCopy->name==L"AlphaCopy",
              "list reports the thumbnail carried to a copied project");
        auto alphaCopyBytes=readBytes(projects::thumbnailFor(alphaCopy));
        auto alphaCopyPayload=readBytes(alphaCopy);
        rejects([&]{ lib.copy(alpha,L"AlphaCopy"); },
                "copy still rejects an existing target name case-insensitively");
        check(readBytes(projects::thumbnailFor(alphaCopy))==alphaCopyBytes &&
              readBytes(alphaCopy)==alphaCopyPayload,
              "rejected copy leaves the existing target project and its thumbnail untouched");
        auto gammaCopy=lib.copy(gamma,L"GammaCopy");
        check(files::inspect(gammaCopy).valid && !projects::hasThumbnail(gammaCopy) &&
              !std::filesystem::exists(projects::thumbnailFor(gammaCopy)),
              "copy of a project without a thumbnail creates a valid project with no sidecar");
        auto corruptSource=lib.create(L"CorruptSource",seed);
        writeBytes(projects::thumbnailFor(corruptSource),std::string("garbage thumbnail"));
        auto corruptCopy=lib.copy(corruptSource,L"CorruptSourceCopy");
        check(files::inspect(corruptCopy).valid && !projects::hasThumbnail(corruptCopy) &&
              !std::filesystem::exists(projects::thumbnailFor(corruptCopy)) &&
              readBytes(projects::thumbnailFor(corruptSource))==std::string("garbage thumbnail"),
              "copy ignores an invalid source thumbnail and creates no target sidecar");

        // A source whose main file is damaged falls back to its backup for the
        // payload; a valid thumbnail sidecar is still carried to the fresh copy.
        auto salvaged=lib.create(L"Salvaged",seed);
        {
            auto doc=lib.open(salvaged);
            doc.add(L"附加",Solid::box(2,2,2,{30,0,0}));
            files::save(doc,salvaged);
        }
        projects::writeThumbnail(salvaged,bmpB);
        writeBytes(salvaged,std::string("corrupt main payload"));
        {
            int version=0;
            bool usedBackup=false;
            auto rescued=lib.open(salvaged,&version,&usedBackup);
            check(usedBackup && version==7 && rescued.bodies().size()==1 &&
                  projects::hasThumbnail(salvaged) &&
                  readBytes(projects::thumbnailFor(salvaged))==bmpB &&
                  readBytes(salvaged)==std::string("corrupt main payload"),
                  "open falls back to the backup without touching the damaged main file or thumbnail sidecar");
        }
        auto salvagedCopy=lib.copy(salvaged,L"SalvagedCopy");
        check(projects::hasThumbnail(salvaged) && projects::hasThumbnail(salvagedCopy) &&
              readBytes(projects::thumbnailFor(salvagedCopy))==bmpB &&
              files::inspect(salvagedCopy).valid && lib.open(salvagedCopy).bodies().size()==1 &&
              lib.open(salvagedCopy).revision()==0,
              "copy from a backup-fallback source still carries the thumbnail sidecar");
        check(readBytes(salvaged)==std::string("corrupt main payload") && projects::hasThumbnail(salvaged),
              "copying a damaged source leaves its corrupt main file and thumbnail untouched");
    }
    {
        const auto root=base/L"thumbs-rename";
        Library lib(root);
        lib.ensure();
        Document seed;
        seed.add(L"座",Solid::box(6,6,6));
        auto bmpA=makeBmp(240,160,21);
        auto bmpB=makeBmp(240,160,73);
        auto one=lib.create(L"One",seed);
        {
            auto doc=lib.open(one);
            doc.add(L"新块",Solid::box(2,2,2,{10,0,0}));
            files::save(doc,one);
        }
        projects::writeThumbnail(one,bmpA);
        auto two=lib.create(L"Two",seed);
        projects::writeThumbnail(two,bmpB);
        auto three=lib.create(L"Three",seed);
        auto four=lib.create(L"Four",seed);
        writeBytes(projects::thumbnailFor(four),std::string("not a bmp"));
        auto five=lib.create(L"Five",seed);
        std::filesystem::create_directory(projects::thumbnailFor(five));
        auto oneBytes=readBytes(one), oneBakBytes=readBytes(projects::backupFor(one));
        auto uno=lib.rename(one,L"  Uno.rad3d  ");
        check(uno==root/L"Uno.rad3d" && std::filesystem::exists(uno) &&
              !std::filesystem::exists(one) && !std::filesystem::exists(projects::thumbnailFor(one)) &&
              readBytes(projects::thumbnailFor(uno))==bmpA && projects::hasThumbnail(uno),
              "rename moves the thumbnail sidecar to the new project name with identical bytes");
        check(readBytes(uno)==oneBytes && readBytes(projects::backupFor(uno))==oneBakBytes &&
              readBytes(projects::thumbnailFor(two))==bmpB,
              "rename keeps payload and backup intact while unrelated thumbnails are untouched");
        auto listed=lib.list();
        auto listedUno=findProject(listed,L"Uno");
        auto listedTwo=findProject(listed,L"Two");
        auto listedThree=findProject(listed,L"Three");
        auto listedFour=findProject(listed,L"Four");
        check(listedUno && listedTwo && listedThree && listedFour && listedUno->hasThumbnail &&
              listedTwo->hasThumbnail && !listedThree->hasThumbnail && !listedFour->hasThumbnail,
              "list reports moved, preserved, missing, and invalid thumbnails after rename");
        auto cased=lib.rename(uno,L"uNo");
        check(cased==root/L"uNo.rad3d" && hasExactEntry(root,L"uNo.rad3d") &&
              hasExactEntry(root,L"uNo.rad3d.thumb.bmp") &&
              !hasExactEntry(root,L"Uno.rad3d.thumb.bmp") &&
              readBytes(projects::thumbnailFor(cased))==bmpA && projects::hasThumbnail(cased),
              "case-only rename moves the thumbnail sidecar along with the project");
        auto noop=lib.rename(cased,L"uNo");
        check(noop==cased && readBytes(projects::thumbnailFor(noop))==bmpA &&
              hasExactEntry(root,L"uNo.rad3d.thumb.bmp"),
              "renaming to the current name leaves the thumbnail sidecar untouched");
        auto twoBytes=readBytes(two), twoThumbBytes=readBytes(projects::thumbnailFor(two));
        rejects([&]{ lib.rename(cased,L"Two"); },
                "rename rejects a target whose thumbnail sidecar belongs to another project");
        check(std::filesystem::exists(cased) && readBytes(projects::thumbnailFor(cased))==bmpA &&
              readBytes(two)==twoBytes && readBytes(projects::thumbnailFor(two))==twoThumbBytes,
              "conflicting rename leaves both thumbnail sidecars untouched");
        auto orphanTarget=projects::thumbnailFor(root/L"ThreeMoved.rad3d");
        writeBytes(orphanTarget,bmpB);
        rejects([&]{ lib.rename(three,L"ThreeMoved"); },
                "rename rejects a target with an orphaned thumbnail sidecar");
        check(std::filesystem::exists(three) && !std::filesystem::exists(root/L"ThreeMoved.rad3d") &&
              readBytes(orphanTarget)==bmpB && !projects::hasThumbnail(three),
              "orphaned target thumbnails block rename without being overwritten");
        auto quatre=lib.rename(four,L"Quatre");
        check(quatre==root/L"Quatre.rad3d" && !std::filesystem::exists(projects::thumbnailFor(four)) &&
              readBytes(projects::thumbnailFor(quatre))==std::string("not a bmp") &&
              !projects::hasThumbnail(quatre) && !findProject(lib.list(),L"Four") &&
              findProject(lib.list(),L"Quatre"),
              "rename keeps even an invalid sidecar associated with its project without reporting a thumbnail");
        rejects([&]{ lib.rename(five,L"FiveMoved"); },
                "rename rejects a project whose thumbnail path is a directory");
        check(std::filesystem::exists(five) && !std::filesystem::exists(root/L"FiveMoved.rad3d") &&
              std::filesystem::is_directory(projects::thumbnailFor(five)),
              "a directory at the thumbnail path blocks rename without moving the project");
        std::filesystem::remove_all(projects::thumbnailFor(five));
    }
    {
        const auto root=base/L"thumbs-trash";
        Library lib(root);
        lib.ensure();
        Document seed;
        seed.add(L"底座",Solid::box(20,10,5));
        auto bmpA=makeBmp(240,160,31);
        auto bmpB=makeBmp(240,160,63);
        auto keep=lib.create(L"Keep",seed);
        projects::writeThumbnail(keep,bmpA);
        auto other=lib.create(L"Other",seed);
        projects::writeThumbnail(other,bmpB);
        auto plain=lib.create(L"Plain",seed);
        auto keepThumbBytes=readBytes(projects::thumbnailFor(keep));
        auto keepEntry=lib.recycle(keep);
        check(keepEntry.hasThumbnail && keepEntry.name==L"Keep" &&
              !std::filesystem::exists(projects::thumbnailFor(keep)) &&
              std::filesystem::exists(projects::thumbnailFor(keepEntry.path)) &&
              readBytes(projects::thumbnailFor(keepEntry.path))==keepThumbBytes,
              "recycle moves the thumbnail sidecar into the trash beside the payload");
        auto trashedKeep=findTrash(lib.trash(),L"Keep");
        check(trashedKeep && trashedKeep->hasThumbnail && trashedKeep->path==keepEntry.path,
              "trash reports hasThumbnail for a recycled project");
        auto otherEntry=lib.recycle(other);
        auto plainEntry=lib.recycle(plain);
        check(otherEntry.hasThumbnail && readBytes(projects::thumbnailFor(otherEntry.path))==bmpB &&
              !plainEntry.hasThumbnail && !std::filesystem::exists(projects::thumbnailFor(plainEntry.path)),
              "recycle differentiates projects with and without thumbnails");
        auto trashList=lib.trash();
        auto trashedOther=findTrash(trashList,L"Other");
        auto trashedPlain=findTrash(trashList,L"Plain");
        check(trashList.size()==3 && trashedOther && trashedOther->hasThumbnail &&
              trashedPlain && !trashedPlain->hasThumbnail,
              "trash list carries thumbnail flags for all recycled entries");

        auto restoredKeep=lib.restore(keepEntry.path);
        check(restoredKeep==root/L"Keep.rad3d" && projects::hasThumbnail(restoredKeep) &&
              readBytes(projects::thumbnailFor(restoredKeep))==bmpA &&
              !std::filesystem::exists(projects::thumbnailFor(keepEntry.path)),
              "restore with the recorded name brings the thumbnail sidecar back to the library root");
        auto listedKeep=findProject(lib.list(),L"Keep");
        check(listedKeep && listedKeep->hasThumbnail,
              "restored project is listed with hasThumbnail");
        auto restoredOther=lib.restore(otherEntry.path,L"  SecondName.rad3d  ");
        check(restoredOther==root/L"SecondName.rad3d" && projects::hasThumbnail(restoredOther) &&
              readBytes(projects::thumbnailFor(restoredOther))==bmpB &&
              !std::filesystem::exists(root/L"Other.rad3d.thumb.bmp") &&
              !std::filesystem::exists(projects::thumbnailFor(otherEntry.path)),
              "restore under a replacement name moves the thumbnail to the new sidecar name");
        auto listedSecond=findProject(lib.list(),L"SecondName");
        check(listedSecond && listedSecond->hasThumbnail && !findProject(lib.list(),L"Other"),
              "list reflects the replacement name and its thumbnail");

        // A conflicting restore keeps the trashed thumbnail and backup intact.
        auto keepAgain=lib.recycle(restoredKeep);
        auto replacement=lib.create(L"Keep",seed);
        auto replacementBytes=readBytes(replacement);
        check(keepAgain.hasThumbnail && !projects::hasThumbnail(replacement) &&
              readBytes(projects::thumbnailFor(keepAgain.path))==bmpA,
              "second recycle of Keep carries the thumbnail while the replacement has none");
        rejects([&]{ lib.restore(keepAgain.path); },
                "restore rejects the recorded name when the trashed project has a thumbnail");
        check(std::filesystem::exists(keepAgain.path) &&
              std::filesystem::exists(projects::thumbnailFor(keepAgain.path)) &&
              readBytes(projects::thumbnailFor(keepAgain.path))==bmpA &&
              readBytes(replacement)==replacementBytes && !projects::hasThumbnail(replacement),
              "conflicting restore preserves the trash thumbnail and the active replacement");
        auto keptEntry=findTrash(lib.trash(),L"Keep");
        check(keptEntry && keptEntry->hasThumbnail,
              "conflicting restore keeps the thumbnail reported by trash");
        auto keepRestored=lib.restore(keepAgain.path,L"KeepRestored");
        check(keepRestored==root/L"KeepRestored.rad3d" && projects::hasThumbnail(keepRestored) &&
              readBytes(projects::thumbnailFor(keepRestored))==bmpA &&
              !std::filesystem::exists(projects::thumbnailFor(keepAgain.path)) &&
              findProject(lib.list(),L"Keep") && !findProject(lib.list(),L"Keep")->hasThumbnail,
              "restore with a replacement name moves the thumbnail and leaves the same-named project untouched");

        // An orphan sidecar at the target name blocks restore.
        auto orphanTarget=projects::thumbnailFor(root/L"BlockedTarget.rad3d");
        writeBytes(orphanTarget,bmpB);
        rejects([&]{ lib.restore(plainEntry.path,L"BlockedTarget"); },
                "restore rejects a target with an orphaned thumbnail sidecar");
        check(std::filesystem::exists(plainEntry.path) &&
              !std::filesystem::exists(root/L"BlockedTarget.rad3d") &&
              readBytes(orphanTarget)==bmpB,
              "orphaned target thumbnail blocks restore and remains untouched");
        auto plainRestored=lib.restore(plainEntry.path,L"PlainRestored");
        check(plainRestored==root/L"PlainRestored.rad3d" && files::inspect(plainRestored).valid &&
              !projects::hasThumbnail(plainRestored) &&
              !std::filesystem::exists(projects::thumbnailFor(plainRestored)) &&
              !findProject(lib.list(),L"Plain"),
              "restoring a project without a thumbnail creates no sidecar");
        check(lib.trash().empty(),"all thumbnail-carrying trash entries were restored");

        // Backup-only trash entry with a thumbnail: deleting the trashed main
        // payload still lists and restores the project via its backup + thumbnail.
        auto bakOnly=lib.create(L"BakOnly",seed);
        {
            auto doc=lib.open(bakOnly);
            doc.add(L"备份体",Solid::box(3,3,3,{20,0,0}));
            files::save(doc,bakOnly);
        }
        projects::writeThumbnail(bakOnly,bmpB);
        auto bakEntry=lib.recycle(bakOnly);
        check(bakEntry.hasThumbnail && std::filesystem::exists(projects::backupFor(bakEntry.path)) &&
              std::filesystem::exists(projects::thumbnailFor(bakEntry.path)),
              "recycled project with a backup and thumbnail carries both into the trash");
        std::filesystem::remove(bakEntry.path);
        auto backupOnly=findTrash(lib.trash(),L"BakOnly");
        check(backupOnly && backupOnly->hasThumbnail && backupOnly->backupAvailable &&
              backupOnly->path==bakEntry.path,
              "trash lists a backup-only entry with hasThumbnail");
        auto backupOnlyRestored=lib.restore(bakEntry.path);
        check(backupOnlyRestored==root/L"BakOnly.rad3d" && files::inspect(backupOnlyRestored).valid &&
              projects::hasThumbnail(backupOnlyRestored) &&
              readBytes(projects::thumbnailFor(backupOnlyRestored))==bmpB &&
              !std::filesystem::exists(projects::thumbnailFor(bakEntry.path)),
              "restore promotes a backup-only entry together with its thumbnail");
        auto listedBak=findProject(lib.list(),L"BakOnly");
        check(lib.trash().empty() && listedBak && listedBak->hasThumbnail,
              "trash is empty and the backup-only project is listed with its thumbnail after restore");
    }
    {
        const auto root=base/L"thumbs-edge";
        Library lib(root);
        lib.ensure();
        Document seed;
        seed.add(L"体",Solid::box(4,4,4));
        auto dirThumb=lib.create(L"DirThumb",seed);
        std::filesystem::create_directory(projects::thumbnailFor(dirThumb));
        rejects([&]{ lib.recycle(dirThumb); },
                "recycle rejects a project whose thumbnail path is a directory");
        check(std::filesystem::exists(dirThumb) && std::filesystem::is_directory(projects::thumbnailFor(dirThumb)) &&
              lib.trash().empty(),
              "a directory at the thumbnail path leaves recycle from moving the project");
        std::filesystem::remove_all(projects::thumbnailFor(dirThumb));
        auto dirEntry=lib.recycle(dirThumb);
        check(!dirEntry.hasThumbnail && !std::filesystem::exists(projects::thumbnailFor(dirEntry.path)) &&
              lib.restore(dirEntry.path)==root/L"DirThumb.rad3d",
              "a project recycled without a thumbnail restores without one");

        auto bad=lib.create(L"BadThumb",seed);
        writeBytes(projects::thumbnailFor(bad),std::string("garbage in the sidecar"));
        auto badEntry=lib.recycle(bad);
        auto badTrash=findTrash(lib.trash(),L"BadThumb");
        check(!badEntry.hasThumbnail && std::filesystem::exists(projects::thumbnailFor(badEntry.path)) &&
              readBytes(projects::thumbnailFor(badEntry.path))==std::string("garbage in the sidecar") &&
              badTrash && !badTrash->hasThumbnail,
              "recycle carries an invalid sidecar along but does not report it as a thumbnail");
        auto badRestored=lib.restore(badEntry.path,L"BadThumbRestored");
        check(badRestored==root/L"BadThumbRestored.rad3d" && !projects::hasThumbnail(badRestored) &&
              std::filesystem::exists(projects::thumbnailFor(badRestored)) &&
              readBytes(projects::thumbnailFor(badRestored))==std::string("garbage in the sidecar"),
              "restore keeps an invalid sidecar associated without reporting a thumbnail");

        // A valid sidecar of an active project is never reused or overwritten
        // by a rejected create for the same name.
        auto stale=lib.create(L"StaleName",seed);
        projects::writeThumbnail(stale,makeBmp(240,160,55));
        auto staleBytes=readBytes(projects::thumbnailFor(stale));
        rejects([&]{ lib.create(L"staleName.rad3d",seed); },
                "create rejects a name whose active project has a thumbnail sidecar");
        check(readBytes(projects::thumbnailFor(stale))==staleBytes &&
              findProject(lib.list(),L"StaleName")->hasThumbnail,
              "rejected create never overwrites or drops the existing project thumbnail");
    }

    std::cout<<"PROJECTS PASS="<<passed<<std::endl;
}
