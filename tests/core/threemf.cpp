// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
// R20: 3MF export / read-back verification.
//
// The test builds its own ZIP reader/writer and its own model fixtures so the
// OPC container and the 3MF XML are checked independently of the production
// encoder. Tampered archives are produced by rebuilding valid packages with a
// single defect and must all be rejected with std::runtime_error.

#include <rad3d/document.hpp>
#include <rad3d/files.hpp>
#include <rad3d/solid.hpp>
#include <rad3d/threemf.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace rad3d;
using rad3d::exchange::ThreeMfObject;
using rad3d::exchange::ThreeMfSummary;

namespace {

int passCount = 0;

void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error("FAILED: " + message);
    ++passCount;
    std::cout << "PASS " << message << '\n';
}

template <class F>
void rejects(F&& fn, const std::string& message) {
    try {
        fn();
    } catch (const std::runtime_error& error) {
        ++passCount;
        std::cout << "PASS " << message << " [" << error.what() << "]\n";
        return;
    } catch (const std::exception& error) {
        throw std::runtime_error("FAILED (" + message + "): threw a non-runtime_error: " + error.what());
    }
    throw std::runtime_error("FAILED (" + message + "): no exception was thrown");
}

template <class F>
void rejectsMentioning(F&& fn, const std::string& needle, const std::string& message) {
    try {
        fn();
    } catch (const std::runtime_error& error) {
        const std::string what = error.what();
        if (what.find(needle) == std::string::npos)
            throw std::runtime_error("FAILED (" + message + "): error '" + what + "' does not mention '" + needle + "'");
        ++passCount;
        std::cout << "PASS " << message << " [" << what << "]\n";
        return;
    } catch (const std::exception& error) {
        throw std::runtime_error("FAILED (" + message + "): threw a non-runtime_error: " + error.what());
    }
    throw std::runtime_error("FAILED (" + message + "): no exception was thrown");
}

constexpr const char* kContentTypesPart = "[Content_Types].xml";
constexpr const char* kRelsPart = "_rels/.rels";
constexpr const char* kModelPart = "3D/3dmodel.model";

// ---------------------------------------------------------------------------
// Independent ZIP test helpers (own CRC-32, own STORE encoder/decoder).
// ---------------------------------------------------------------------------

std::uint32_t testCrc32(std::string_view data) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const char ch : data) {
        crc ^= static_cast<unsigned char>(ch);
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc & 1u) ? (0xEDB88320u ^ (crc >> 1)) : (crc >> 1);
    }
    return crc ^ 0xFFFFFFFFu;
}

void put16(std::string& out, std::uint16_t v) {
    out.push_back(static_cast<char>(v & 0xFF));
    out.push_back(static_cast<char>((v >> 8) & 0xFF));
}

void put32(std::string& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
}

std::uint16_t get16(std::string_view s, std::size_t off) {
    return static_cast<std::uint16_t>(static_cast<unsigned char>(s[off]) |
                                      (static_cast<std::uint16_t>(static_cast<unsigned char>(s[off + 1])) << 8));
}

std::uint32_t get32(std::string_view s, std::size_t off) {
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(static_cast<unsigned char>(s[off + i])) << (8 * i);
    return v;
}

std::string decodeHexBytes(const std::string& hex) {
    std::string out;
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2)
        out.push_back(static_cast<char>(std::stoi(hex.substr(i, 2), nullptr, 16)));
    return out;
}

struct ZipItem {
    std::string name;
    std::string data;
};

// Minimal independent STORE ZIP writer used to craft valid and tampered packages.
std::string makeTestZip(const std::vector<ZipItem>& items, std::uint16_t forcedMethod = 0) {
    std::string out;
    struct Central {
        std::uint32_t crc, size, offset;
        std::uint16_t nameLen;
    };
    std::vector<Central> central;
    for (const auto& item : items) {
        Central c{testCrc32(item.data), static_cast<std::uint32_t>(item.data.size()),
                  static_cast<std::uint32_t>(out.size()), static_cast<std::uint16_t>(item.name.size())};
        put32(out, 0x04034B50u);
        put16(out, 20);
        put16(out, 0x0800);
        put16(out, forcedMethod);
        put16(out, 0);
        put16(out, 0x0021);
        put32(out, c.crc);
        put32(out, c.size);
        put32(out, c.size);
        put16(out, c.nameLen);
        put16(out, 0);
        out += item.name;
        out += item.data;
        central.push_back(c);
    }
    const auto cdOffset = static_cast<std::uint32_t>(out.size());
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        const auto& c = central[i];
        put32(out, 0x02014B50u);
        put16(out, 20);
        put16(out, 20);
        put16(out, 0x0800);
        put16(out, forcedMethod);
        put16(out, 0);
        put16(out, 0x0021);
        put32(out, c.crc);
        put32(out, c.size);
        put32(out, c.size);
        put16(out, c.nameLen);
        put16(out, 0);
        put16(out, 0);
        put16(out, 0);
        put16(out, 0);
        put32(out, 0);
        put32(out, c.offset);
        out += item.name;
    }
    const auto cdSize = static_cast<std::uint32_t>(out.size()) - cdOffset;
    const auto count = static_cast<std::uint16_t>(items.size());
    put32(out, 0x06054B50u);
    put16(out, 0);
    put16(out, 0);
    put16(out, count);
    put16(out, count);
    put32(out, cdSize);
    put32(out, cdOffset);
    put16(out, 0);
    return out;
}

struct TestEntry {
    std::string name;
    std::string data;
    std::size_t localOffset = 0;
    std::size_t dataOffset = 0;
    std::size_t centralOffset = 0;
    std::uint16_t flags = 0;
    std::uint16_t method = 0;
    std::uint32_t crc = 0;
    std::uint32_t compSize = 0;
    std::uint32_t uncompSize = 0;
};

struct TestZip {
    std::vector<TestEntry> entries;
    std::size_t eocdOffset = 0;
    std::size_t cdOffset = 0;
    std::size_t cdSize = 0;
};

[[noreturn]] void testZipFail(const std::string& message) {
    throw std::runtime_error("test ZIP reader: " + message);
}

