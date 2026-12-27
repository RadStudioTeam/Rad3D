#include <rad3d/files.hpp>
#include <rad3d/constraints.hpp>
#include "archive.hpp"
#include "../sketch/pattern_json.hpp"
#include "../sketch/edit_tools.hpp"
#include <rapidjson/document.h>
#include <rapidjson/writer.h>
#include <rapidjson/stringbuffer.h>
#include <fstream>
#include <sstream>
#include <random>
#include <atomic>
#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>
#include <string_view>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace rad3d::files {
namespace {
constexpr int kSchema=22;
bool extendedTool(const ToolParams& t) {
    return ((t.kind==ToolKind::Scale || t.kind==ToolKind::Split) &&
            (t.vector.x || t.vector.y || t.vector.z)) ||
           (t.kind==ToolKind::Align && t.elements.size()==3) ||
           (t.kind==ToolKind::OffsetFaces && t.keep);
}
void check(bool ok) {
    if (!ok) throw std::runtime_error("Invalid or unsupported file");
}
void check(bool ok,const char* what) {
    if (!ok) throw std::runtime_error(std::string("Invalid or unsupported file: ")+what);
}
std::string extension(const Path& p) {
    auto s=p.extension().string();
    for (auto& c:s) c=char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string read(const Path& path) {
    auto n=std::filesystem::file_size(path);
    check(n>0 && n<=archive::limit);
    std::ifstream in(path,std::ios::binary);
    in.exceptions(std::ios::failbit|std::ios::badbit);
    std::string bytes(size_t(n),'\0');
    in.read(bytes.data(),std::streamsize(n));
    return bytes;
}
#ifndef _WIN32
void syncParentDirectory(const Path& parent) noexcept {
    int flags=O_RDONLY;
#ifdef O_DIRECTORY
    flags|=O_DIRECTORY;
#endif
#ifdef O_CLOEXEC
    flags|=O_CLOEXEC;
#endif
    int fd=::open(parent.c_str(),flags);
    if (fd>=0) {
        (void)::fsync(fd);
        (void)::close(fd);
    }
}
#endif

void syncFileAndRename(const Path& staged,const Path& target) {
    auto parent=target.parent_path();
    if (parent.empty()) parent=Path(".");
    if (target.filename().empty() || target.filename()=="." || target.filename()=="..")
        throw std::runtime_error("Invalid destination file path");
    std::error_code ec;
    if (!std::filesystem::is_regular_file(staged,ec) || ec)
        throw std::runtime_error("临时文件不存在或不是常规文件");
    const auto sz=std::filesystem::file_size(staged,ec);
    if (ec || sz==0)
        throw std::runtime_error("临时文件为空，拒绝替换目标文件");
#ifdef _WIN32
    HANDLE f=CreateFileW(staged.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (f==INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot open staging file for flush");
    const bool flushed=FlushFileBuffers(f)!=0;
    const bool closed=CloseHandle(f)!=0;
    if (!flushed || !closed) throw std::runtime_error("Cannot flush staging file");
    if (!MoveFileExW(staged.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("Cannot commit file");
#else
    int fd=::open(staged.c_str(),O_RDONLY|O_CLOEXEC);
    if (fd<0)
        throw std::runtime_error("无法打开临时文件进行同步: "+std::string(std::strerror(errno)));
    int synced=::fsync(fd);
    while (synced!=0 && errno==EINTR) synced=::fsync(fd);
    const int syncErr=errno;
    (void)::close(fd);
    if (synced!=0)
        throw std::runtime_error("临时文件 fsync 失败: "+std::string(std::strerror(syncErr)));
    if (::rename(staged.c_str(),target.c_str())!=0)
        throw std::runtime_error("原子替换目标文件失败: "+std::string(std::strerror(errno)));
    syncParentDirectory(parent);
#endif
}

Path createExclusiveStagingFile(const Path& parent,const char* prefix) {
    static std::atomic<unsigned long long> sequence{0};
    for (int attempt=0;attempt<64;++attempt) {
        const auto serial=sequence.fetch_add(1,std::memory_order_relaxed);
#ifdef _WIN32
        const auto pid=static_cast<unsigned long long>(GetCurrentProcessId());
#else
        const auto pid=static_cast<unsigned long long>(::getpid());
#endif
        std::string name=std::string(prefix)+std::to_string(pid)+"-"+
                         std::to_string(serial)+"-"+
                         std::to_string(static_cast<unsigned long long>(std::random_device{}()))+".tmp";
        Path candidate=parent/Path(name.begin(),name.end());
#ifdef _WIN32
        HANDLE f=CreateFileW(candidate.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (f!=INVALID_HANDLE_VALUE) {
            CloseHandle(f);
            return candidate;
        }
        if (GetLastError()!=ERROR_FILE_EXISTS && GetLastError()!=ERROR_ALREADY_EXISTS)
            throw std::runtime_error("Cannot create staging file");
#else
        int fd=::open(candidate.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
        if (fd>=0) {
            (void)::close(fd);
            return candidate;
        }
        if (errno!=EEXIST)
            throw std::runtime_error("无法创建临时写入文件（目标目录可能只读或不存在）: "+
                                     std::string(std::strerror(errno)));
#endif
    }
    throw std::runtime_error("无法分配唯一的临时写入文件");
}

// Stage on the same volume/directory. Never truncate an existing destination in place.
// The temporary file is uniquely created with exclusive access, fully written and
// flushed/fsynced before atomic rename; any failure removes only our own temp file.
void replace(const Path& path,const std::string& bytes) {
    check(!bytes.empty() && bytes.size()<=archive::limit,"payload size");
    auto parent=path.parent_path();
    if (parent.empty()) parent=Path(".");
    if (path.filename().empty() || path.filename()=="." || path.filename()=="..")
        throw std::runtime_error("Invalid destination file path");
    static std::atomic<unsigned long long> sequence{0};
#ifdef _WIN32
    Path temp;
    HANDLE f=INVALID_HANDLE_VALUE;
    for (int attempt=0;attempt<64;++attempt) {
        const auto serial=sequence.fetch_add(1,std::memory_order_relaxed);
        std::string name="rad3d-tmp-"+std::to_string(GetCurrentProcessId())+"-"+
                         std::to_string(serial)+"-"+std::to_string(std::random_device{}())+".tmp";
        temp=parent/Path(name.begin(),name.end());
        f=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (f!=INVALID_HANDLE_VALUE) break;
        if (GetLastError()!=ERROR_FILE_EXISTS && GetLastError()!=ERROR_ALREADY_EXISTS)
            throw std::runtime_error("Cannot create staging file");
    }
    if (f==INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot allocate unique staging file");
    bool ok=false;
    try {
        size_t offset=0;
        ok=true;
        while (offset<bytes.size()) {
            DWORD written=0;
            const DWORD chunk=static_cast<DWORD>(std::min(bytes.size()-offset,size_t(1u<<20)));
            if (!WriteFile(f,bytes.data()+offset,chunk,&written,nullptr) || written==0) { ok=false; break; }
            offset+=written;
        }
        if (ok && !FlushFileBuffers(f)) ok=false;
        if (!CloseHandle(f)) ok=false;
        f=INVALID_HANDLE_VALUE;
        if (!ok || !MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(temp.c_str());
            throw std::runtime_error("Cannot commit file");
        }
    } catch (...) {
        if (f!=INVALID_HANDLE_VALUE) CloseHandle(f);
        DeleteFileW(temp.c_str());
        throw;
    }
#else
    Path temp;
    int fd=-1;
    for (int attempt=0;attempt<64;++attempt) {
        const auto serial=sequence.fetch_add(1,std::memory_order_relaxed);
        const auto pid=static_cast<unsigned long long>(::getpid());
        std::string name="rad3d-tmp-"+std::to_string(pid)+"-"+std::to_string(serial)+"-"+
                         std::to_string(static_cast<unsigned long long>(std::random_device{}()))+".tmp";
        temp=parent/Path(name.begin(),name.end());
        fd=::open(temp.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
        if (fd>=0) break;
        if (errno!=EEXIST)
            throw std::runtime_error("无法创建临时写入文件（目标目录可能只读或不存在）: "+
                                     std::string(std::strerror(errno)));
    }
    if (fd<0) throw std::runtime_error("无法分配唯一的临时写入文件");
    bool closed=false;
    try {
        size_t offset=0;
        while (offset<bytes.size()) {
            const ssize_t n=::write(fd,bytes.data()+offset,bytes.size()-offset);
            if (n<0) {
                if (errno==EINTR) continue;
                throw std::runtime_error("写入临时文件失败: "+std::string(std::strerror(errno)));
            }
            if (n==0) throw std::runtime_error("写入临时文件时发生短写（0 字节）");
            offset+=static_cast<size_t>(n);
        }
        int synced=::fsync(fd);
        while (synced!=0 && errno==EINTR) synced=::fsync(fd);
        if (synced!=0)
            throw std::runtime_error("临时文件 fsync 失败: "+std::string(std::strerror(errno)));
        if (::close(fd)!=0) {
            closed=true;
            throw std::runtime_error("关闭临时文件失败: "+std::string(std::strerror(errno)));
        }
        closed=true;
        if (::rename(temp.c_str(),path.c_str())!=0)
            throw std::runtime_error("原子替换目标文件失败: "+std::string(std::strerror(errno)));
        syncParentDirectory(parent);
    } catch (...) {
        if (!closed) (void)::close(fd);
        (void)::unlink(temp.c_str());
        throw;
    }
#endif
}
Path backupPath(const Path& path) {
    auto backup=path;
    backup+=L".bak";
    return backup;
}
class SaveLock {
public:
    explicit SaveLock(const Path& target) {
        auto lock=target;
        lock+=L".lock";
#ifdef _WIN32
        handle=CreateFileW(lock.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,
                           OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (handle==INVALID_HANDLE_VALUE)
            throw std::runtime_error("Another save is in progress or lock failed");
#elif defined(__APPLE__)
        // Keep the inode stable across writers. Closing the descriptor releases
        // the advisory lock even if iPadOS terminates the application.
        fd=::open(lock.c_str(),O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
        if (fd<0 || ::flock(fd,LOCK_EX|LOCK_NB)!=0) {
            if (fd>=0) ::close(fd);
            throw std::runtime_error("Another save is in progress or lock failed");
        }
#else
        lockPath=lock;
        if (std::filesystem::exists(lockPath)) throw std::runtime_error("Another save is in progress");
        std::ofstream(lockPath)<<"lock";
#endif
    }
    ~SaveLock() {
#ifdef _WIN32
        if (handle!=INVALID_HANDLE_VALUE) CloseHandle(handle);
#elif defined(__APPLE__)
        ::close(fd);
#else
        std::error_code ec;
        std::filesystem::remove(lockPath,ec);
#endif
    }
    SaveLock(const SaveLock&)=delete;
    SaveLock& operator=(const SaveLock&)=delete;
private:
#ifdef _WIN32
    HANDLE handle=INVALID_HANDLE_VALUE;
#elif defined(__APPLE__)
    int fd=-1;
#else
    Path lockPath;
#endif
};
std::string entry(int id,bool mesh) {
    return (mesh ? "meshes/" : "bodies/")+std::to_string(id)+(mesh ? ".stl" : ".brep");
}
std::wstring decode(const rapidjson::Value& s) {
    check(s.IsString() && s.GetStringLength()>0 && s.GetStringLength()<=4096);
    std::string name(s.GetString(),s.GetStringLength());
    check(name.find('\0')==std::string::npos);
    return Path(std::u8string(name.begin(),name.end())).wstring();
}
const rapidjson::Value& member(const rapidjson::Value& obj,const char* key) {
    check(obj.IsObject() && obj.HasMember(key));
    return obj[key];
}
int integer(const rapidjson::Value& obj,const char* key) {
    auto& v=member(obj,key);
    check(v.IsInt());
    return v.GetInt();
}
std::string sketchEntry(int id) { return "sketches/"+std::to_string(id)+".json"; }

// ---- R18 feature history helpers (schema 6+) ----
constexpr size_t maxFeatureText=4096;
constexpr size_t maxErrorText=65536;
constexpr size_t maxFeatures=4096;
constexpr size_t maxListItems=10000;

std::wstring decodeText(const rapidjson::Value& s,bool allowEmpty) {
    check(s.IsString());
    const auto length=s.GetStringLength();
    check((allowEmpty || length>0) && length<=maxFeatureText,"string length");
    std::string name(s.GetString(),length);
    check(name.find('\0')==std::string::npos,"string nul");
    return Path(std::u8string(name.begin(),name.end())).wstring();
}
bool validUtf8(const std::string& text) {
    size_t i=0;
    while (i<text.size()) {
        const auto c=static_cast<unsigned char>(text[i]);
        if (c<0x80) { ++i; continue; }
        size_t extra=0;
        unsigned int code=0;
        if ((c&0xE0)==0xC0) { extra=1; code=c&0x1Fu; }
        else if ((c&0xF0)==0xE0) { extra=2; code=c&0x0Fu; }
        else if ((c&0xF8)==0xF0) { extra=3; code=c&0x07u; }
        else return false;
        if (i+extra>=text.size()) return false;
        for (size_t k=1;k<=extra;++k) {
            const auto d=static_cast<unsigned char>(text[i+k]);
            if ((d&0xC0)!=0x80) return false;
            code=(code<<6)|(d&0x3Fu);
        }
        if ((extra==1 && code<0x80) || (extra==2 && code<0x800) ||
            (extra==3 && code<0x10000) || code>0x10FFFF || (code>=0xD800 && code<=0xDFFF))
            return false;
        i+=extra+1;
    }
    return true;
}
std::string encodeText(const std::wstring& name,bool allowEmpty) {
    const auto text=Path(name).u8string();
    std::string result(text.begin(),text.end());
    check((allowEmpty || !result.empty()) && result.size()<=maxFeatureText &&
          result.find('\0')==std::string::npos && validUtf8(result),"feature name");
    return result;
}
// ---- R20 appearance helpers (schema 7) ----
// Canonical persisted form: color is uppercase "#RRGGBB"; material is trimmed
// of leading/trailing ASCII whitespace and is 1..64 UTF-8 bytes without any
// control characters (0x00..0x1F, 0x7F).
constexpr size_t maxMaterialBytes=64;
constexpr const char* legacyColor="#4A90D9";
constexpr const char* legacyMaterial="ABS";
bool hexUpper(char c) {
    return (c>='0'&&c<='9')||(c>='A'&&c<='F');
}
bool hexAny(char c) {
    return hexUpper(c)||(c>='a'&&c<='f');
}
// Writer-side canonicalization mirrors Document::setAppearance: hex digits are
// accepted in either case and stored uppercase, material is trimmed and then
// checked. Invalid metadata fails the save instead of producing an unreadable
// v7 file.
std::string canonicalColor(const std::string& value) {
    check(value.size()==7 && value[0]=='#',"color format");
    std::string text=value;
    for (size_t i=1;i<text.size();++i) {
        check(hexAny(text[i]),"color format");
        if (text[i]>='a' && text[i]<='f') text[i]=char(text[i]-'a'+'A');
    }
    return text;
}
std::string canonicalMaterial(const std::string& value) {
    const auto first=value.find_first_not_of(" \t\r\n");
    check(first!=std::string::npos,"material empty");
    const auto last=value.find_last_not_of(" \t\r\n");
    auto text=value.substr(first,last-first+1);
    check(text.size()<=maxMaterialBytes,"material length");
    for (unsigned char c:text) check(c>=0x20 && c!=0x7f,"material control character");
    check(validUtf8(text),"material utf8");
    return text;
}
// Reader-side validation for v7 is strict: the manifest must already store the
// canonical uppercase "#RRGGBB" spelling. Lowercase hex is rejected rather than
// silently normalized; material is trimmed/validated like setAppearance.
std::string readColor(const rapidjson::Value& obj,const char* key) {
    auto& value=member(obj,key);
    check(value.IsString(),"color string");
    const std::string text(value.GetString(),value.GetStringLength());
    check(text.size()==7 && text[0]=='#',"color format");
    for (size_t i=1;i<text.size();++i) check(hexUpper(text[i]),"color format");
    return text;
}
std::string readMaterial(const rapidjson::Value& obj,const char* key) {
    auto& value=member(obj,key);
    check(value.IsString(),"material string");
    return canonicalMaterial(std::string(value.GetString(),value.GetStringLength()));
}
std::string featureBaseBodyEntry(int id,bool mesh) {
    return "feature-base/bodies/"+std::to_string(id)+(mesh ? ".stl" : ".brep");
}
std::string featureBaseSketchEntry(int id) {
    return "feature-base/sketches/"+std::to_string(id)+".json";
}
const char* featureKindName(FeatureKind kind) {
    switch (kind) {
    case FeatureKind::SketchForm: return "sketch_form";
    case FeatureKind::ToolApply: return "tool_apply";
    case FeatureKind::Loft: return "loft";
    case FeatureKind::Sweep: return "sweep";
    }
    throw std::runtime_error("Invalid feature kind");
}
FeatureKind parseFeatureKind(const rapidjson::Value& value) {
    check(value.IsString(),"feature kind");
    const std::string_view text(value.GetString(),value.GetStringLength());
    if (text=="sketch_form") return FeatureKind::SketchForm;
    if (text=="tool_apply") return FeatureKind::ToolApply;
    if (text=="sweep") return FeatureKind::Sweep;
    if (text=="loft") return FeatureKind::Loft;
    throw std::runtime_error("Unknown feature kind");
}
const char* featureOpName(FeatureOp op) {
    switch (op) {
    case FeatureOp::NewBody: return "new_body";
    case FeatureOp::Merge: return "merge";
    case FeatureOp::CutDepth: return "cut_depth";
    case FeatureOp::ThroughCut: return "through_cut";
    }
    throw std::runtime_error("Invalid feature operation");
}
FeatureOp parseFeatureOp(const rapidjson::Value& value) {
    check(value.IsString(),"feature operation");
    const std::string_view text(value.GetString(),value.GetStringLength());
    if (text=="new_body") return FeatureOp::NewBody;
    if (text=="merge") return FeatureOp::Merge;
    if (text=="cut_depth") return FeatureOp::CutDepth;
    if (text=="through_cut") return FeatureOp::ThroughCut;
    throw std::runtime_error("Unknown feature operation");
}
const char* toolKindName(ToolKind kind) {
    switch (kind) {
    case ToolKind::Move: return "move";
    case ToolKind::Rotate: return "rotate";
    case ToolKind::RotateEdge: return "rotateEdge";
    case ToolKind::Copy: return "copy";
    case ToolKind::Mirror: return "mirror";
    case ToolKind::Linear: return "linear";
    case ToolKind::Circular: return "circular";
    case ToolKind::Fillet: return "fillet";
    case ToolKind::Chamfer: return "chamfer";
    case ToolKind::Shell: return "shell";
    case ToolKind::Split: return "Split";
    case ToolKind::OffsetFaces: return "OffsetFaces";
    case ToolKind::Scale: return "Scale";
    case ToolKind::Align: return "Align";
    case ToolKind::PushPull: return "pushPull";
    }
    throw std::runtime_error("Invalid tool kind");
}
ToolKind parseToolKind(const rapidjson::Value& value) {
    check(value.IsString(),"tool kind");
    const std::string_view text(value.GetString(),value.GetStringLength());
    if (text=="move") return ToolKind::Move;
    if (text=="rotate") return ToolKind::Rotate;
    if (text=="rotateEdge") return ToolKind::RotateEdge;
    if (text=="copy") return ToolKind::Copy;
    if (text=="mirror") return ToolKind::Mirror;
    if (text=="linear") return ToolKind::Linear;
    if (text=="circular") return ToolKind::Circular;
    if (text=="fillet") return ToolKind::Fillet;
    if (text=="chamfer") return ToolKind::Chamfer;
    if (text=="shell") return ToolKind::Shell;
    if (text=="Split") return ToolKind::Split;
    if (text=="OffsetFaces") return ToolKind::OffsetFaces;
    if (text=="Scale") return ToolKind::Scale;
    if (text=="Align") return ToolKind::Align;
    if (text=="pushPull") return ToolKind::PushPull;
    throw std::runtime_error("Unknown tool kind");
}
bool flagField(const rapidjson::Value& obj,const char* key) {
    auto& v=member(obj,key);
    check(v.IsBool(),"boolean field");
    return v.GetBool();
}
int rangedInt(const rapidjson::Value& obj,const char* key,int low,int high) {
    auto& v=member(obj,key);
    check(v.IsInt(),"integer field");
    const int n=v.GetInt();
    check(n>=low && n<=high,"integer range");
    return n;
}
double finiteValue(const rapidjson::Value& v) {
    check(v.IsNumber(),"number field");
    const double d=v.GetDouble();
    check(std::isfinite(d)&&std::abs(d)<=1e12,"finite bounded number");
    return d;
}
double numberField(const rapidjson::Value& obj,const char* key) {
    return finiteValue(member(obj,key));
}
Point pointValue(const rapidjson::Value& v) {
    check(v.IsArray() && v.Size()==3,"point array");
    return Point{finiteValue(v[0]),finiteValue(v[1]),finiteValue(v[2])};
}
Point pointField(const rapidjson::Value& obj,const char* key) {
    return pointValue(member(obj,key));
}
template<class Writer> void writePoint(Writer& w,Point p) {
    w.StartArray(); w.Double(p.x); w.Double(p.y); w.Double(p.z); w.EndArray();
}

std::string encodeSketch(const Sketch& s) {
    s.validate();
    rapidjson::StringBuffer buf;
    rapidjson::Writer<rapidjson::StringBuffer> w(buf);
    auto uv=[&](UV p){w.StartArray(); w.Double(p.u); w.Double(p.v); w.EndArray();};
    auto xyz=[&](Point p){w.StartArray(); w.Double(p.x); w.Double(p.y); w.Double(p.z); w.EndArray();};
    auto profile=[&](const Profile& p) {
        w.StartObject();
        w.Key("start"); uv(p.start);
        w.Key("radius"); w.Double(p.radius);
        if (p.guideIsIncircle) { w.Key("guideIsIncircle"); w.Bool(*p.guideIsIncircle); }
        if (p.construction) { w.Key("construction"); w.Bool(true); }
        if (p.ellipse) {
            w.Key("ellipse"); w.StartArray();
            w.Double(p.ellipse->x); w.Double(p.ellipse->y); w.Double(p.ellipse->angle);
            w.EndArray();
        }
        if (p.standalonePoint) { w.Key("standalonePoint"); w.Bool(true); }
        w.Key("segments"); w.StartArray();
        for (auto& e:p.chain) {
            w.StartObject();
            if (e.restart) { w.Key("restart"); uv(*e.restart); }
            if (e.through) { w.Key("through"); uv(*e.through); }
            if (!e.spline.empty()) {
                w.Key("spline"); w.StartArray();
                for (const auto& p:e.spline) uv(p);
                w.EndArray();
            }
            if (e.splineKind != SplineKind::Interpolating) {
                w.Key("splineKind");
                w.String(e.splineKind == SplineKind::Fit ? "fit" : e.splineKind == SplineKind::ControlBSpline ? "control4" : "control");
            }
            if (!e.splineHandles.empty()) {
                w.Key("splineHandles"); w.StartArray();
                for (const auto& p:e.splineHandles) uv(p);
                w.EndArray();
            }
            w.Key("end"); uv(e.end);
            w.EndObject();
        }
        w.EndArray(); w.EndObject();
    };
    auto point=[&](PointRef p){w.StartArray(); w.Int(p.contour); w.Int(p.vertex); w.EndArray();};
    w.StartObject();
    w.Key("origin"); xyz(s.plane.origin);
    w.Key("normal"); xyz(s.plane.normal);
    w.Key("right"); xyz(s.plane.right);
    w.Key("profiles"); w.StartArray();
    for (const auto& p:s.profiles) profile(p);
    w.EndArray();
    w.Key("constraints"); w.StartArray();
    auto kindName=[](ConstraintKind k) -> const char* {
        switch (k) {
        case ConstraintKind::Midpoint: return "midpoint";
        case ConstraintKind::Symmetry: return "symmetry";
        case ConstraintKind::Coincident: return "coincident";
        case ConstraintKind::Horizontal: return "horizontal";
        case ConstraintKind::Vertical: return "vertical";
        case ConstraintKind::Length: return "length";
        case ConstraintKind::Parallel: return "parallel";
        case ConstraintKind::Perpendicular: return "perpendicular";
        case ConstraintKind::EqualLength: return "equal_length";
        case ConstraintKind::Concentric: return "concentric";
        case ConstraintKind::Tangent: return "tangent";
        case ConstraintKind::Angle: return "angle";
        case ConstraintKind::Radius: return "radius";
        }
        throw std::runtime_error("Unknown constraint");
    };
    for (const auto& c:s.constraints) {
        w.StartObject();
        w.Key("id"); w.Int(c.id);
        w.Key("kind"); w.String(kindName(c.kind));
        switch (c.kind) {
        case ConstraintKind::Midpoint:
        case ConstraintKind::Symmetry:
            w.Key("edge"); w.Int(c.edge);
            w.Key("edgeB"); w.Int(c.edgeB);
            [[fallthrough]];
        case ConstraintKind::Coincident:
            w.Key("a"); point(c.a);
            w.Key("b"); point(c.b);
            break;
        case ConstraintKind::Horizontal:
        case ConstraintKind::Vertical:
            w.Key("contour"); w.Int(c.a.contour);
            w.Key("edge"); w.Int(c.edge);
            break;
        case ConstraintKind::Length:
        case ConstraintKind::Radius:
            w.Key("contour"); w.Int(c.a.contour);
            w.Key("edge"); w.Int(c.edge);
            w.Key("value"); w.Double(c.value);
            break;
        case ConstraintKind::Parallel:
        case ConstraintKind::Perpendicular:
        case ConstraintKind::EqualLength:
            w.Key("contour"); w.Int(c.a.contour);
            w.Key("edge"); w.Int(c.edge);
            w.Key("contourB"); w.Int(c.b.contour);
            w.Key("edgeB"); w.Int(c.edgeB);
            break;
        case ConstraintKind::Angle:
            w.Key("contour"); w.Int(c.a.contour);
            w.Key("edge"); w.Int(c.edge);
            w.Key("contourB"); w.Int(c.b.contour);
            w.Key("edgeB"); w.Int(c.edgeB);
            w.Key("value"); w.Double(c.value);
            break;
        case ConstraintKind::Concentric:
            w.Key("contour"); w.Int(c.a.contour);
            w.Key("edge"); w.Int(0);
            w.Key("contourB"); w.Int(c.b.contour);
            w.Key("edgeB"); w.Int(0);
            break;
        case ConstraintKind::Tangent: {
            // Circle-circle tangency has no line edge: always persist edge 0.
            const bool bothCircles=c.a.contour>=0 && c.a.contour<int(s.profiles.size()) &&
                c.b.contour>=0 && c.b.contour<int(s.profiles.size()) &&
                s.profiles[size_t(c.a.contour)].radius>0 && s.profiles[size_t(c.b.contour)].radius>0;
            w.Key("contour"); w.Int(c.a.contour);
            w.Key("edge"); w.Int(bothCircles?0:c.edge);
            w.Key("contourB"); w.Int(c.b.contour);
            break;
        }
        }
        w.EndObject();
    }
    w.EndArray();
    sketch_tools::writePatterns(w,s);
    if (s.support.bound()) {
        w.Key("support"); w.StartObject();
        if (s.support.datumBound()) {
            w.Key("kind"); w.String("datum");
            w.Key("plane"); w.Int(s.support.datum);
        } else {
            w.Key("kind"); w.String("face");
            w.Key("body"); w.Int(s.support.body);
            w.Key("face"); w.Int(s.support.face);
            w.Key("origin"); xyz(s.support.origin);
            w.Key("normal"); xyz(s.support.normal);
            w.Key("anchor"); xyz(s.support.anchor);
        }
        w.EndObject();
    }
    w.EndObject();
    return buf.GetString();
}

bool stringEquals(const rapidjson::Value& value,const char* literal) {
    if (!value.IsString()) return false;
    return std::string_view(value.GetString(),value.GetStringLength())==literal;
}
void requireStringFlags(const rapidjson::Value& flags) {
    check(flags.IsArray(),"requiredFeatures array");
    for (const auto& item:flags.GetArray()) check(item.IsString(),"requiredFeatures string item");
}
void checkFeatures(const rapidjson::Value& obj) {
    check(obj.IsObject());
    if (obj.HasMember("requiredFeatures"))
        check(obj["requiredFeatures"].IsArray() && obj["requiredFeatures"].Empty());
}

struct Header {
    int schema=0;
    std::string documentId;
    std::uint64_t revision=0;
};
Header header(const rapidjson::Document& json) {
    check(!json.HasParseError() && json.IsObject(),"manifest object");
    check(stringEquals(member(json,"units"),"mm"),"units");
    Header h;
    h.schema=integer(json,"schemaVersion");
    check(h.schema>=1 && h.schema<=kSchema,"schemaVersion range");
    if (h.schema>=11) {
        const auto& flags=member(json,"requiredFeatures");
        requireStringFlags(flags);
        check(flags.Size()>=1 && flags.Size()<=rapidjson::SizeType(h.schema-7) &&
              stringEquals(flags[0],h.schema==22 ? "sketch-guide-v1" : h.schema==21 ? "sketch-construction-v1" : h.schema==20 ? "sketch-ellipse-v1" : h.schema==19 ? "sketch-point-v1" : h.schema==18 ? "sketch-relations-v1" : h.schema>=15 ? "sketch-spline-v1" : h.schema==14 ? "advanced-solid-edits-v1" : h.schema==13 ? "solid-edits-v1" : h.schema==12 ? "sweep-feature-v1" : "loft-feature-v1"),"missing profile feature");
        rapidjson::SizeType at=1;
        if (h.schema>=22 && at<flags.Size() && stringEquals(flags[at],"sketch-construction-v1")) ++at;
        if (h.schema>=21 && at<flags.Size() && stringEquals(flags[at],"sketch-ellipse-v1")) ++at;
        if (h.schema>=20 && at<flags.Size() && stringEquals(flags[at],"sketch-point-v1")) ++at;
        if (h.schema>=19 && at<flags.Size() && stringEquals(flags[at],"sketch-relations-v1")) ++at;
        if (h.schema>=18 && at<flags.Size() && stringEquals(flags[at],"sketch-spline-v1")) ++at;
        if (h.schema>=16 && at<flags.Size() && stringEquals(flags[at],"sketch-spline-modes-v1")) ++at;
        if (h.schema==17 || (h.schema>=18 && at<flags.Size() && stringEquals(flags[at],"control-bspline-v1"))) {
            check(at<flags.Size() && stringEquals(flags[at],"control-bspline-v1"),"missing control B-spline feature");
            ++at;
        }
        if (h.schema>=15 && at<flags.Size() && stringEquals(flags[at],"advanced-solid-edits-v1")) ++at;
        if (h.schema>=15 && at<flags.Size() && stringEquals(flags[at],"solid-edits-v1")) ++at;
        if (h.schema>=13 && at<flags.Size() && stringEquals(flags[at],"sweep-feature-v1")) ++at;
        if (h.schema>=12 && at<flags.Size() && stringEquals(flags[at],"loft-feature-v1")) ++at;
        if (at<flags.Size() && stringEquals(flags[at],"sketch-support-v1")) ++at;
        if (at<flags.Size() && stringEquals(flags[at],"sketch-cell-v1")) ++at;
        if (at<flags.Size() && stringEquals(flags[at],"sketch-patterns-v1")) ++at;
        check(at==flags.Size(),"unknown or out-of-order profile feature");
    } else if (h.schema==10) {
        const auto& flags=member(json,"requiredFeatures");
        requireStringFlags(flags);
        check(flags.Size()>=1 && flags.Size()<=3 &&
              stringEquals(flags[0],"sketch-support-v1"),"missing support feature");
        rapidjson::SizeType at=1;
        if (at<flags.Size() && stringEquals(flags[at],"sketch-cell-v1")) ++at;
        if (at<flags.Size() && stringEquals(flags[at],"sketch-patterns-v1")) ++at;
        check(at==flags.Size(),"unknown or out-of-order cell feature");
    } else if (h.schema==9) {
        const auto& flags=member(json,"requiredFeatures");
        requireStringFlags(flags);
        check((flags.Size()==1 || flags.Size()==2) &&
              stringEquals(flags[0],"sketch-cell-v1") && (flags.Size()==1 || stringEquals(flags[1],"sketch-patterns-v1")),
              "missing or unknown cell feature");
    } else if (h.schema==8) {
        const auto& flags=member(json,"requiredFeatures");
        requireStringFlags(flags);
        check(flags.Size()==1 && stringEquals(flags[0],"sketch-patterns-v1"),
              "missing or unknown pattern feature");
    } else checkFeatures(json);
    // Feature history only exists in schema 6+; a v5 (or older) manifest that
    // carries the key is malformed rather than something to silently ignore.
    if (h.schema<6) check(!json.HasMember("featureHistory"),"featureHistory before schema 6");
    // Appearance fields only exist in schema 7+. A legacy manifest that already
    // carries color/material was not written by a valid v1..v6 producer, so it
    // is rejected instead of silently dropping or reinterpreting the fields.
    if (h.schema<7) {
        auto rejectsAppearance=[](const rapidjson::Value& obj) {
            return obj.IsObject() && (obj.HasMember("color") || obj.HasMember("material"));
        };
        if (json.HasMember("objects") && json["objects"].IsArray())
            for (const auto& obj:json["objects"].GetArray())
                check(!rejectsAppearance(obj),"appearance before schema 7");
        if (json.HasMember("featureHistory") && json["featureHistory"].IsObject()) {
            auto& history=json["featureHistory"];
            if (history.HasMember("base") && history["base"].IsObject() &&
                history["base"].HasMember("objects") && history["base"]["objects"].IsArray())
                for (const auto& obj:history["base"]["objects"].GetArray())
                    check(!rejectsAppearance(obj),"appearance before schema 7");
        }
    } else {
        // Schema 7 appearance is header-level metadata: validate it while
        // reading the header so inspect() and open() agree that a v7 project
        // missing or misstating color/material is invalid.
        auto checkAppearance=[](const rapidjson::Value& obj) {
            if (!obj.IsObject()) return;
            (void)readColor(obj,"color");
            (void)readMaterial(obj,"material");
        };
        if (json.HasMember("objects") && json["objects"].IsArray())
            for (const auto& obj:json["objects"].GetArray()) checkAppearance(obj);
        if (json.HasMember("featureHistory") && json["featureHistory"].IsObject()) {
            auto& history=json["featureHistory"];
            if (history.HasMember("base") && history["base"].IsObject() &&
                history["base"].HasMember("objects") && history["base"]["objects"].IsArray())
                for (const auto& obj:history["base"]["objects"].GetArray()) checkAppearance(obj);
        }
    }
    if (h.schema>=4) {
        auto& id=member(json,"documentId");
        check(id.IsString() && id.GetStringLength()>0 && id.GetStringLength()<=128);
        std::string text(id.GetString(),id.GetStringLength());
        check(std::ranges::all_of(text,[](char c){
            return (c>='0'&&c<='9')||(c>='a'&&c<='z')||(c>='A'&&c<='Z')||c=='-'||c=='_';
        }));
        h.documentId=std::move(text);
        auto& rev=member(json,"revision");
        check(rev.IsUint64());
        h.revision=rev.GetUint64();
    }
    return h;
}
rapidjson::Document manifest(const std::string& bytes) {
    check(!bytes.empty() && bytes.size()<=32*1024*1024,"manifest size");
    rapidjson::Document json;
    // Full precision keeps feature extents, tool values (radians) and edge
    // fingerprints bit-exact across a save/open round trip.
    json.Parse<rapidjson::kParseValidateEncodingFlag|rapidjson::kParseIterativeFlag|
               rapidjson::kParseFullPrecisionFlag>(bytes.data(),bytes.size());
    check(!json.HasParseError() && json.IsObject(),"manifest JSON parse");
    return json;
}

Feature readFeature(const rapidjson::Value& record) {
    check(record.IsObject(),"feature object");
    Feature f;
    f.id=rangedInt(record,"id",1,std::numeric_limits<int>::max());
    f.kind=parseFeatureKind(member(record,"kind"));
    f.name=decodeText(member(record,"name"),true);
    f.sketchId=rangedInt(record,"sketchId",0,std::numeric_limits<int>::max());
    f.form=rangedInt(record,"form",0,2);
    f.operation=parseFeatureOp(member(record,"operation"));
    f.extent=numberField(record,"extent");
    f.reverse=flagField(record,"reverse");
    auto& regions=member(record,"regions");
    check(regions.IsArray() && regions.Size()<=maxListItems,"feature regions");
    for (const auto& region:regions.GetArray()) {
        check(region.IsInt() && region.GetInt()>=0,"feature region");
        f.regions.push_back(region.GetInt());
    }
    auto& tool=member(record,"tool");
    check(tool.IsObject(),"feature tool");
    f.tool.kind=parseToolKind(member(tool,"kind"));
    f.tool.vector=pointField(tool,"vector");
    f.tool.axis=rangedInt(tool,"axis",0,2);
    f.tool.value=numberField(tool,"value");
    // Array tools require 2..100 instances (Solid::evaluate); other tools
    // ignore count, so allow 0..100 there instead of rejecting harmless values.
    const bool arrayTool=f.tool.kind==ToolKind::Linear || f.tool.kind==ToolKind::Circular;
    f.tool.count=rangedInt(tool,"count",arrayTool ? 2 : 0,100);
    auto& elements=member(tool,"elements");
    check(elements.IsArray() && elements.Size()<=100000,"tool elements");
    for (const auto& element:elements.GetArray()) {
        check(element.IsInt() && element.GetInt()>0,"tool element index");
        f.tool.elements.push_back(element.GetInt());
    }
    f.tool.keep=flagField(tool,"keep");
    auto& refs=member(record,"edgeRefs");
    check(refs.IsArray() && refs.Size()<=100000,"edgeRefs");
    for (const auto& ref:refs.GetArray()) {
        check(ref.IsObject(),"edge reference object");
        EdgeReference r;
        r.originalIndex=rangedInt(ref,"originalIndex",1,std::numeric_limits<int>::max());
        r.midpoint=pointField(ref,"midpoint");
        r.length=numberField(ref,"length");
        check(r.length>=0,"edge reference length");
        r.start=pointField(ref,"start");
        r.end=pointField(ref,"end");
        r.straight=flagField(ref,"straight");
        f.edgeRefs.push_back(r);
    }
    f.targetBodyId=rangedInt(record,"targetBodyId",0,std::numeric_limits<int>::max());
    f.resultBodyId=rangedInt(record,"resultBodyId",0,std::numeric_limits<int>::max());
    f.broken=flagField(record,"broken");
    // A failed recipe may be stored before it ever produced a result body, so
    // only a healthy feature must reference a real result body.
    if (!f.broken) check(f.resultBodyId>0,"healthy feature resultBodyId");
    if (record.HasMember("error")) {
        auto& error=record["error"];
        check(error.IsString() && error.GetStringLength()<=maxErrorText,"feature error");
        f.error.assign(error.GetString(),error.GetStringLength());
        check(f.error.find('\0')==std::string::npos,"feature error nul");
    }
    return f;
}

Sketch readSketch(const rapidjson::Value& record,const std::string& bytes,int schema) {
    check(bytes.size()<=8*1024*1024);
    rapidjson::Document json;
    json.Parse<rapidjson::kParseValidateEncodingFlag|rapidjson::kParseIterativeFlag|
               rapidjson::kParseFullPrecisionFlag>(bytes.data(),bytes.size());
    check(!json.HasParseError());
    checkFeatures(json);
    auto number=[](const rapidjson::Value& a) {
        check(a.IsNumber() && std::isfinite(a.GetDouble()) && std::abs(a.GetDouble())<=1e12,
              "sketch number finite and bounded");
        return a.GetDouble();
    };
    auto xyz=[&](const char* key) {
        auto& v=member(json,key);
        check(v.IsArray() && v.Size()==3);
        return Point{number(v[0]),number(v[1]),number(v[2])};
    };
    auto uv=[&](const rapidjson::Value& v) {
        check(v.IsArray() && v.Size()==2);
        return UV{number(v[0]),number(v[1])};
    };
    auto& visible=member(record,"visible");
    check(visible.IsBool());
    Sketch s{integer(record,"id"),decode(member(record,"name")),
             {xyz("origin"),xyz("normal"),xyz("right")},{},{},visible.GetBool()};
    auto parseProfile=[&](const rapidjson::Value& profile) {
        checkFeatures(profile);
        Profile p{uv(member(profile,"start")),{},number(member(profile,"radius"))};
        if (profile.HasMember("guideIsIncircle")) {
            check(schema>=22 && profile["guideIsIncircle"].IsBool(),
                  "guideIsIncircle before schema 22");
            p.guideIsIncircle=profile["guideIsIncircle"].GetBool();
        }
        if (profile.HasMember("construction")) {
            check(schema>=21 && profile["construction"].IsBool(),"construction before schema 21");
            p.construction=profile["construction"].GetBool();
        }
        if (profile.HasMember("ellipse")) {
            const auto& e=profile["ellipse"];
            check(schema>=20 && e.IsArray() && e.Size()==3);
            p.ellipse=Ellipse{number(e[0]),number(e[1]),number(e[2])};
        }
        if (profile.HasMember("standalonePoint")) {
            check(schema>=19 && profile["standalonePoint"].IsTrue());
            p.standalonePoint=true;
        }
        auto& segments=member(profile,"segments");
        check(segments.IsArray() && segments.Size()<=10000);
        for (auto& e:segments.GetArray()) {
            checkFeatures(e);
            Segment seg{uv(member(e,"end"))};
            if (e.HasMember("through")) seg.through=uv(e["through"]);
            if (e.HasMember("restart")) seg.restart=uv(e["restart"]);
            if (e.HasMember("spline")) {
                auto& knots=member(e,"spline");
                check(schema>=15 && knots.IsArray() && knots.Size()>=1 && knots.Size()<=64,
                      "spline knots before schema 15 or invalid");
                for (auto& knot:knots.GetArray()) seg.spline.push_back(uv(knot));
            }
            if (e.HasMember("splineKind")) {
                check(e["splineKind"].IsString());
                const std::string_view kind(e["splineKind"].GetString(),e["splineKind"].GetStringLength());
                if (kind=="fit") {
                    check(schema>=16,"fit spline before schema 16");
                    seg.splineKind=SplineKind::Fit;
                } else if (kind=="control") {
                    check(schema>=16,"control spline before schema 16");
                    seg.splineKind=SplineKind::Control;
                } else if (kind=="control4") {
                    check(schema>=17,"control B-spline before schema 17");
                    seg.splineKind=SplineKind::ControlBSpline;
                } else check(false,"invalid spline kind");
            }
            if (e.HasMember("splineHandles")) {
                auto& handles=member(e,"splineHandles");
                check(schema>=16 && handles.IsArray() && handles.Size()<=140,
                      "spline handles before schema 16 or invalid");
                for (auto& handle:handles.GetArray()) seg.splineHandles.push_back(uv(handle));
            }
            p.chain.push_back(seg);
        }
        return p;
    };
    if (schema==2) {
        auto& profile=member(json,"profile");
        if (!profile.IsNull()) s.profiles.push_back(parseProfile(profile));
    } else {
        auto& profiles=member(json,"profiles");
        check(profiles.IsArray() && profiles.Size()<=1000);
        for (auto& profile:profiles.GetArray()) s.profiles.push_back(parseProfile(profile));
        auto& records=member(json,"constraints");
        check(records.IsArray() && records.Size()<=10000);
        for (auto& record:records.GetArray()) {
            check(record.IsObject());
            Constraint c;
            c.id=integer(record,"id");
            auto& kind=member(record,"kind");
            check(kind.IsString());
            auto text=std::string(kind.GetString(),kind.GetStringLength());
            if (schema>=18 && text=="midpoint") c.kind=ConstraintKind::Midpoint;
            else if (schema>=18 && text=="symmetry") c.kind=ConstraintKind::Symmetry;
            else if (text=="coincident") c.kind=ConstraintKind::Coincident;
            else if (text=="horizontal") c.kind=ConstraintKind::Horizontal;
            else if (text=="vertical") c.kind=ConstraintKind::Vertical;
            else if (text=="length") c.kind=ConstraintKind::Length;
            else if (schema>=5 && text=="parallel") c.kind=ConstraintKind::Parallel;
            else if (schema>=5 && text=="perpendicular") c.kind=ConstraintKind::Perpendicular;
            else if (schema>=5 && text=="equal_length") c.kind=ConstraintKind::EqualLength;
            else if (schema>=5 && text=="concentric") c.kind=ConstraintKind::Concentric;
            else if (schema>=5 && text=="tangent") c.kind=ConstraintKind::Tangent;
            else if (schema>=5 && text=="angle") c.kind=ConstraintKind::Angle;
            else if (schema>=5 && text=="radius") c.kind=ConstraintKind::Radius;
            else throw std::runtime_error("Unknown constraint");
            auto ref=[&](const char* key) {
                auto& value=member(record,key);
                check(value.IsArray() && value.Size()==2 && value[0].IsInt() && value[1].IsInt());
                return PointRef{value[0].GetInt(),value[1].GetInt()};
            };
            if (c.kind==ConstraintKind::Midpoint || c.kind==ConstraintKind::Symmetry) {
                c.a=ref("a"); c.b=ref("b");
                c.edge=integer(record,"edge"); c.edgeB=integer(record,"edgeB");
            } else if (c.kind==ConstraintKind::Coincident) {
                c.a=ref("a");
                c.b=ref("b");
            } else {
                auto optionalInt=[&](const char* key,int fallback) {
                    if (!record.HasMember(key)) return fallback;
                    auto& value=record[key];
                    check(value.IsInt());
                    return value.GetInt();
                };
                c.a.contour=integer(record,"contour");
                const bool edgeRequired=c.kind==ConstraintKind::Horizontal ||
                    c.kind==ConstraintKind::Vertical || c.kind==ConstraintKind::Parallel ||
                    c.kind==ConstraintKind::Perpendicular || c.kind==ConstraintKind::EqualLength ||
                    c.kind==ConstraintKind::Angle;
                const bool hasB=c.kind==ConstraintKind::Parallel ||
                    c.kind==ConstraintKind::Perpendicular || c.kind==ConstraintKind::EqualLength ||
                    c.kind==ConstraintKind::Concentric || c.kind==ConstraintKind::Tangent ||
                    c.kind==ConstraintKind::Angle;
                const bool edgeBRequired=c.kind==ConstraintKind::Parallel ||
                    c.kind==ConstraintKind::Perpendicular || c.kind==ConstraintKind::EqualLength ||
                    c.kind==ConstraintKind::Angle;
                c.edge=edgeRequired ? integer(record,"edge") : optionalInt("edge",0);
                if (hasB) c.b.contour=integer(record,"contourB");
                c.edgeB=edgeBRequired ? integer(record,"edgeB") : optionalInt("edgeB",0);
                if (c.kind==ConstraintKind::Length || c.kind==ConstraintKind::Radius ||
                    c.kind==ConstraintKind::Angle)
                    c.value=number(member(record,"value"));
            }
            s.constraints.push_back(c);
        }
    }
    if (json.HasMember("patterns")) {
        check(schema>=8);
        sketch_tools::readPatterns(json["patterns"],s);
        sketch_tools::syncPatterns(s,nullptr);
    }
    if (json.HasMember("support")) {
        check(schema>=10);
        auto& support=member(json,"support");
        auto& kind=member(support,"kind");
        check(kind.IsString());
        const std::string_view text(kind.GetString(),kind.GetStringLength());
        if (text=="datum") {
            s.support=SketchSupport{};
            s.support.datum=rangedInt(support,"plane",0,2);
        } else if (text=="face") {
            s.support=SketchSupport{};
            s.support.datum=-1;
            s.support.body=rangedInt(support,"body",1,std::numeric_limits<int>::max());
            s.support.face=rangedInt(support,"face",1,std::numeric_limits<int>::max());
            s.support.origin=pointField(support,"origin");
            s.support.normal=pointField(support,"normal");
            s.support.anchor=pointField(support,"anchor");
        } else check(false,"unknown sketch support");
    }
    auto status=constraints::check(s);
    check(status.ok());
    return s;
}

const std::string& entryValue(const archive::Entries& entries,const std::string& key) {
    auto it=entries.find(key);
    check(it!=entries.end(),"missing archive entry");
    return it->second;
}

FeatureHistory readFeatureHistory(const rapidjson::Value& record,const archive::Entries& entries,
                                  size_t availableEntries,int schema) {
    check(record.IsObject(),"featureHistory object");
    FeatureHistory history;
    history.nextFeatureId=rangedInt(record,"nextFeatureId",1,std::numeric_limits<int>::max());
    history.detached=flagField(record,"detached");
    if (record.HasMember("detachReason")) {
        auto& reason=record["detachReason"];
        check(reason.IsString() && reason.GetStringLength()<=maxErrorText,"detachReason");
        history.detachReason.assign(reason.GetString(),reason.GetStringLength());
        check(history.detachReason.find('\0')==std::string::npos,"detachReason nul");
    }
    history.needsRebuild=flagField(record,"needsRebuild");
    auto& base=member(record,"base");
    check(base.IsObject(),"featureHistory base");
    history.baseNextId=rangedInt(base,"nextId",1,std::numeric_limits<int>::max());
    history.baseNextSketchId=rangedInt(base,"nextSketchId",1,std::numeric_limits<int>::max());
    auto& objects=member(base,"objects");
    check(objects.IsArray() && objects.Size()<=4096,"base objects");
    auto& sketches=member(base,"sketches");
    check(sketches.IsArray() && sketches.Size()<=4096,"base sketches");
    auto& features=member(record,"features");
    check(features.IsArray() && features.Size()<=maxFeatures,"feature list");
    // Every archive entry outside manifest/current objects/current sketches
    // must belong to the base snapshot; nothing extra or missing is allowed.
    check(objects.Size()+sketches.Size()==availableEntries,"base entry count");

    std::vector<int> bodyIds;
    for (const auto& obj:objects.GetArray()) {
        check(obj.IsObject(),"base object metadata");
        const int id=rangedInt(obj,"id",1,std::numeric_limits<int>::max());
        check(std::ranges::find(bodyIds,id)==bodyIds.end(),"duplicate base body id");
        bodyIds.push_back(id);
        auto& mesh=member(obj,"mesh");
        check(mesh.IsBool(),"base object mesh flag");
        auto& visible=member(obj,"visible");
        check(visible.IsBool(),"base object visible flag");
        auto name=decode(member(obj,"name"));
        std::istringstream in(entryValue(entries,featureBaseBodyEntry(id,mesh.GetBool())));
        auto value=mesh.GetBool() ? Solid::readMesh(in) : Solid::readBrep(in);
        Body body{id,std::move(name),std::move(value),visible.GetBool()};
        // Schema 6 base objects predate appearance metadata and receive the
        // historical defaults; schema 7 must store both fields explicitly.
        if (schema>=7) {
            body.color=readColor(obj,"color");
            body.material=readMaterial(obj,"material");
        } else {
            body.color=legacyColor;
            body.material=legacyMaterial;
        }
        history.baseBodies.push_back(std::move(body));
    }
    std::vector<int> sketchIds;
    for (const auto& sk:sketches.GetArray()) {
        check(sk.IsObject(),"base sketch metadata");
        const int id=rangedInt(sk,"id",1,std::numeric_limits<int>::max());
        check(std::ranges::find(sketchIds,id)==sketchIds.end(),"duplicate base sketch id");
        sketchIds.push_back(id);
        history.baseSketches.push_back(readSketch(sk,entryValue(entries,featureBaseSketchEntry(id)),schema));
    }
    std::vector<int> featureIds;
    for (const auto& rec:features.GetArray()) {
        auto feature=readFeature(rec);
        if (rec.HasMember("cell")) {
            const auto& cell=rec["cell"];
            check(schema>=9 && feature.kind==FeatureKind::SketchForm && feature.regions.empty() &&
                  cell.IsArray() && cell.Size()>0 && cell.Size()<=1000,"feature cell");
            for (const auto& id:cell.GetArray()) {
                check(id.IsInt() && id.GetInt()>=0 && id.GetInt()<1000 &&
                      std::ranges::find(feature.cell,id.GetInt())==feature.cell.end(),"cell contour");
                feature.cell.push_back(id.GetInt());
            }
        }
        if (feature.kind==FeatureKind::Loft || feature.kind==FeatureKind::Sweep) {
            check(!extendedTool(feature.tool) || schema>=14,"extended tools require schema 14");
            check(feature.tool.kind<ToolKind::Split || schema>=13,"solid edits require schema 13");
            check(feature.kind!=FeatureKind::Sweep || schema>=12,"sweep requires schema 12");
            check(schema>=11,"loft feature requires schema 11");
            check(rec.HasMember("sketchIdB") && rec.HasMember("profileA") && rec.HasMember("profileB"),
                  "loft feature fields");
            feature.sketchIdB=rangedInt(rec,"sketchIdB",1,std::numeric_limits<int>::max());
            feature.profileA=rangedInt(rec,"profileA",0,999);
            feature.profileB=rangedInt(rec,"profileB",0,999);
        }
        check(std::ranges::find(featureIds,feature.id)==featureIds.end(),"duplicate feature id");
        featureIds.push_back(feature.id);
        history.list.push_back(std::move(feature));
    }
    return history;
}
}

namespace {
void checkText(const std::string& text,size_t limit,const char* what) {
    check(text.size()<=limit && text.find('\0')==std::string::npos && validUtf8(text),what);
}
void validateFeature(const Feature& f) {
    check(f.id>0,"feature id");
    featureKindName(f.kind);
    encodeText(f.name,true);
    check(f.sketchId>=0,"feature sketchId");
    check(f.form>=0 && f.form<=2,"feature form");
    featureOpName(f.operation);
    check(std::isfinite(f.extent),"feature extent");
    check(f.regions.size()<=maxListItems,"feature regions");
    for (int region:f.regions) check(region>=0,"feature region");
    toolKindName(f.tool.kind);
    check(std::isfinite(f.tool.vector.x) && std::isfinite(f.tool.vector.y) &&
          std::isfinite(f.tool.vector.z),"tool vector");
    check(f.tool.axis>=0 && f.tool.axis<=2,"tool axis");
    check(std::isfinite(f.tool.value),"tool value");
    const bool arrayTool=f.tool.kind==ToolKind::Linear || f.tool.kind==ToolKind::Circular;
    check(f.tool.count>=(arrayTool ? 2 : 0) && f.tool.count<=100,"tool count");
    check(f.tool.elements.size()<=100000,"tool elements");
    for (int element:f.tool.elements) check(element>0,"tool element index");
    check(f.edgeRefs.size()<=100000,"edgeRefs");
    for (const auto& r:f.edgeRefs) {
        check(r.originalIndex>0,"edge reference originalIndex");
        check(std::isfinite(r.midpoint.x) && std::isfinite(r.midpoint.y) &&
              std::isfinite(r.midpoint.z),"edge reference midpoint");
        check(std::isfinite(r.length) && r.length>=0,"edge reference length");
        check(std::isfinite(r.start.x) && std::isfinite(r.start.y) && std::isfinite(r.start.z) &&
              std::isfinite(r.end.x) && std::isfinite(r.end.y) && std::isfinite(r.end.z),
              "edge reference endpoints");
    }
    check(f.targetBodyId>=0,"feature targetBodyId");
    check(f.resultBodyId>=0 && (f.broken || f.resultBodyId>0),"feature resultBodyId");
    if (f.kind==FeatureKind::Loft || f.kind==FeatureKind::Sweep) {
        check(f.sketchId>0 && f.sketchIdB>0,"loft sketch ids");
        check(f.sketchIdB!=f.sketchId || (f.kind==FeatureKind::Loft && f.profileA!=f.profileB),"distinct profile references");
        check(f.profileA>=0 && f.profileA<1000 && f.profileB>=0 && f.profileB<1000,"loft profiles");
        check(f.targetBodyId==0 && f.regions.empty() && f.cell.empty(),"loft target");
    }
    checkText(f.error,maxErrorText,"feature error");
}
bool hasHistoryRecord(const Document& doc) {
    const auto& h=doc.featureHistory();
    return doc.hasFeatureHistory() || h.detached || h.needsRebuild || !h.detachReason.empty() ||
           !h.baseBodies.empty() || !h.baseSketches.empty() ||
           h.nextFeatureId>1 || h.baseNextId>1 || h.baseNextSketchId>1;
}
void validateFeatureHistory(const FeatureHistory& h) {
    check(h.nextFeatureId>=1,"nextFeatureId");
    check(h.baseNextId>=1 && h.baseNextSketchId>=1,"base next ids");
    checkText(h.detachReason,maxErrorText,"detachReason");
    check(h.baseBodies.size()+h.baseSketches.size()<=4096,"base size");
    check(h.list.size()<=maxFeatures,"feature count");
    std::vector<int> bodyIds;
    for (const auto& b:h.baseBodies) {
        check(b.id>0,"base body id");
        check(std::ranges::find(bodyIds,b.id)==bodyIds.end(),"duplicate base body id");
        bodyIds.push_back(b.id);
        const auto name=Path(b.name).u8string();
        check(!name.empty() && name.size()<=4096 && name.find(u8'\0')==name.npos,"base body name");
    }
    std::vector<int> sketchIds;
    for (const auto& s:h.baseSketches) {
        check(s.id>0,"base sketch id");
        check(std::ranges::find(sketchIds,s.id)==sketchIds.end(),"duplicate base sketch id");
        sketchIds.push_back(s.id);
        const auto name=Path(s.name).u8string();
        check(!name.empty() && name.size()<=4096 && name.find(u8'\0')==name.npos,"base sketch name");
    }
    std::vector<int> featureIds;
    for (const auto& f:h.list) {
        validateFeature(f);
        check(std::ranges::find(featureIds,f.id)==featureIds.end(),"duplicate feature id");
        featureIds.push_back(f.id);
    }
}
template<class Writer> void writeTool(Writer& w,const ToolParams& t) {
    w.StartObject();
    w.Key("kind"); w.String(toolKindName(t.kind));
    w.Key("vector"); writePoint(w,t.vector);
    w.Key("axis"); w.Int(t.axis);
    w.Key("value"); w.Double(t.value);
    w.Key("count"); w.Int(t.count);
    w.Key("elements"); w.StartArray();
    for (int element:t.elements) w.Int(element);
    w.EndArray();
    w.Key("keep"); w.Bool(t.keep);
    w.EndObject();
}
template<class Writer> void writeFeature(Writer& w,const Feature& f) {
    const auto name=Path(f.name).u8string();
    w.StartObject();
    w.Key("id"); w.Int(f.id);
    w.Key("kind"); w.String(featureKindName(f.kind));
    w.Key("name"); w.String(reinterpret_cast<const char*>(name.c_str()),rapidjson::SizeType(name.size()));
    w.Key("sketchId"); w.Int(f.sketchId);
    w.Key("form"); w.Int(f.form);
    w.Key("operation"); w.String(featureOpName(f.operation));
    w.Key("extent"); w.Double(f.extent);
    w.Key("reverse"); w.Bool(f.reverse);
    w.Key("regions"); w.StartArray();
    for (int region:f.regions) w.Int(region);
    w.EndArray();
    if (!f.cell.empty()) {
        w.Key("cell"); w.StartArray();
        for (int i:f.cell) w.Int(i);
        w.EndArray();
    }
    if (f.kind==FeatureKind::Loft || f.kind==FeatureKind::Sweep) {
        w.Key("sketchIdB"); w.Int(f.sketchIdB);
        w.Key("profileA"); w.Int(f.profileA);
        w.Key("profileB"); w.Int(f.profileB);
    }
    w.Key("tool"); writeTool(w,f.tool);
    w.Key("edgeRefs"); w.StartArray();
    for (const auto& r:f.edgeRefs) {
        w.StartObject();
        w.Key("originalIndex"); w.Int(r.originalIndex);
        w.Key("midpoint"); writePoint(w,r.midpoint);
        w.Key("length"); w.Double(r.length);
        w.Key("start"); writePoint(w,r.start);
        w.Key("end"); writePoint(w,r.end);
        w.Key("straight"); w.Bool(r.straight);
        w.EndObject();
    }
    w.EndArray();
    w.Key("targetBodyId"); w.Int(f.targetBodyId);
    w.Key("resultBodyId"); w.Int(f.resultBodyId);
    w.Key("broken"); w.Bool(f.broken);
    if (!f.error.empty()) {
        w.Key("error");
        w.String(f.error.data(),rapidjson::SizeType(f.error.size()));
    }
    w.EndObject();
}
template<class Writer> void writeAppearance(Writer& w,const Body& b) {
    const auto color=canonicalColor(b.color);
    const auto material=canonicalMaterial(b.material);
    w.Key("color"); w.String(color.data(),rapidjson::SizeType(color.size()));
    w.Key("material"); w.String(material.data(),rapidjson::SizeType(material.size()));
}
std::string serialize(const Document& doc, const std::vector<double>& plate) {
    check(!doc.documentId().empty());
    archive::Entries entries;
    rapidjson::StringBuffer buffer;
    rapidjson::Writer<rapidjson::StringBuffer> json(buffer);
    json.StartObject();
    auto hasPatterns=[](const auto& s){return !s.patterns.empty();};
    const bool linked=std::ranges::any_of(doc.sketches(),hasPatterns) ||
                      std::ranges::any_of(doc.featureHistory().baseSketches,hasPatterns);
    const bool cells=std::ranges::any_of(doc.featureHistory().list,[](const auto& f){return !f.cell.empty();});
    const bool supports=std::ranges::any_of(doc.sketches(),[](const auto& s){return s.support.bound();}) ||
                        std::ranges::any_of(doc.featureHistory().baseSketches,[](const auto& s){return s.support.bound();});
    const bool lofts=std::ranges::any_of(doc.featureHistory().list,[](const auto& f){return f.kind==FeatureKind::Loft;});
    const bool sweeps=std::ranges::any_of(doc.featureHistory().list,[](const auto& f){return f.kind==FeatureKind::Sweep;});
    const bool edits=std::ranges::any_of(doc.featureHistory().list,[](const auto& f){return f.tool.kind>=ToolKind::Split;});
    const bool advanced=std::ranges::any_of(doc.featureHistory().list,[](const auto& f){return extendedTool(f.tool);});
    auto hasSpline=[](const Sketch& s){
        return std::ranges::any_of(s.profiles,[](const Profile& p){
            return std::ranges::any_of(p.chain,[](const Segment& e){
                return e.splineLike() || !e.splineHandles.empty();
            });
        });
    };
    const bool splines=std::ranges::any_of(doc.sketches(),hasSpline) ||
                       std::ranges::any_of(doc.featureHistory().baseSketches,hasSpline);
    auto hasSplineModes=[](const Sketch& s){
        return std::ranges::any_of(s.profiles,[](const Profile& p){
            return std::ranges::any_of(p.chain,[](const Segment& e){
                return e.splineKind != SplineKind::Interpolating || !e.splineHandles.empty();
            });
        });
    };
    const bool splineModes=std::ranges::any_of(doc.sketches(),hasSplineModes) ||
                           std::ranges::any_of(doc.featureHistory().baseSketches,hasSplineModes);
    auto hasControlBSpline=[](const Sketch& s) {
        return std::ranges::any_of(s.profiles,[](const Profile& p) {
            return std::ranges::any_of(p.chain,[](const Segment& e){return e.splineKind==SplineKind::ControlBSpline;});
        });
    };
    const bool control4=std::ranges::any_of(doc.sketches(),hasControlBSpline) ||
                         std::ranges::any_of(doc.featureHistory().baseSketches,hasControlBSpline);
    auto hasRelations=[](const Sketch& s) {
        return std::ranges::any_of(s.constraints,[](const Constraint& c) {
            return c.kind==ConstraintKind::Midpoint || c.kind==ConstraintKind::Symmetry;
        });
    };
    const bool relations=std::ranges::any_of(doc.sketches(),hasRelations) ||
                         std::ranges::any_of(doc.featureHistory().baseSketches,hasRelations);
    auto hasPoints=[](const Sketch& s) { return std::ranges::any_of(s.profiles,&Profile::standalonePoint); };
    const bool points=std::ranges::any_of(doc.sketches(),hasPoints) ||
                      std::ranges::any_of(doc.featureHistory().baseSketches,hasPoints);
    auto hasEllipse=[](const Sketch& s) {
        return std::ranges::any_of(s.profiles,[](const Profile& p){ return p.ellipse.has_value(); });
    };
    const bool ellipses=std::ranges::any_of(doc.sketches(),hasEllipse) ||
                        std::ranges::any_of(doc.featureHistory().baseSketches,hasEllipse);
    auto hasConstruction=[](const Sketch& s) {
        return std::ranges::any_of(s.profiles,[](const Profile& p){ return p.construction; });
    };
    const bool construction=std::ranges::any_of(doc.sketches(),hasConstruction) ||
                            std::ranges::any_of(doc.featureHistory().baseSketches,hasConstruction);
    auto hasGuide=[](const Sketch& s) {
        return std::ranges::any_of(s.profiles,[](const Profile& p){ return p.guideIsIncircle.has_value(); });
    };
    const bool guide=std::ranges::any_of(doc.sketches(),hasGuide) ||
                     std::ranges::any_of(doc.featureHistory().baseSketches,hasGuide);
    json.Key("schemaVersion"); json.Int(guide ? kSchema : construction ? 21 : ellipses ? 20 : points ? 19 : relations ? 18 : control4 ? 17 : splineModes ? 16 : splines ? 15 : advanced ? 14 : edits ? 13 : sweeps ? 12 : lofts ? 11 : supports ? 10 : cells ? 9 : linked ? 8 : 7);
    json.Key("requiredFeatures"); json.StartArray();
    if (guide) json.String("sketch-guide-v1");
    if (construction) json.String("sketch-construction-v1");
    if (ellipses) json.String("sketch-ellipse-v1");
    if (points) json.String("sketch-point-v1");
    if (relations) json.String("sketch-relations-v1");
    if (splines) json.String("sketch-spline-v1");
    if (splineModes) json.String("sketch-spline-modes-v1");
    if (control4) json.String("control-bspline-v1");
    if (advanced) json.String("advanced-solid-edits-v1");
    else if (edits) json.String("solid-edits-v1");
    if (sweeps) json.String("sweep-feature-v1");
    if (lofts) json.String("loft-feature-v1");
    if (supports) json.String("sketch-support-v1");
    if (cells) json.String("sketch-cell-v1");
    if (linked) json.String("sketch-patterns-v1");
    json.EndArray();
    json.Key("documentId"); json.String(doc.documentId().c_str(),rapidjson::SizeType(doc.documentId().size()));
    json.Key("revision"); json.Uint64(doc.revision());
    if (!plate.empty()) {
        json.Key("mountingPlateMM"); json.StartArray();
        for (double v : plate) { check(std::isfinite(v)); json.Double(v); }
        json.EndArray();
    }
    json.Key("nextSketchId"); json.Int(doc.nextSketchId());
    json.Key("units"); json.String("mm");
    json.Key("nextId"); json.Int(doc.nextBodyId());
    json.Key("objects"); json.StartArray();
    check(doc.bodies().size()+doc.sketches().size()<=4096);
    size_t total=0;
    for (auto& b:doc.bodies()) {
        auto name=Path(b.name).u8string();
        check(!name.empty() && name.size()<=4096 && name.find(u8'\0')==name.npos);
        json.StartObject();
        json.Key("id"); json.Int(b.id);
        json.Key("name"); json.String(reinterpret_cast<const char*>(name.c_str()));
        json.Key("visible"); json.Bool(b.visible);
        json.Key("mesh"); json.Bool(b.solid.isMesh());
        writeAppearance(json,b);
        json.EndObject();
        std::ostringstream out;
        out.exceptions(std::ios::badbit|std::ios::failbit);
        if (b.solid.isMesh()) Solid::exportStl(out,{b.solid},true);
        else b.solid.writeBrep(out);
        auto data=std::move(out).str();
        total+=data.size();
        check(!data.empty() && total<=archive::limit);
        entries.emplace(entry(b.id,b.solid.isMesh()),std::move(data));
    }
    json.EndArray();
    json.Key("sketches"); json.StartArray();
    for (const auto& s:doc.sketches()) {
        auto name=Path(s.name).u8string();
        check(!name.empty() && name.size()<=4096 && name.find(u8'\0')==name.npos);
        json.StartObject();
        json.Key("id"); json.Int(s.id);
        json.Key("name"); json.String(reinterpret_cast<const char*>(name.c_str()));
        json.Key("visible"); json.Bool(s.visible);
        json.EndObject();
        auto data=encodeSketch(s);
        total+=data.size();
        check(total<=archive::limit);
        entries.emplace(sketchEntry(s.id),std::move(data));
    }
    json.EndArray();
    const auto& history=doc.featureHistory();
    if (hasHistoryRecord(doc)) {
        validateFeatureHistory(history);
        json.Key("featureHistory"); json.StartObject();
        json.Key("nextFeatureId"); json.Int(history.nextFeatureId);
        json.Key("detached"); json.Bool(history.detached);
        if (!history.detachReason.empty()) {
            json.Key("detachReason");
            json.String(history.detachReason.data(),rapidjson::SizeType(history.detachReason.size()));
        }
        json.Key("needsRebuild"); json.Bool(history.needsRebuild);
        json.Key("base"); json.StartObject();
        json.Key("nextId"); json.Int(history.baseNextId);
        json.Key("nextSketchId"); json.Int(history.baseNextSketchId);
        json.Key("objects"); json.StartArray();
        for (const auto& b:history.baseBodies) {
            auto name=Path(b.name).u8string();
            check(!name.empty() && name.size()<=4096 && name.find(u8'\0')==name.npos);
            json.StartObject();
            json.Key("id"); json.Int(b.id);
            json.Key("name"); json.String(reinterpret_cast<const char*>(name.c_str()));
            json.Key("visible"); json.Bool(b.visible);
            json.Key("mesh"); json.Bool(b.solid.isMesh());
            writeAppearance(json,b);
            json.EndObject();
            std::ostringstream out;
            out.exceptions(std::ios::badbit|std::ios::failbit);
            if (b.solid.isMesh()) Solid::exportStl(out,{b.solid},true);
            else b.solid.writeBrep(out);
            auto data=std::move(out).str();
            total+=data.size();
            check(!data.empty() && total<=archive::limit);
            check(entries.emplace(featureBaseBodyEntry(b.id,b.solid.isMesh()),std::move(data)).second,
                  "duplicate base body entry");
        }
        json.EndArray();
        json.Key("sketches"); json.StartArray();
        for (const auto& s:history.baseSketches) {
            auto name=Path(s.name).u8string();
            check(!name.empty() && name.size()<=4096 && name.find(u8'\0')==name.npos);
            json.StartObject();
            json.Key("id"); json.Int(s.id);
            json.Key("name"); json.String(reinterpret_cast<const char*>(name.c_str()));
            json.Key("visible"); json.Bool(s.visible);
            json.EndObject();
            auto data=encodeSketch(s);
            total+=data.size();
            check(total<=archive::limit);
            check(entries.emplace(featureBaseSketchEntry(s.id),std::move(data)).second,
                  "duplicate base sketch entry");
        }
        json.EndArray();
        json.EndObject();
        json.Key("features"); json.StartArray();
        for (const auto& f:history.list) writeFeature(json,f);
        json.EndArray();
        json.EndObject();
    }
    json.EndObject();
    check(buffer.GetSize()<=32*1024*1024);
    entries["manifest.json"]=buffer.GetString();
    return archive::pack(entries);
}
}

FileInfo inspect(const Path& path) {
    FileInfo info;
    std::error_code ec;
    info.exists=std::filesystem::exists(path,ec);
    if (!info.exists || ec) return info;
    try {
        info.bytes=std::filesystem::file_size(path,ec);
        if (ec) throw std::runtime_error("Cannot read file size");
        auto entries=archive::unpack(read(path));
        auto it=entries.find("manifest.json");
        check(it!=entries.end(),"missing manifest.json");
        auto json=manifest(it->second);
        auto h=header(json);
        info.schemaVersion=h.schema;
        info.documentId=std::move(h.documentId);
        info.revision=h.revision;
        info.valid=true;
    } catch (const std::exception& error) {
        info.valid=false;
        info.error=error.what();
    } catch (...) {
        info.valid=false;
        info.error="无法解析 .rad3d 工程（未知异常）";
    }
    return info;
}

namespace {
// Cross-check persisted feature references against the data model restored by
// open(). Attached history replays on top of the document, so every reference
// must resolve in the current bodies/sketches. Detached history keeps its
// frozen recipe after direct edits that may legitimately have removed the
// referenced objects; those ids remain real when they were in the base
// snapshot, were produced earlier in the recipe, or sit below the monotonic id
// high-water mark. Unknown ids (e.g. a tampered 999) are rejected in both modes.
void validateFeatureReferences(const Document& doc) {
    const auto& h=doc.featureHistory();
    if (h.list.empty()) return;
    int maxBaseBody=0, maxBaseSketch=0, maxFeature=0;
    for (const auto& b:h.baseBodies) maxBaseBody=std::max(maxBaseBody,b.id);
    for (const auto& s:h.baseSketches) maxBaseSketch=std::max(maxBaseSketch,s.id);
    for (const auto& f:h.list) maxFeature=std::max(maxFeature,f.id);
    check(h.baseNextId>maxBaseBody,"featureHistory base nextId below base body ids");
    check(h.baseNextSketchId>maxBaseSketch,"featureHistory base nextSketchId below base sketch ids");
    check(h.nextFeatureId>maxFeature,"featureHistory nextFeatureId below feature ids");

    std::vector<int> currentBodies, currentSketches, baseBodies, baseSketches, earlierResults;
    for (const auto& b:doc.bodies()) currentBodies.push_back(b.id);
    for (const auto& s:doc.sketches()) currentSketches.push_back(s.id);
    for (const auto& b:h.baseBodies) baseBodies.push_back(b.id);
    for (const auto& s:h.baseSketches) baseSketches.push_back(s.id);
    const int bodyHighWater=std::max(doc.nextBodyId(),h.baseNextId);
    const int sketchHighWater=std::max(doc.nextSketchId(),h.baseNextSketchId);
    auto invalid=[&](const Feature& f,const std::string& what) {
        throw std::runtime_error("Invalid or unsupported file: featureHistory feature #"+
                                 std::to_string(f.id)+" "+what);
    };
    auto sketchExists=[&](const Feature& f,const char* field,int id) {
        if (id<=0) invalid(f,std::string(field)+" must be positive");
        if (!h.detached) {
            if (std::ranges::find(currentSketches,id)==currentSketches.end())
                invalid(f,std::string(field)+" references missing sketch #"+std::to_string(id));
        } else if (id>=sketchHighWater) {
            invalid(f,std::string(field)+" references missing sketch #"+std::to_string(id));
        }
    };
    auto bodyExists=[&](const Feature& f,const char* field,int id) {
        if (id<=0) invalid(f,std::string(field)+" must be positive");
        if (!h.detached) {
            if (std::ranges::find(currentBodies,id)==currentBodies.end())
                invalid(f,std::string(field)+" references missing body #"+std::to_string(id));
        } else if (id>=bodyHighWater) {
            invalid(f,std::string(field)+" references missing body #"+std::to_string(id));
        }
    };
    auto targetExists=[&](const Feature& f,int id) {
        if (id<=0) invalid(f,"targetBodyId must be positive");
        if (!h.detached) {
            if (std::ranges::find(currentBodies,id)==currentBodies.end())
                invalid(f,"targetBodyId references missing body #"+std::to_string(id));
            return;
        }
        const bool known=std::ranges::find(baseBodies,id)!=baseBodies.end() ||
                         std::ranges::find(currentBodies,id)!=currentBodies.end() ||
                         std::ranges::find(earlierResults,id)!=earlierResults.end();
        if (!known || id>=bodyHighWater)
            invalid(f,"targetBodyId references missing body #"+std::to_string(id));
    };
    for (const auto& f:h.list) {
        // Broken recipes are stored only as rebuild diagnostics; they may
        // legitimately point at a result that was never produced, so only
        // healthy features receive the strict reference checks.
        if (!f.broken) {
            switch (f.kind) {
            case FeatureKind::SketchForm:
                sketchExists(f,"sketchId",f.sketchId);
                if (f.operation==FeatureOp::NewBody) {
                    if (f.targetBodyId!=0)
                        invalid(f,"new_body targetBodyId must be 0");
                } else targetExists(f,f.targetBodyId);
                bodyExists(f,"resultBodyId",f.resultBodyId);
                break;
            case FeatureKind::Loft:
            case FeatureKind::Sweep:
                sketchExists(f,"sketchId",f.sketchId);
                sketchExists(f,"sketchIdB",f.sketchIdB);
                bodyExists(f,"resultBodyId",f.resultBodyId);
                break;
            case FeatureKind::ToolApply:
                // ToolApply does not consume sketchId; historical projects and
                // the round-trip compatibility fixtures may carry a non-default
                // value in this unused field. Only validate active references.
                targetExists(f,f.targetBodyId);
                bodyExists(f,"resultBodyId",f.resultBodyId);
                break;
            }
        }
        if (f.resultBodyId>0) earlierResults.push_back(f.resultBodyId);
    }
}

SaveReceipt saveImpl(const Document& doc,const Path& path,const SaveOptions& options) {
    auto bytes=serialize(doc,options.plate);
    auto parent=path.parent_path();
    if (parent.empty()) parent=Path(".");
    std::error_code ec;
    if (!std::filesystem::is_directory(parent,ec) || ec)
        throw std::runtime_error("Destination directory does not exist");
    if (std::filesystem::is_directory(path,ec) && !ec)
        throw std::runtime_error("Destination path is a directory");
    ec.clear();
    SaveLock lock(path);
    bool exists=std::filesystem::exists(path,ec);
    if (ec) throw std::runtime_error("Cannot inspect destination");
    if (options.mustNotExist && exists) throw std::runtime_error("Project name already exists");
    bool backupWritten=false;
    if (exists) {
        if (options.expectedRevision || options.expectedDocumentId) {
            auto existing=inspect(path);
            if (!existing.valid)
                throw std::runtime_error("Existing destination is not a valid project");
            if (options.expectedDocumentId && existing.documentId!=*options.expectedDocumentId)
                throw std::runtime_error("Stale save: document changed on disk");
            if (options.expectedRevision && existing.revision!=*options.expectedRevision)
                throw std::runtime_error("Stale save: revision changed on disk");
        }
        if (options.backup) {
            auto previous=read(path);
            replace(backupPath(path),previous);
            backupWritten=true;
        }
    }
    replace(path,bytes);
    return {doc.revision(),doc.documentId(),backupWritten};
}

Document openImpl(const Path& path,int* version,std::vector<double>* plate) {
    auto entries=archive::unpack(read(path));
    auto it=entries.find("manifest.json");
    check(it!=entries.end(),"missing manifest.json");
    auto json=manifest(it->second);
    auto h=header(json);
    int schema=h.schema;
    Document::Sketches sketches;
    int serial=1;
    if (schema>=2) {
        auto& records=member(json,"sketches");
        check(records.IsArray() && records.Size()<=4096,"sketches array");
        serial=integer(json,"nextSketchId");
        for (auto& record:records.GetArray()) {
            checkFeatures(record);
            const int sketchId=integer(record,"id");
            check(sketchId>0,"sketch id");
            sketches.push_back(readSketch(record,entryValue(entries,sketchEntry(sketchId)),schema));
        }
    }
    auto& objects=member(json,"objects");
    check(objects.IsArray() && objects.Size()<=4096,"objects array");
    const bool hasHistory=schema>=6 && json.HasMember("featureHistory");
    const size_t fixedEntries=objects.Size()+sketches.size()+1;
    check(entries.size()>=fixedEntries,"archive entry count");
    FeatureHistory history;
    if (hasHistory)
        history=readFeatureHistory(json["featureHistory"],entries,entries.size()-fixedEntries,schema);
    else
        check(fixedEntries==entries.size(),"archive entry count");
    Document::Bodies bodies;
    for (const auto& obj:objects.GetArray()) {
        checkFeatures(obj);
        int id=integer(obj,"id");
        auto& mesh=member(obj,"mesh");
        auto& visible=member(obj,"visible");
        check(mesh.IsBool() && visible.IsBool() && id>0,"object metadata");
        auto name=decode(member(obj,"name"));
        std::istringstream in(entryValue(entries,entry(id,mesh.GetBool())));
        auto value=mesh.GetBool() ? Solid::readMesh(in) : Solid::readBrep(in);
        Body body{id,std::move(name),std::move(value),visible.GetBool()};
        // v1..v6 had no appearance metadata: objects always open with the
        // default color/material. v7 requires both fields on every object.
        if (schema>=7) {
            body.color=readColor(obj,"color");
            body.material=readMaterial(obj,"material");
        } else {
            body.color=legacyColor;
            body.material=legacyMaterial;
        }
        bodies.push_back(std::move(body));
    }
    auto result=Document::restore(std::move(bodies),integer(json,"nextId"),std::move(sketches),serial,
                                  std::move(h.documentId),h.revision);
    if (hasHistory) {
        result.setFeatureHistory(std::move(history));
        validateFeatureReferences(result);
    }
    if (plate) plate->clear();
    if (json.HasMember("mountingPlateMM")) {
        const auto& values=json["mountingPlateMM"];
        check(values.IsArray() && (values.Size()==3 || values.Size()==6 || values.Size()==7),
              "mountingPlateMM array");
        for (const auto& v : values.GetArray()) {
            check(v.IsNumber() && std::isfinite(v.GetDouble()) &&
                  v.GetDouble()>=0.001 && v.GetDouble()<=100000,"mountingPlateMM value");
            if (plate) plate->push_back(v.GetDouble());
        }
    }
    if (version) *version=schema;
    return result;
}
} // namespace

SaveReceipt save(const Document& doc,const Path& path,const SaveOptions& options) {
    try {
        return saveImpl(doc,path,options);
    } catch (const std::runtime_error&) {
        throw;
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("保存 .rad3d 工程失败: ")+error.what());
    } catch (...) {
        throw std::runtime_error("保存 .rad3d 工程失败: 未知序列化或写盘异常");
    }
}

void writeAtomic(const Path& path,const std::string& bytes) {
    try {
        replace(path,bytes);
    } catch (const std::runtime_error&) {
        throw;
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("原子写入文件失败: ")+error.what());
    } catch (...) {
        throw std::runtime_error("原子写入文件失败: 未知异常");
    }
}

void commitStagedFile(const Path& staged,const Path& target) {
    try {
        syncFileAndRename(staged,target);
    } catch (const std::runtime_error&) {
        throw;
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("原子提交临时文件失败: ")+error.what());
    } catch (...) {
        throw std::runtime_error("原子提交临时文件失败: 未知异常");
    }
}

Document open(const Path& path,int* version,std::vector<double>* plate) {
    try {
        return openImpl(path,version,plate);
    } catch (const std::runtime_error&) {
        throw;
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("打开 .rad3d 工程失败: ")+error.what());
    } catch (...) {
        throw std::runtime_error("打开 .rad3d 工程失败: 未知格式或解析异常");
    }
}

int importFile(Document& doc,const Path& path,double scale) {
    auto ext=extension(path);
    std::istringstream in(read(path));
    if (ext==".stl") return doc.add(path.stem().wstring(),Solid::readMesh(in,scale));
    check(ext==".step" || ext==".stp");
    return doc.append(path.stem().wstring(),Solid::importStep(in));
}
void exportFile(const Document& doc,const Path& path,int id,bool fine) {
    doc.requireDeliverableHistory();
    auto ext=extension(path);
    const bool isStl=(ext==".stl");
    check(isStl || ext==".step" || ext==".stp");
    std::vector<Solid> objects;
    for (auto& b:doc.bodies())
        if (id ? b.id==id : b.visible) objects.push_back(b.solid);
    check(!objects.empty());
    auto parent=path.parent_path();
    if (parent.empty()) parent=Path(".");
    if (path.filename().empty() || path.filename()=="." || path.filename()=="..")
        throw std::runtime_error("Invalid destination file path");
    Path staged=createExclusiveStagingFile(parent,"rad3d-export-stream-");
    struct Cleanup {
        Path path;
        ~Cleanup() {
            if (!path.empty()) {
                std::error_code ec;
                std::filesystem::remove(path,ec);
            }
        }
    } cleanup{staged};
    {
        std::ofstream out(staged,std::ios::binary|std::ios::trunc);
        if (!out) throw std::runtime_error("无法打开导出临时文件");
        if (isStl) Solid::exportStl(out,objects,fine);
        else Solid::exportStep(out,objects);
        out.flush();
        check(out.good(),"export stream");
    }
    syncFileAndRename(staged,path);
    cleanup.path.clear();
}
}