// Strict, independent STORE-only reader: EOCD, central directory, local
// headers, overlapping ranges and CRC-32 of every entry are verified.
TestZip parseTestZip(std::string_view bytes) {
    if (bytes.size() < 22) testZipFail("archive too short");
    std::size_t eocd = std::string_view::npos;
    for (std::size_t i = bytes.size() - 22 + 1; i-- > 0;) {
        if (get32(bytes, i) == 0x06054B50u && i + 22 + get16(bytes, i + 20) == bytes.size()) {
            eocd = i;
            break;
        }
    }
    if (eocd == std::string_view::npos) testZipFail("missing end of central directory");
    TestZip zip;
    zip.eocdOffset = eocd;
    const auto count = get16(bytes, eocd + 10);
    zip.cdSize = get32(bytes, eocd + 12);
    zip.cdOffset = get32(bytes, eocd + 16);
    if (get16(bytes, eocd + 4) != 0 || get16(bytes, eocd + 6) != 0 || get16(bytes, eocd + 8) != count)
        testZipFail("unexpected disk fields");
    if (zip.cdOffset + zip.cdSize != eocd) testZipFail("central directory is not adjacent to EOCD");
    std::vector<std::pair<std::size_t, std::size_t>> ranges;
    std::size_t cursor = zip.cdOffset;
    for (std::uint16_t i = 0; i < count; ++i) {
        if (cursor + 46 > bytes.size() || get32(bytes, cursor) != 0x02014B50u)
            testZipFail("bad central directory entry signature");
        TestEntry e;
        e.centralOffset = cursor;
        e.flags = get16(bytes, cursor + 8);
        e.method = get16(bytes, cursor + 10);
        e.crc = get32(bytes, cursor + 16);
        e.compSize = get32(bytes, cursor + 20);
        e.uncompSize = get32(bytes, cursor + 24);
        const auto nameLen = get16(bytes, cursor + 28);
        const auto extraLen = get16(bytes, cursor + 30);
        const auto commentLen = get16(bytes, cursor + 32);
        e.localOffset = get32(bytes, cursor + 42);
        if (cursor + 46 + nameLen + extraLen + commentLen > bytes.size()) testZipFail("truncated CD entry");
        e.name = std::string(bytes.substr(cursor + 46, nameLen));
        cursor += 46 + nameLen + extraLen + commentLen;
        if (e.method != 0) testZipFail("non-STORE entry " + e.name);
        if (e.localOffset + 30 > bytes.size() || get32(bytes, e.localOffset) != 0x04034B50u)
            testZipFail("bad local header for " + e.name);
        if (get16(bytes, e.localOffset + 8) != e.method || get16(bytes, e.localOffset + 6) != e.flags)
            testZipFail("local/central mismatch for " + e.name);
        if (get32(bytes, e.localOffset + 14) != e.crc || get32(bytes, e.localOffset + 18) != e.compSize ||
            get32(bytes, e.localOffset + 22) != e.uncompSize)
            testZipFail("local sizes/CRC mismatch for " + e.name);
        const auto localNameLen = get16(bytes, e.localOffset + 26);
        const auto localExtraLen = get16(bytes, e.localOffset + 28);
        if (e.localOffset + 30 + localNameLen + localExtraLen + e.compSize > zip.cdOffset)
            testZipFail("entry data out of bounds for " + e.name);
        if (bytes.substr(e.localOffset + 30, localNameLen) != e.name)
            testZipFail("local/central name mismatch for " + e.name);
        e.dataOffset = e.localOffset + 30 + localNameLen + localExtraLen;
        e.data = std::string(bytes.substr(e.dataOffset, e.compSize));
        if (e.compSize != e.uncompSize) testZipFail("STORE size mismatch for " + e.name);
        if (testCrc32(e.data) != e.crc) testZipFail("CRC-32 mismatch for " + e.name);
        ranges.emplace_back(e.localOffset, e.dataOffset + e.compSize);
        zip.entries.push_back(std::move(e));
    }
    if (cursor != zip.cdOffset + zip.cdSize) testZipFail("central directory size mismatch");
    std::sort(ranges.begin(), ranges.end());
    for (std::size_t i = 1; i < ranges.size(); ++i)
        if (ranges[i].first < ranges[i - 1].second) testZipFail("overlapping entries");
    return zip;
}

const TestEntry& entryNamed(const TestZip& zip, const std::string& name) {
    for (const auto& e : zip.entries)
        if (e.name == name) return e;
    testZipFail("missing entry " + name);
}

std::vector<std::string> namesOf(const TestZip& zip) {
    std::vector<std::string> names;
    for (const auto& e : zip.entries) names.push_back(e.name);
    return names;
}

using Items = std::vector<ZipItem>;

Items itemsFrom(const TestZip& zip) {
    Items items;
    for (const auto& e : zip.entries) items.push_back({e.name, e.data});
    return items;
}

std::string withoutPart(const Items& items, const std::string& name) {
    Items out;
    for (const auto& item : items)
        if (item.name != name) out.push_back(item);
    if (out.size() == items.size()) throw std::runtime_error("test fixture: part not present: " + name);
    return makeTestZip(out);
}

std::string withPart(const Items& items, const std::string& name, const std::string& data) {
    Items out = items;
    bool found = false;
    for (auto& item : out)
        if (item.name == name) {
            item.data = data;
            found = true;
        }
    if (!found) throw std::runtime_error("test fixture: part not present: " + name);
    return makeTestZip(out);
}

std::string withModel(const Items& items, const std::string& model) {
    return withPart(items, kModelPart, model);
}

// ---------------------------------------------------------------------------
// String helpers to tamper with XML fixtures.
// ---------------------------------------------------------------------------

std::string replaceOnce(std::string text, std::string_view from, std::string_view to) {
    const auto pos = text.find(from);
    if (pos == std::string::npos) throw std::runtime_error("test fixture: substring not found: " + std::string(from));
    text.replace(pos, from.size(), to);
    return text;
}

std::string replaceLast(std::string text, std::string_view from, std::string_view to) {
    const auto pos = text.rfind(from);
    if (pos == std::string::npos) throw std::runtime_error("test fixture: substring not found: " + std::string(from));
    text.replace(pos, from.size(), to);
    return text;
}

// Erases the first range from..to inclusive.
std::string eraseRange(std::string text, std::string_view from, std::string_view to) {
    const auto begin = text.find(from);
    if (begin == std::string::npos) throw std::runtime_error("test fixture: substring not found: " + std::string(from));
    const auto end = text.find(to, begin + from.size());
    if (end == std::string::npos) throw std::runtime_error("test fixture: terminator not found: " + std::string(to));
    text.erase(begin, end + to.size() - begin);
    return text;
}

// Erases every range from..to inclusive.
std::string eraseAll(std::string text, std::string_view from, std::string_view to) {
    std::size_t pos = 0;
    for (;;) {
        const auto begin = text.find(from, pos);
        if (begin == std::string::npos) break;
        const auto end = text.find(to, begin + from.size());
        if (end == std::string::npos) throw std::runtime_error("test fixture: terminator not found: " + std::string(to));
        text.erase(begin, end + to.size() - begin);
        pos = begin;
    }
    return text;
}

std::size_t countOf(std::string_view text, std::string_view needle) {
    std::size_t count = 0;
    for (auto pos = text.find(needle); pos != std::string_view::npos; pos = text.find(needle, pos + needle.size()))
        ++count;
    return count;
}

// ---------------------------------------------------------------------------
// Fixtures.
// ---------------------------------------------------------------------------

const std::string kContentTypes =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">\n"
    " <Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>\n"
    " <Default Extension=\"xml\" ContentType=\"application/xml\"/>\n"
    " <Override PartName=\"/3D/3dmodel.model\" "
    "ContentType=\"application/vnd.ms-package.3dmanufacturing-3dmodel+xml\"/>\n"
    "</Types>\n";

const std::string kRels =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">\n"
    " <Relationship Id=\"rel-1\" Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\" "
    "Target=\"/3D/3dmodel.model\"/>\n"
    "</Relationships>\n";

const std::string kCoreNs = "http://schemas.microsoft.com/3dmanufacturing/core/2015/02";

// Smallest supported package: one basematerial, one triangle, one build item.
// Lower-case displaycolor and XML entities (named and numeric) exercise the
// reader's normalisation and entity decoding.
std::string minimalModel() {
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
           "<model unit=\"millimeter\" xml:lang=\"en-US\" xmlns=\"" + kCoreNs + "\">\n"
           " <resources>\n"
           "  <basematerials id=\"1\">\n"
           "   <base name=\"ABS\" displaycolor=\"#a1b2c3\"/>\n"
           "  </basematerials>\n"
           "  <object id=\"2\" type=\"model\" pid=\"1\" pindex=\"0\" "
           "name=\"T &amp; &lt;t&gt; &quot;q&quot; &apos;a&apos; 零件&#20013;&#x6587;\">\n"
           "   <mesh>\n"
           "    <vertices>\n"
           "     <vertex x=\"0\" y=\"0\" z=\"0\"/>\n"
           "     <vertex x=\"10\" y=\"0\" z=\"0\"/>\n"
           "     <vertex x=\"0\" y=\"10\" z=\"0\"/>\n"
           "    </vertices>\n"
           "    <triangles>\n"
           "     <triangle v1=\"0\" v2=\"1\" v3=\"2\"/>\n"
           "    </triangles>\n"
           "   </mesh>\n"
           "  </object>\n"
           " </resources>\n"
           " <build>\n"
           "  <item objectid=\"2\"/>\n"
           " </build>\n"
           "</model>\n";
}

std::string packageOf(const std::string& model) {
    return makeTestZip({{kContentTypesPart, kContentTypes}, {kRelsPart, kRels}, {kModelPart, model}});
}

// ASCII STL tetrahedron with vertices (0,0,0), (10,0,0), (0,10,0), (0,0,10):
// four non-degenerate triangles, exact bounds [0,10]^3.
std::string tetraStl() {
    return "solid tetra\n"
           " facet normal 0 0 -1\n  outer loop\n   vertex 0 0 0\n   vertex 0 10 0\n   vertex 10 0 0\n  endloop\n endfacet\n"
           " facet normal 0 -1 0\n  outer loop\n   vertex 0 0 0\n   vertex 10 0 0\n   vertex 0 0 10\n  endloop\n endfacet\n"
           " facet normal 1 1 1\n  outer loop\n   vertex 10 0 0\n   vertex 0 10 0\n   vertex 0 0 10\n  endloop\n endfacet\n"
           " facet normal -1 0 0\n  outer loop\n   vertex 0 0 0\n   vertex 0 0 10\n   vertex 0 10 0\n  endloop\n endfacet\n"
           "endsolid tetra\n";
}

bool near(double a, double b, double tolerance) { return std::abs(a - b) <= tolerance; }

bool boundsNear(const ThreeMfObject& object, std::array<double, 3> lo, std::array<double, 3> hi, double tolerance) {
    for (int k = 0; k < 3; ++k)
        if (!near(object.min_mm[k], lo[k], tolerance) || !near(object.max_mm[k], hi[k], tolerance)) return false;
    return true;
}

std::string readAll(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot read test file");
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

struct TempDir {
    std::filesystem::path path;
    TempDir() {
        std::random_device random;
        path = std::filesystem::temp_directory_path() /
               ("rad3d-threemf-" + std::to_string(random()) + "-" + std::to_string(random()));
        std::filesystem::create_directories(path);
    }
    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

} // namespace

void verifyThreeMf() {
    // -----------------------------------------------------------------------
    // 1. Fixture document: exact bodies (box, cylinder, sphere, cut result),
    //    a reference STL mesh and one hidden body. Body ids: the cut consumes
    //    its tool body, so exported object ids must be renumbered 2..6.
    // -----------------------------------------------------------------------
    Document doc;
    const int idBase = doc.add(L"底座 & <红色> \"零件\" 'A'", Solid::box(40, 30, 10));
    const int idCylinder = doc.add(L"彩色零件 · 底座", Solid::cylinder(8, 20));
    const int idSphere = doc.add(L"球体", Solid::sphere(5, {50, 10, 5}));
    const int idCut = doc.add(L"组合", Solid::box(20, 20, 10));
    const int idHole = doc.add(L"孔", Solid::cylinder(4, 10, {10, 10, 0}));
    doc.combine(idCut, idHole, BooleanOp::Cut, false);
    const int idHidden = doc.add(L"隐藏体", Solid::box(5, 5, 5, {100, 0, 0}));
    Solid mesh = [&] {
        std::istringstream stl(tetraStl());
        return Solid::readMesh(stl, 1.0);
    }();
    const int idMesh = doc.add(L"参考网格 🚀 & 支架", mesh);

    check(mesh.isMesh() && mesh.triangles() == 4, "fixture: reference STL mesh has 4 triangles");
    check(doc.bodies().size() == 6 && idCut == 4 && idHidden == 6 && idMesh == 7,
          "fixture: cut tool consumed, six bodies remain with non-contiguous ids");

    doc.setAppearance(idBase, "#ff0000", "ABS");
    doc.setAppearance(idCylinder, "#00ff00", "PLA <木纹> & \"Color\"");
    doc.setAppearance(idSphere, "#0000ff", "钢");
    doc.setAppearance(idCut, "#808080", "钢 304");
    doc.setAppearance(idHidden, "#123456", "HiddenMat");
    doc.setAppearance(idMesh, "#abcdef", "PLA");
    doc.toggle(idHidden);

    check(doc.get(idBase).color == "#FF0000" && doc.get(idBase).material == "ABS",
          "setAppearance canonicalises #rrggbb to upper-case #RRGGBB");
    check(!doc.get(idHidden).visible && doc.get(idMesh).visible,
          "fixture: hidden body is invisible, reference mesh is visible");

    // -----------------------------------------------------------------------
    // 2. write3mf: archive structure, OPC parts and model XML.
    // -----------------------------------------------------------------------
    const std::string bytes = exchange::write3mf(doc);
    check(bytes.size() > 2000 && bytes.rfind("PK\x03\x04", 0) == 0, "write3mf returns a non-trivial ZIP archive");

    std::vector<std::string> expectedNames{kContentTypesPart, kRelsPart, kModelPart};
    const TestZip zip = parseTestZip(bytes);
    check(namesOf(zip) == expectedNames, "package contains exactly [Content_Types].xml, _rels/.rels and 3D/3dmodel.model in order");
    bool allStored = true;
    for (const auto& e : zip.entries)
        if (e.method != 0 || e.flags != 0x0800 || e.compSize != e.uncompSize) allStored = false;
    check(allStored, "independent ZIP reader: every part is STOREd (method 0) with matching sizes and a valid CRC-32");
    check(zip.eocdOffset + 22 == bytes.size() && zip.cdOffset + zip.cdSize == zip.eocdOffset,
          "ZIP layout: local entries, central directory and EOCD are tightly packed at the end of the file");

    const std::string& contentTypes = entryNamed(zip, kContentTypesPart).data;
    const std::string& rels = entryNamed(zip, kRelsPart).data;
    const std::string& model = entryNamed(zip, kModelPart).data;
    check(contentTypes.rfind("<?xml version=\"1.0\" encoding=\"UTF-8\"?>", 0) == 0 &&
              contentTypes.find("Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"") !=
                  std::string::npos &&
              contentTypes.find("Default Extension=\"xml\" ContentType=\"application/xml\"") != std::string::npos,
          "[Content_Types].xml declares the relationships default and the xml default");
    check(contentTypes.find("Override PartName=\"/3D/3dmodel.model\" "
                            "ContentType=\"application/vnd.ms-package.3dmanufacturing-3dmodel+xml\"") != std::string::npos,
          "[Content_Types].xml overrides /3D/3dmodel.model with the 3D manufacturing content type");
    check(rels.find("Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\"") != std::string::npos &&
              rels.find("Target=\"/3D/3dmodel.model\"") != std::string::npos,
          "_rels/.rels links the package to /3D/3dmodel.model with the 3D model relationship type");
    check(model.rfind("<?xml version=\"1.0\" encoding=\"UTF-8\"?>", 0) == 0,
          "3D/3dmodel.model starts with a UTF-8 XML declaration");
    check(model.find("<model unit=\"millimeter\" xml:lang=\"en-US\" xmlns=\"" + kCoreNs + "\">") != std::string::npos,
          "model root declares unit=millimeter, xml:lang=en-US and the 3MF core namespace");
    check(model.find("<basematerials id=\"1\">") != std::string::npos && countOf(model, "<base ") == 5 &&
              countOf(model, "<object ") == 5 && countOf(model, "<item ") == 5,
          "model has one basematerials resource with five bases, five objects and five build items");
    bool colorsOk = true;
    for (const char* color : {"#FF0000FF", "#00FF00FF", "#0000FFFF", "#808080FF", "#ABCDEFFF"})
        if (model.find(std::string("displaycolor=\"") + color + "\"") == std::string::npos) colorsOk = false;
    check(colorsOk, "basematerials carry upper-case #RRGGBBAA display colors for all five visible objects");
    check(model.find("name=\"底座 &amp; &lt;红色&gt; &quot;零件&quot; &apos;A&apos;\"") != std::string::npos,
          "object name escapes & < > \" ' as XML entities");
    check(model.find("name=\"彩色零件 · 底座\"") != std::string::npos &&
              model.find("name=\"参考网格 🚀 &amp; 支架\"") != std::string::npos,
          "UTF-8 object names (Chinese, middle dot, astral-plane emoji) are preserved as UTF-8");
    check(model.find("name=\"PLA &lt;木纹&gt; &amp; &quot;Color&quot;\"") != std::string::npos &&
              model.find("name=\"钢 304\"") != std::string::npos && model.find("name=\"钢\"") != std::string::npos,
          "material names are escaped in basematerials and non-ASCII materials are preserved");
    check(model.find("#123456") == std::string::npos && model.find("HiddenMat") == std::string::npos &&
              model.find("隐藏体") == std::string::npos,
          "hidden body's name, material and color are absent from the package");
    bool idsOk = true;
    for (int i = 0; i < 5; ++i) {
        const std::string objectTag = "<object id=\"" + std::to_string(i + 2) + "\" type=\"model\" pid=\"1\" pindex=\"" +
                                      std::to_string(i) + "\" name=\"";
        const std::string itemTag = "<item objectid=\"" + std::to_string(i + 2) + "\"/>";
        if (model.find(objectTag) == std::string::npos || model.find(itemTag) == std::string::npos) idsOk = false;
    }
    check(idsOk, "object ids run 2..6 with pid=1 and pindex=0..4; build items reference each object in order");
    check(model.find("<object id=\"3\"") < model.find("<object id=\"4\"") &&
              model.find("name=\"参考网格 🚀 &amp; 支架\"") < model.find("</resources>"),
          "objects are emitted in document (ascending body id) order, including the reference mesh");

    // -----------------------------------------------------------------------
    // 3. inspect3mf: summary, appearance, triangle counts and bounds.
    // -----------------------------------------------------------------------
    const ThreeMfSummary summary = exchange::inspect3mf(bytes);
    check(summary.unit == "millimeter", "inspect3mf reports unit=millimeter");
    check(summary.objects.size() == 5, "inspect3mf reports 5 objects (hidden body filtered out)");
    std::size_t totalTriangles = 0;
    for (const auto& object : summary.objects) totalTriangles += object.triangles;
    check(summary.triangles == totalTriangles && summary.triangles > 100,
          "summary.triangles equals the sum of per-object triangle counts");

    const std::vector<std::wstring> expectedNamesWide = {
        L"底座 & <红色> \"零件\" 'A'", L"彩色零件 · 底座", L"球体", L"组合", L"参考网格 🚀 & 支架"};
    const std::vector<std::string> expectedMaterials = {"ABS", "PLA <木纹> & \"Color\"", "钢", "钢 304", "PLA"};
    const std::vector<std::string> expectedColors = {"#FF0000", "#00FF00", "#0000FF", "#808080", "#ABCDEF"};
    bool namesOk = true, materialsOk = true, appearanceOk = true;
    for (std::size_t i = 0; i < summary.objects.size() && i < expectedNamesWide.size(); ++i) {
        if (summary.objects[i].name != expectedNamesWide[i]) namesOk = false;
        if (summary.objects[i].material != expectedMaterials[i]) materialsOk = false;
        if (summary.objects[i].color != expectedColors[i]) appearanceOk = false;
    }
    check(namesOk, "inspect3mf decodes object names back to the original wstrings (entities + UTF-8)");
    check(materialsOk, "inspect3mf reports the original material names per object");
    check(appearanceOk, "inspect3mf reports upper-case #RRGGBB colors (FF alpha stripped) per object");

    check(summary.objects[0].triangles == 12, "box object meshes to 12 triangles");
    check(summary.objects[4].triangles == 4, "reference mesh is exported with its 4 original triangles");
    check(summary.objects[1].triangles > 100 && summary.objects[2].triangles > 100 && summary.objects[3].triangles > 100,
          "cylinder, sphere and cut body are meshed with fine tessellation (>100 triangles each)");

    check(boundsNear(summary.objects[0], {0, 0, 0}, {40, 30, 10}, 1e-6),
          "box bounds are exactly [0,40]x[0,30]x[0,10] mm");
    check(boundsNear(summary.objects[1], {-8, -8, 0}, {8, 8, 20}, 0.05),
          "cylinder bounds match radius 8 / height 20 mm within meshing deflection");
    check(boundsNear(summary.objects[2], {45, 5, 0}, {55, 15, 10}, 0.05),
          "sphere bounds match centre (50,10,5) / radius 5 mm within meshing deflection");
    check(boundsNear(summary.objects[3], {0, 0, 0}, {20, 20, 10}, 0.02),
          "cut body bounds remain [0,20]x[0,20]x[0,10] mm");
    check(boundsNear(summary.objects[4], {0, 0, 0}, {10, 10, 10}, 1e-6),
          "read-back reference mesh bounds are the exact tetrahedron bounds [0,10]^3 mm");

    // Bounds vs Solid::metrics()/center() for the exact bodies.
    {
        const int bodyIds[4] = {idBase, idCylinder, idSphere, idCut};
        bool bboxFromMetrics = true;
        for (int i = 0; i < 4; ++i) {
            const Solid& solid = doc.get(bodyIds[i]).solid;
            const Metrics metrics = solid.metrics();
            const Point center = solid.center();
            const auto& object = summary.objects[static_cast<std::size_t>(i)];
            for (int k = 0; k < 3; ++k) {
                if (!near(object.max_mm[k] - object.min_mm[k], metrics.size_mm[k], 0.06)) bboxFromMetrics = false;
                if (!near((object.max_mm[k] + object.min_mm[k]) * 0.5, k == 0 ? center.x : (k == 1 ? center.y : center.z), 0.06))
                    bboxFromMetrics = false;
            }
        }
        check(bboxFromMetrics, "read-back extents match Solid::metrics().size_mm and Solid::center() within 0.06 mm");
    }

    // -----------------------------------------------------------------------
    // 4. files::export3mf: file output, read-back, over-write, error paths.
    // -----------------------------------------------------------------------
    TempDir temp;
    const std::filesystem::path samplePath = temp.path / L"彩色 零件 sample.3mf";
    files::export3mf(doc, samplePath);
    check(std::filesystem::exists(samplePath) && std::filesystem::file_size(samplePath) == bytes.size(),
          "files::export3mf writes the archive to a Unicode/space path");
    const std::string fromFile = readAll(samplePath);
    check(fromFile == bytes, "exported file bytes are identical to write3mf output (atomic write, no text translation)");
    {
        const ThreeMfSummary fileSummary = exchange::inspect3mf(fromFile);
        check(fileSummary.unit == "millimeter" && fileSummary.objects.size() == 5 &&
                  fileSummary.triangles == summary.triangles &&
                  fileSummary.objects[1].name == expectedNamesWide[1],
              "inspect3mf on the file bytes returns the same summary as on the in-memory archive");
    }

    // Over-write an existing destination with a changed visibility state.
    doc.toggle(idCylinder);
    files::export3mf(doc, samplePath);
    {
        const std::string overwritten = readAll(samplePath);
        const ThreeMfSummary changed = exchange::inspect3mf(overwritten);
        check(changed.objects.size() == 4 && changed.objects[0].name == expectedNamesWide[0] &&
                  changed.objects[1].name == expectedNamesWide[2] &&
                  overwritten.find("彩色零件") == std::string::npos,
              "export3mf overwrites an existing file; newly hidden body disappears and pindex is renumbered");
    }
    doc.toggle(idCylinder); // restore visibility

    // Failing exports must throw std::runtime_error and leave no file behind.
    Document emptyDoc;
    const std::filesystem::path missingPath = temp.path / "never-written.3mf";
    rejectsMentioning([&] { files::export3mf(emptyDoc, missingPath); }, "No visible object for 3MF",
                      "export3mf rejects a document without bodies (exact message)");
    check(!std::filesystem::exists(missingPath), "failed export does not create the destination file");

    Document hiddenOnly;
    const int hiddenId = hiddenOnly.add(L"唯一隐藏体", Solid::box(10, 10, 10));
    hiddenOnly.toggle(hiddenId);
    rejectsMentioning([&] { files::export3mf(hiddenOnly, missingPath); }, "No visible object for 3MF",
                      "export3mf rejects a document whose only body is hidden");
    rejectsMentioning([&] { exchange::write3mf(hiddenOnly); }, "No visible object for 3MF",
                      "write3mf rejects an all-hidden document with 'No visible object for 3MF'");
    rejectsMentioning([&] { exchange::write3mf(emptyDoc); }, "No visible object for 3MF",
                      "write3mf rejects an empty document with 'No visible object for 3MF'");
    check(!std::filesystem::exists(missingPath), "rejected exports leave no partial file behind");

    rejects([&] { files::export3mf(doc, files::Path{}); }, "export3mf rejects an empty path");
    rejects([&] { files::export3mf(doc, temp.path / "no-such-directory" / "out.3mf"); },
            "export3mf throws when the destination directory does not exist");

    // Mixed visibility: one visible + one hidden body -> exactly one object with pindex 0.
    {
        Document mixed;
        const int shown = mixed.add(L"可见 & 导出", Solid::box(12, 8, 4));
        const int hidden = mixed.add(L"不可见", Solid::sphere(3, {40, 0, 0}));
        mixed.setAppearance(shown, "#00aa88", "PETG");
        mixed.setAppearance(hidden, "#ff00ff", "TPU");
        mixed.toggle(hidden);
        const ThreeMfSummary mixedSummary = exchange::inspect3mf(exchange::write3mf(mixed));
        check(mixedSummary.objects.size() == 1 && mixedSummary.objects[0].name == L"可见 & 导出" &&
                  mixedSummary.objects[0].material == "PETG" && mixedSummary.objects[0].color == "#00AA88" &&
                  mixedSummary.objects[0].triangles == 12 &&
                  boundsNear(mixedSummary.objects[0], {0, 0, 0}, {12, 8, 4}, 1e-6),
              "mixed visibility: only the visible body is exported, with its own material/color and pindex 0");
    }

    // A failed export to an existing destination must leave the previous file intact.
    {
        const std::string before = readAll(samplePath);
        rejectsMentioning([&] { files::export3mf(emptyDoc, samplePath); }, "No visible object for 3MF",
                          "failed export to an existing destination throws before touching the file");
        check(readAll(samplePath) == before, "failed export leaves the previous destination file intact");
    }

    // Writer-side validation of raw Body metadata created through Document::restore
    // (bypassing setAppearance): control characters, bad colors, empty materials.
    {
        Body raw{1, L"raw", Solid::box(1, 1, 1), true, "#ffcc00", "ABS"};
        raw.name = L"bad\x01name";
        rejectsMentioning([&] { exchange::write3mf(Document::restore({raw}, 2)); }, "not allowed in XML",
                          "write3mf rejects a control character in an object name");
        raw.name = L"raw";
        raw.color = "red";
        rejectsMentioning([&] { exchange::write3mf(Document::restore({raw}, 2)); }, "color",
                          "write3mf rejects a malformed body color");
        raw.color = "#ffcc00";
        raw.material = "";
        rejectsMentioning([&] { exchange::write3mf(Document::restore({raw}, 2)); }, "Material",
                          "write3mf rejects an empty material name");
        raw.material = "ABS";
        const ThreeMfSummary rawSummary = exchange::inspect3mf(exchange::write3mf(Document::restore({raw}, 2)));
        check(rawSummary.objects.size() == 1 && rawSummary.objects[0].name == L"raw" &&
                  rawSummary.objects[0].color == "#FFCC00" && rawSummary.objects[0].material == "ABS" &&
                  rawSummary.objects[0].triangles == 12,
              "write3mf canonicalises a lower-case raw color and exports a single box");
    }

    // -----------------------------------------------------------------------
    // 5. Crafted valid packages: minimal package, parser features, 8-digit
    //    alpha displaycolor, optional pindex, default .model content type.
    // -----------------------------------------------------------------------
    {
        const ThreeMfSummary minimal = exchange::inspect3mf(packageOf(minimalModel()));
        check(minimal.unit == "millimeter" && minimal.objects.size() == 1 && minimal.triangles == 1 &&
                  minimal.objects[0].material == "ABS" && minimal.objects[0].color == "#A1B2C3" &&
                  minimal.objects[0].name == L"T & <t> \"q\" 'a' 零件中文" && minimal.objects[0].triangles == 1 &&
                  boundsNear(minimal.objects[0], {0, 0, 0}, {10, 10, 0}, 1e-12),
              "minimal package: single triangle, lower-case 6-digit displaycolor normalised, named+numeric entities decoded");
    }
    {
        // Parser features: metadata, comment, CDATA, explicit end tags, single-quoted
        // attribute, extra whitespace, 8-digit displaycolor, 3D/_rels model part
        // relationship via relative target and a Default .model content type.
        std::string features = minimalModel();
        features = replaceOnce(features, "<resources>",
                               "<metadata name=\"Application\">Rad3D &amp; test</metadata>\n"
                               " <!-- comment with <tags> & stuff -->\n"
                               " <resources>");
        features = replaceOnce(features, "<base name=\"ABS\" displaycolor=\"#a1b2c3\"/>",
                               "<base name='ABS' displaycolor='#a1b2c3ff'></base>");
        features = replaceOnce(features, "<triangle v1=\"0\" v2=\"1\" v3=\"2\"/>",
                               "<triangle v1='0' v2='1' v3='2'></triangle>");
        features = replaceOnce(features, "<build>", "<build>\n  <!-- items -->\n  <![CDATA[ ]]>\n");
        const std::string ct = replaceOnce(
            replaceOnce(kContentTypes, "Default Extension=\"xml\" ContentType=\"application/xml\"",
                        "Default Extension=\"model\" ContentType=\"application/vnd.ms-package.3dmanufacturing-3dmodel+xml\""),
            " <Override PartName=\"/3D/3dmodel.model\" ContentType=\"application/vnd.ms-package.3dmanufacturing-3dmodel+xml\"/>\n",
            "");
        const std::string rel = replaceOnce(kRels, "Target=\"/3D/3dmodel.model\"", "Target=\"3D/3dmodel.model\"");
        const std::string archive = makeTestZip({{kContentTypesPart, ct}, {kRelsPart, rel}, {kModelPart, features}});
        const ThreeMfSummary parsed = exchange::inspect3mf(archive);
        check(parsed.objects.size() == 1 && parsed.objects[0].name == L"T & <t> \"q\" 'a' 零件中文" &&
                  parsed.objects[0].color == "#A1B2C3" && parsed.objects[0].triangles == 1,
              "parser accepts metadata, comments, CDATA, explicit end tags, single-quoted attrs, 8-digit color, alternate OPC declarations");
    }
    {
        // Optional pindex defaults to 0; element contents may be whitespace-padded;
        // numeric attribute values may carry surrounding XML whitespace and '+'.
        std::string customModel = minimalModel();
        customModel = replaceOnce(customModel, " pindex=\"0\"", "");
        customModel = replaceOnce(customModel, "x=\"10\" y=\"0\" z=\"0\"", "x=\" +10 \" y=\"0\" z=\" -0.0 \"");
        const ThreeMfSummary parsed = exchange::inspect3mf(packageOf(customModel));
        check(parsed.objects.size() == 1 && parsed.objects[0].color == "#A1B2C3" &&
                  parsed.objects[0].min_mm[2] == 0.0 && parsed.objects[0].max_mm[0] == 10.0,
              "omitted pindex defaults to 0 and numeric attributes accept XML whitespace and a leading plus");
    }
    {
        // A second basematerials group and build order differing from resource order:
        // the summary must follow build-item order and resolve pid/pindex per object.
        std::string customModel = minimalModel();
        customModel = replaceOnce(customModel, "  </basematerials>\n",
                                  "   <base name=\"PLA &amp; 木\" displaycolor=\"#00ff00\"/>\n  </basematerials>\n"
                                  "  <basematerials id=\"5\">\n   <base name=\"Steel\" displaycolor=\"#445566\"/>\n  </basematerials>\n");
        customModel = replaceOnce(customModel, "<object id=\"2\"", "<object id=\"3\"");
        customModel = replaceOnce(customModel, " </resources>",
                                  "  <object id=\"7\" type=\"model\" pid=\"1\" pindex=\"1\" name=\"second\">\n"
                                  "   <mesh>\n    <vertices>\n     <vertex x=\"1\" y=\"2\" z=\"3\"/>\n"
                                  "     <vertex x=\"2\" y=\"2\" z=\"3\"/>\n     <vertex x=\"1\" y=\"3\" z=\"3\"/>\n"
                                  "    </vertices>\n    <triangles>\n     <triangle v1=\"0\" v2=\"1\" v3=\"2\"/>\n"
                                  "    </triangles>\n   </mesh>\n  </object>\n </resources>");
        customModel = replaceOnce(customModel, "  <item objectid=\"2\"/>", "  <item objectid=\"7\"/>\n  <item objectid=\"3\"/>");
        const ThreeMfSummary parsed = exchange::inspect3mf(packageOf(customModel));
        check(parsed.objects.size() == 2 && parsed.objects[0].name == L"second" &&
                  parsed.objects[0].color == "#00FF00" && parsed.objects[0].material == "PLA & 木" &&
                  parsed.objects[1].name == L"T & <t> \"q\" 'a' 零件中文" && parsed.objects[1].triangles == 1 &&
                  parsed.triangles == 2 && boundsNear(parsed.objects[0], {1, 2, 3}, {2, 3, 3}, 1e-12),
              "multiple basematerials groups, pid/pindex resolution per object, and build-order summary");
    }

    // -----------------------------------------------------------------------
    // 6. Tamper matrix. Every malformed package must throw std::runtime_error.
    // -----------------------------------------------------------------------
    const Items items = itemsFrom(zip);
    const std::string baseModel = model;

    // --- 6a. ZIP container damage on the real archive ---
    rejects([&] { exchange::inspect3mf(""); }, "empty byte string is rejected");
    rejects([&] { exchange::inspect3mf("this is definitely not a 3MF or ZIP archive at all"); },
            "non-ZIP bytes are rejected");
    rejects([&] { exchange::inspect3mf(bytes.substr(0, bytes.size() - 5)); },
            "archive with a truncated EOCD is rejected");
    rejects([&] { exchange::inspect3mf(bytes.substr(0, bytes.size() / 2)); },
            "archive truncated in the middle is rejected");
    {
        std::string bad = bytes;
        bad.replace(zip.eocdOffset, 4, "XXXX");
        rejectsMentioning([&] { exchange::inspect3mf(bad); }, "end-of-central-directory",
                          "corrupted EOCD signature is rejected");
    }
    {
        std::string bad = bytes;
        bad[zip.eocdOffset + 4] = 1; // this disk = 1
        rejectsMentioning([&] { exchange::inspect3mf(bad); }, "multi-disk", "multi-disk EOCD is rejected");
    }
    {
        std::string bad = bytes;
        bad[zip.eocdOffset + 10] = 0;
        bad[zip.eocdOffset + 8] = 0; // zero entries
        rejectsMentioning([&] { exchange::inspect3mf(bad); }, "no entries", "ZIP archive with zero entries is rejected");
    }
    {
        std::string bad = bytes;
        bad[zip.cdOffset] ^= 0x55;
        rejectsMentioning([&] { exchange::inspect3mf(bad); }, "central directory",
                          "corrupted central directory signature is rejected");
    }
    {
        const std::string bad = bytes.substr(0, zip.eocdOffset - 8) + bytes.substr(zip.eocdOffset);
        rejects([&] { exchange::inspect3mf(bad); }, "central directory truncated before the EOCD is rejected");
    }
    {
        std::string bad = bytes;
        bad[entryNamed(zip, kRelsPart).localOffset + 2] ^= 0xFF;
        rejectsMentioning([&] { exchange::inspect3mf(bad); }, "local file header",
                          "corrupted local file header signature is rejected");
    }
    {
        const auto& modelEntry = entryNamed(zip, kModelPart);
        std::string bad = bytes;
        const std::size_t at = bad.find("unit=\"millimeter\"", modelEntry.dataOffset);
        if (at == std::string::npos) throw std::runtime_error("test fixture: model text not found in archive");
        bad[at + 6] = 'n'; // unit="millineter": CRC no longer matches
        rejectsMentioning([&] { exchange::inspect3mf(bad); }, "CRC-32", "flipped payload byte is caught by CRC-32");
    }
    {
        const auto& modelEntry = entryNamed(zip, kModelPart);
        std::string bad = bytes;
        const std::size_t at = modelEntry.centralOffset + 24;
        const std::uint32_t size = get32(bad, at);
        const std::string encoded = [&] {
            std::string tmp;
            put32(tmp, size + 1);
            return tmp;
        }();
        bad.replace(at, 4, encoded);
        rejects([&] { exchange::inspect3mf(bad); }, "tampered central-directory uncompressed size is rejected");
    }
    {
        const auto& modelEntry = entryNamed(zip, kModelPart);
        std::string bad = bytes;
        auto setMethod8 = [&](std::size_t offset) {
            bad[offset] = 8;
            bad[offset + 1] = 0;
        };
        setMethod8(modelEntry.localOffset + 8);
        setMethod8(modelEntry.centralOffset + 10);
        rejectsMentioning([&] { exchange::inspect3mf(bad); }, "compression method",
                          "DEFLATE (method 8) entry is rejected: only STORE is supported");
    }
    {
        const auto& modelEntry = entryNamed(zip, kModelPart);
        std::string bad = bytes;
        bad[modelEntry.localOffset + 6] |= 1;     // encrypted flag, local header
        bad[modelEntry.centralOffset + 8] |= 1;   // encrypted flag, central directory
        rejectsMentioning([&] { exchange::inspect3mf(bad); }, "encrypted", "encrypted ZIP entry flag is rejected");
    }
    {
        Items dup = items;
        dup.push_back({kRelsPart, kRels});
        rejectsMentioning([&] { exchange::inspect3mf(makeTestZip(dup)); }, "duplicate entry",
                          "ZIP archive with a duplicate entry name is rejected");
    }
    {
        // Data descriptor flag (bit 3) is not supported.
        std::string bad = bytes;
        const auto& modelEntry = entryNamed(zip, kModelPart);
        bad[modelEntry.localOffset + 6] |= 0x08;
        bad[modelEntry.centralOffset + 8] |= 0x08;
        rejectsMentioning([&] { exchange::inspect3mf(bad); }, "data descriptor",
                          "ZIP data-descriptor flag is rejected");
    }

    // --- 6b. OPC parts and relationships ---
    rejectsMentioning([&] { exchange::inspect3mf(withoutPart(items, kContentTypesPart)); },
                      "[Content_Types].xml", "missing [Content_Types].xml is rejected");
    rejectsMentioning([&] { exchange::inspect3mf(withoutPart(items, kRelsPart)); }, "_rels/.rels",
                      "missing _rels/.rels is rejected");
    rejectsMentioning([&] { exchange::inspect3mf(withoutPart(items, kModelPart)); }, "3D/3dmodel.model",
                      "missing 3D/3dmodel.model is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withPart(items, kContentTypesPart,
                                      replaceOnce(contentTypes, "application/vnd.ms-package.3dmanufacturing-3dmodel+xml",
                                                  "application/xml")));
    }, "content type", "wrong content type for the model part is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withPart(items, kContentTypesPart,
                                      replaceOnce(contentTypes,
                                                  " <Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>\n",
                                                  "")));
    }, ".rels", "missing .rels default content type is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withPart(items, kContentTypesPart,
                                      replaceOnce(contentTypes, "PartName=\"/3D/3dmodel.model\"", "PartName=\"/3D/other.model\"")));
    }, "override", "content type override for an unknown part is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withPart(items, kRelsPart,
                                      replaceOnce(rels, "Target=\"/3D/3dmodel.model\"", "Target=\"/3D/other.model\"")));
    }, "target", "relationship with a wrong target is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withPart(items, kRelsPart,
                                      replaceOnce(rels, "http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel",
                                                  "http://example.com/unknown-relationship")));
    }, "relationship type", "relationship with an unknown type is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withPart(items, kRelsPart, eraseRange(rels, " <Relationship ", "/>")));
    }, "missing relationship", "package relationship without the 3D model relationship is rejected");

    // --- 6c. Model XML well-formedness ---
    rejectsMentioning([&] { exchange::inspect3mf(withModel(items, baseModel.substr(0, baseModel.size() / 2))); },
                      "XML", "model XML truncated mid-document is rejected");
    rejectsMentioning([&] { exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "</vertices>", "</vertexes>"))); },
                      "mismatched end tag", "mismatched XML end tag is rejected");
    rejectsMentioning([&] { exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "&amp;", "&"))); },
                      "entity", "unescaped ampersand / unknown entity is rejected");
    rejectsMentioning([&] { exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "&lt;", "&bogus;"))); },
                      "entity", "unknown named entity is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "x=\"0\" y=\"0\" z=\"0\"", "x=\"0\" x=\"0\" y=\"0\" z=\"0\"")));
    }, "duplicate attribute", "duplicate XML attribute is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>",
                                                          "<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?>")));
    }, "encoding", "non-UTF-8 XML encoding declaration is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "name=\"球体\"", "name=\"" + decodeHexBytes("fffe") + "\"")));
    }, "UTF-8", "invalid UTF-8 in the model is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "name=\"球体\"", "name=\"bad" + decodeHexBytes("01") + "name\"")));
    }, "XML", "control character in the model is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "<resources>", "<resources><![CDATA[")));
    }, "XML", "unterminated CDATA section is rejected");

    // --- 6d. Model structure / units / namespace ---
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "unit=\"millimeter\"", "unit=\"inch\"")));
    }, "unit", "unit=\"inch\" is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, " unit=\"millimeter\"", "")));
    }, "unit", "missing unit attribute is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, kCoreNs, "http://example.com/not-3mf")));
    }, "namespace", "wrong model namespace is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, eraseRange(baseModel, "<build>", "</build>")));
    }, "build", "model without <build> is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, eraseAll(baseModel, "<item ", "/>")));
    }, "no items", "build with no items is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "objectid=\"2\"", "objectid=\"99\"")));
    }, "unknown object", "build item referencing an unknown object is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceLast(baseModel, "  <item objectid=\"6\"/>\n", "")));
    }, "not referenced", "object not referenced by any build item is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "  <item objectid=\"2\"/>",
                                                          "  <item objectid=\"2\"/>\n  <item objectid=\"2\"/>")));
    }, "more than once", "object referenced twice by build items is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "<object id=\"3\"", "<object id=\"2\"")));
    }, "Duplicate object id", "duplicate object id is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "type=\"model\"", "type=\"support\"")));
    }, "object type", "object type other than model is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "<item objectid=\"2\"/>",
                                                          "<item objectid=\"2\" transform=\"1 0 0 0 1 0 0 0 1 0 0 0\"/>")));
    }, "transform", "build item transform attribute (unsupported) is rejected");

    // --- 6e. Basematerials / appearance ---
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "displaycolor=\"#FF0000FF\"", "displaycolor=\"#FF000\"")));
    }, "displaycolor", "short displaycolor is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "displaycolor=\"#00FF00FF\"", "displaycolor=\"red\"")));
    }, "displaycolor", "non-hex displaycolor is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "pindex=\"0\"", "pindex=\"99\"")));
    }, "pindex", "basematerials pindex out of range is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, "pid=\"1\"", "pid=\"7\"")));
    }, "pid", "object referencing a missing basematerials pid is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(items, replaceOnce(baseModel, " type=\"model\" pid=\"1\"", " type=\"model\"")));
    }, "pid", "object without pid is rejected");

    // --- 6f. Mesh indices and geometry, using the minimal fixture ---
    const std::string mini = minimalModel();
    const Items miniItems{{kContentTypesPart, kContentTypes}, {kRelsPart, kRels}, {kModelPart, mini}};
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(miniItems, replaceOnce(mini, "<triangle v1=\"0\" v2=\"1\" v3=\"2\"/>",
                                                              "<triangle v1=\"0\" v2=\"5\" v3=\"2\"/>")));
    }, "out of range", "triangle index beyond the vertex table is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(miniItems, replaceOnce(mini, "<triangle v1=\"0\" v2=\"1\" v3=\"2\"/>",
                                                              "<triangle v1=\"0\" v2=\"1\" v3=\"-1\"/>")));
    }, "out of range", "negative triangle index is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(miniItems, replaceOnce(mini, "<triangle v1=\"0\" v2=\"1\" v3=\"2\"/>",
                                                              "<triangle v1=\"0\" v2=\"1\" v3=\"1\"/>")));
    }, "Degenerate", "triangle with a repeated vertex index is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(miniItems, replaceOnce(mini, "<vertex x=\"0\" y=\"10\" z=\"0\"/>",
                                                              "<vertex x=\"5\" y=\"0\" z=\"0\"/>")));
    }, "Degenerate", "collinear zero-area triangle is rejected");
    rejectsMentioning([&] { exchange::inspect3mf(withModel(miniItems, eraseRange(mini, "<triangles>", "</triangles>"))); },
                      "triangles", "mesh without a <triangles> element is rejected");
    rejectsMentioning([&] { exchange::inspect3mf(withModel(miniItems, eraseAll(mini, "<triangle ", "/>"))); },
                      "no triangles", "mesh with an empty triangle list is rejected");
    rejectsMentioning([&] { exchange::inspect3mf(withModel(miniItems, eraseAll(mini, "<vertex ", "/>"))); },
                      "out of range", "mesh with an empty vertex table is rejected");
    rejectsMentioning([&] { exchange::inspect3mf(withModel(miniItems, eraseRange(mini, "<mesh>", "</mesh>"))); },
                      "mesh", "object without a mesh is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(miniItems, replaceOnce(mini, "<vertex x=\"0\" y=\"0\" z=\"0\"/>",
                                                              "<vertex x=\"0\" y=\"0\"/>")));
    }, "z", "vertex missing the z coordinate is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(miniItems, replaceOnce(mini, "x=\"0\" y=\"0\" z=\"0\"", "x=\"abc\" y=\"0\" z=\"0\"")));
    }, "Invalid number", "non-numeric vertex coordinate is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(miniItems, replaceOnce(mini, "x=\"0\" y=\"0\" z=\"0\"", "x=\"1e999\" y=\"0\" z=\"0\"")));
    }, "number", "overflowing vertex coordinate is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(miniItems, replaceOnce(mini, "<vertex x=\"10\" y=\"0\" z=\"0\"/>",
                                                              "<vertex x=\"10\" y=\"0\" z=\"0\" w=\"1\"/>")));
    }, "attribute", "unknown vertex attribute is rejected");

    // --- 6g. Resource / build structure on the minimal fixture ---
    rejectsMentioning([&] { exchange::inspect3mf(withModel(miniItems, eraseRange(mini, "<object ", "</object>"))); },
                      "no objects", "model without objects is rejected");
    rejectsMentioning([&] { exchange::inspect3mf(withModel(miniItems, eraseRange(mini, "<resources>", "</resources>"))); },
                      "resources", "model without <resources> is rejected");
    rejectsMentioning([&] { exchange::inspect3mf(withModel(miniItems, eraseRange(mini, "<basematerials ", "</basematerials>"))); },
                      "pid", "object referencing a removed basematerials group is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(miniItems, replaceOnce(mini, " </resources>", "  <unknown/>\n </resources>")));
    }, "Unsupported element", "unknown element in <resources> is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(miniItems, replaceOnce(mini, "<base name=\"ABS\" displaycolor=\"#a1b2c3\"/>",
                                                              "<base name=\"ABS\"/>")));
    }, "displaycolor", "base material without displaycolor is rejected");
    rejectsMentioning([&] {
        exchange::inspect3mf(withModel(miniItems,
                                       replaceOnce(mini, "<basematerials id=\"1\">",
                                                   "<basematerials id=\"1\">\n   <base name=\"Other\" displaycolor=\"#112233\"/>\n"
                                                   "  </basematerials>\n  <basematerials id=\"1\">")));
    }, "Duplicate basematerials", "duplicate basematerials id is rejected");

    std::cout << "PASS count=" << passCount << " (threemf)\n";
}
