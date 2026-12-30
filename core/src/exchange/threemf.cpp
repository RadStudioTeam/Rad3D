// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0.
// If a copy of the MPL was not distributed with this file, You can obtain one at
// https://mozilla.org/MPL/2.0/.
// R20: 3MF (3D Manufacturing Format Core 1.2.0, OPC / ZIP) export and
// independent read-back validation.
//
// Writer: stores every visible body as one model object with its own vertex
// table, one <base> material per object in a single <basematerials id="1">
// resource, sRGB colors as #RRGGBBFF and millimetre coordinates. The OPC
// package is an uncompressed (STORE) ZIP archive with three parts:
//   [Content_Types].xml, _rels/.rels, 3D/3dmodel.model
//
// Reader (inspect3mf): parses the ZIP container from scratch (EOCD, central
// directory, local headers, CRC-32, sizes, STORE only), validates the OPC
// content types and package relationships, then parses the 3D model with a
// small self-contained XML pull parser (entities, UTF-8, comments, CDATA,
// processing instructions, self-closing tags) and checks the supported 3MF
// subset: namespace, unit, basematerials/base records, unique object ids,
// mesh vertices/triangles indices, non-degenerate triangles, pid/pindex
// references and build items covering every object exactly once.
//
// This translation unit also provides files::export3mf (declared in
// <rad3d/files.hpp>) which writes write3mf() atomically through
// files::writeAtomic().

#include <rad3d/threemf.hpp>

#include <rad3d/files.hpp>
#include <rad3d/solid.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rad3d::exchange {
namespace {

// ---------------------------------------------------------------------------
// Constants
// ---------------------------------------------------------------------------

constexpr std::string_view kCoreNamespace =
    "http://schemas.microsoft.com/3dmanufacturing/core/2015/02";
constexpr std::string_view kContentTypesNamespace =
    "http://schemas.openxmlformats.org/package/2006/content-types";
constexpr std::string_view kRelationshipsNamespace =
    "http://schemas.openxmlformats.org/package/2006/relationships";
constexpr std::string_view kModelContentType =
    "application/vnd.ms-package.3dmanufacturing-3dmodel+xml";
constexpr std::string_view kRelsContentType =
    "application/vnd.openxmlformats-package.relationships+xml";
constexpr std::string_view kModelRelType =
    "http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel";
constexpr std::string_view kModelPart = "/3D/3dmodel.model";
constexpr std::string_view kContentTypesPart = "[Content_Types].xml";
constexpr std::string_view kRelsPart = "_rels/.rels";

[[noreturn]] void fail(std::string message) {
    throw std::runtime_error(std::move(message));
}

// ---------------------------------------------------------------------------
// UTF-8 / XML character helpers
// ---------------------------------------------------------------------------

bool isXmlSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool isWhitespaceOnly(std::string_view text) {
    for (char c : text)
        if (!isXmlSpace(c)) return false;
    return true;
}

bool iequalsAscii(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const unsigned char x = static_cast<unsigned char>(a[i]);
        const unsigned char y = static_cast<unsigned char>(b[i]);
        if (std::tolower(x) != std::tolower(y)) return false;
    }
    return true;
}

std::string lowerAscii(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// XML 1.0 Char production: #x9 | #xA | #xD | [#x20-#xD7FF] | [#xE000-#xFFFD]
// | [#x10000-#x10FFFF].
bool isXmlChar(char32_t cp) {
    return cp == 0x9 || cp == 0xA || cp == 0xD || (cp >= 0x20 && cp <= 0xD7FF) ||
           (cp >= 0xE000 && cp <= 0xFFFD) || (cp >= 0x10000 && cp <= 0x10FFFF);
}

void appendUtf8(std::string& out, char32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

// Validates well-formed UTF-8 and pins every code point to the XML 1.0 Char
// production (so NUL and other C0 controls are rejected). withDel=true also
// refuses U+007F, which is how names/materials are kept free of control bytes.
void validateUtf8(std::string_view text, bool withDel, std::string_view what) {
    for (size_t i = 0; i < text.size();) {
        const unsigned char b = static_cast<unsigned char>(text[i]);
        char32_t cp = 0;
        size_t len = 0;
        if (b < 0x80) {
            cp = b;
            len = 1;
        } else if ((b & 0xE0) == 0xC0) {
            if (b < 0xC2) fail(std::string(what) + " contains an invalid UTF-8 byte sequence");
            cp = b & 0x1F;
            len = 2;
        } else if ((b & 0xF0) == 0xE0) {
            cp = b & 0x0F;
            len = 3;
        } else if ((b & 0xF8) == 0xF0) {
            if (b > 0xF4) fail(std::string(what) + " contains an invalid UTF-8 byte sequence");
            cp = b & 0x07;
            len = 4;
        } else {
            fail(std::string(what) + " contains an invalid UTF-8 byte sequence");
        }
        if (i + len > text.size()) fail(std::string(what) + " contains a truncated UTF-8 sequence");
        for (size_t k = 1; k < len; ++k) {
            const unsigned char c = static_cast<unsigned char>(text[i + k]);
            if ((c & 0xC0) != 0x80) fail(std::string(what) + " contains an invalid UTF-8 byte sequence");
            cp = (cp << 6) | (c & 0x3F);
        }
        if (len == 3 && cp < 0x800) fail(std::string(what) + " contains an overlong UTF-8 sequence");
        if (len == 4 && (cp < 0x10000 || cp > 0x10FFFF))
            fail(std::string(what) + " contains an invalid UTF-8 code point");
        if (cp >= 0xD800 && cp <= 0xDFFF) fail(std::string(what) + " contains a UTF-16 surrogate code point");
        if (!isXmlChar(cp) || (withDel && cp == 0x7F))
            fail(std::string(what) + " contains a character that is not allowed in XML");
        i += len;
    }
}

// Decodes one code point of already validated UTF-8.
char32_t decodeUtf8(std::string_view text, size_t& i) {
    const unsigned char b = static_cast<unsigned char>(text[i]);
    char32_t cp = 0;
    size_t len = 0;
    if (b < 0x80) {
        cp = b;
        len = 1;
    } else if ((b & 0xE0) == 0xC0) {
        cp = b & 0x1F;
        len = 2;
    } else if ((b & 0xF0) == 0xE0) {
        cp = b & 0x0F;
        len = 3;
    } else {
        cp = b & 0x07;
        len = 4;
    }
    for (size_t k = 1; k < len; ++k)
        cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
    i += len;
    return cp;
}

std::wstring wideFromUtf8(std::string_view text) {
    std::wstring out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        const char32_t cp = decodeUtf8(text, i);
        if constexpr (sizeof(wchar_t) == 2) {
            if (cp < 0x10000) {
                out.push_back(static_cast<wchar_t>(cp));
            } else {
                const char32_t v = cp - 0x10000;
                out.push_back(static_cast<wchar_t>(0xD800 + (v >> 10)));
                out.push_back(static_cast<wchar_t>(0xDC00 + (v & 0x3FF)));
            }
        } else {
            out.push_back(static_cast<wchar_t>(cp));
        }
    }
    return out;
}

std::string utf8FromWide(std::wstring_view text, std::string_view what) {
    std::string out;
    out.reserve(text.size() * 2);
    for (size_t i = 0; i < text.size(); ++i) {
        char32_t cp = static_cast<char32_t>(text[i]);
        if constexpr (sizeof(wchar_t) == 2) {
            if (cp >= 0xD800 && cp <= 0xDBFF) {
                if (i + 1 >= text.size()) fail(std::string(what) + " contains an unpaired surrogate");
                const char32_t lo = static_cast<char32_t>(text[i + 1]);
                if (lo < 0xDC00 || lo > 0xDFFF) fail(std::string(what) + " contains an unpaired surrogate");
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                ++i;
            } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                fail(std::string(what) + " contains an unpaired surrogate");
            }
        } else {
            if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
                fail(std::string(what) + " contains an invalid code point");
        }
        if (!isXmlChar(cp) || cp == 0x7F)
            fail(std::string(what) + " contains a character that is not allowed in XML");
        appendUtf8(out, cp);
    }
    return out;
}

void appendEscaped(std::string& out, std::string_view raw) {
    for (char c : raw) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            default: out.push_back(c); break;
        }
    }
}

// Canonical #RRGGBB (upper case) from a body color.
std::string canonicalColor(std::string_view raw) {
    if (raw.size() != 7 || raw[0] != '#')
        fail("Invalid body color '" + std::string(raw) + "' (expected #RRGGBB)");
    std::string out(raw);
    for (size_t i = 1; i < out.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(out[i]);
        if (!std::isxdigit(c))
            fail("Invalid body color '" + std::string(raw) + "' (expected #RRGGBB)");
        out[i] = static_cast<char>(std::toupper(c));
    }
    return out;
}

std::string formatNumber(double value) {
    if (!std::isfinite(value)) fail("Cannot write a non-finite coordinate to 3MF");
#if defined(__APPLE__) || defined(__ANDROID__)
    // Floating-point charconv is unavailable on earlier iPadOS releases.
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output.precision(12);
    if (!(output << value)) fail("Cannot format a coordinate for 3MF");
    std::string text = output.str();
#else
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value,
                                      std::chars_format::general, 12);
    if (result.ec != std::errc{}) fail("Cannot format a coordinate for 3MF");
    std::string text(buffer, result.ptr);
#endif
    if (text == "-0") text = "0";
    return text;
}

// ---------------------------------------------------------------------------
// CRC-32 (IEEE 802.3, reflected polynomial 0xEDB88320) and little-endian bytes
// ---------------------------------------------------------------------------

std::uint32_t crc32(std::string_view data) {
    static const std::array<std::uint32_t, 256> table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            t[i] = c;
        }
        return t;
    }();
    std::uint32_t c = 0xFFFFFFFFu;
    for (const char ch : data) c = table[(c ^ static_cast<unsigned char>(ch)) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

void appendU16(std::string& out, std::uint16_t v) {
    out.push_back(static_cast<char>(v & 0xFFu));
    out.push_back(static_cast<char>((v >> 8) & 0xFFu));
}

void appendU32(std::string& out, std::uint32_t v) {
    out.push_back(static_cast<char>(v & 0xFFu));
    out.push_back(static_cast<char>((v >> 8) & 0xFFu));
    out.push_back(static_cast<char>((v >> 16) & 0xFFu));
    out.push_back(static_cast<char>((v >> 24) & 0xFFu));
}

std::uint16_t u16At(std::string_view s, size_t off) {
    return static_cast<std::uint16_t>(static_cast<std::uint8_t>(s[off]) |
                                      (static_cast<std::uint16_t>(static_cast<std::uint8_t>(s[off + 1])) << 8));
}

std::uint32_t u32At(std::string_view s, size_t off) {
    return static_cast<std::uint32_t>(static_cast<std::uint8_t>(s[off])) |
           (static_cast<std::uint32_t>(static_cast<std::uint8_t>(s[off + 1])) << 8) |
           (static_cast<std::uint32_t>(static_cast<std::uint8_t>(s[off + 2])) << 16) |
           (static_cast<std::uint32_t>(static_cast<std::uint8_t>(s[off + 3])) << 24);
}

// ---------------------------------------------------------------------------
// ZIP writer: STORE entries, UTF-8 name flag, fixed 1980-01-01 timestamp so the
// output is deterministic for identical geometry.
// ---------------------------------------------------------------------------

struct ZipItem {
    std::string name;
    std::string data;
};

constexpr std::uint16_t kDosTime = 0;       // 00:00:00
constexpr std::uint16_t kDosDate = 0x0021;  // 1980-01-01
constexpr std::uint16_t kZipFlags = 0x0800; // names are UTF-8 (ASCII here)

std::string buildZip(const std::vector<ZipItem>& items) {
    std::size_t total = 22;
    for (const auto& item : items) total += 30 + 46 + 2 * item.name.size() + 2 * item.data.size();
    std::string out;
    out.reserve(total);
    struct Central {
        std::uint32_t crc;
        std::uint32_t size;
        std::uint32_t offset;
    };
    std::vector<Central> central;
    central.reserve(items.size());
    for (const auto& item : items) {
        if (item.name.empty() || item.name.size() > 0xFFFF) fail("Invalid ZIP entry name");
        if (item.data.size() > 0xFFFFFFFEu) fail("3MF part is too large for a non-ZIP64 archive");
        const auto offset = static_cast<std::uint32_t>(out.size());
        const std::uint32_t crc = crc32(item.data);
        const auto size = static_cast<std::uint32_t>(item.data.size());
        appendU32(out, 0x04034B50u);          // local file header signature
        appendU16(out, 20);                   // version needed to extract (2.0)
        appendU16(out, kZipFlags);            // general purpose flags
        appendU16(out, 0);                    // compression method: STORE
        appendU16(out, kDosTime);
        appendU16(out, kDosDate);
        appendU32(out, crc);
        appendU32(out, size);                 // compressed size
        appendU32(out, size);                 // uncompressed size
        appendU16(out, static_cast<std::uint16_t>(item.name.size()));
        appendU16(out, 0);                    // extra field length
        out += item.name;
        out += item.data;
        central.push_back({crc, size, offset});
    }
    const auto cdOffset = static_cast<std::uint32_t>(out.size());
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        const auto& c = central[i];
        appendU32(out, 0x02014B50u);          // central directory header signature
        appendU16(out, 20);                   // version made by (MS-DOS, 2.0)
        appendU16(out, 20);                   // version needed to extract
        appendU16(out, kZipFlags);
        appendU16(out, 0);                    // STORE
        appendU16(out, kDosTime);
        appendU16(out, kDosDate);
        appendU32(out, c.crc);
        appendU32(out, c.size);
        appendU32(out, c.size);
        appendU16(out, static_cast<std::uint16_t>(item.name.size()));
        appendU16(out, 0);                    // extra field length
        appendU16(out, 0);                    // file comment length
        appendU16(out, 0);                    // disk number start
        appendU16(out, 0);                    // internal file attributes
        appendU32(out, 0);                    // external file attributes
        appendU32(out, c.offset);             // relative offset of local header
        out += item.name;
    }
    const auto cdSize = static_cast<std::uint32_t>(out.size()) - cdOffset;
    const auto count = static_cast<std::uint16_t>(items.size());
    appendU32(out, 0x06054B50u);              // end of central directory signature
    appendU16(out, 0);                        // number of this disk
    appendU16(out, 0);                        // disk where central directory starts
    appendU16(out, count);                    // entries on this disk
    appendU16(out, count);                    // total entries
    appendU32(out, cdSize);
    appendU32(out, cdOffset);
    appendU16(out, 0);                        // archive comment length
    return out;
}

// ---------------------------------------------------------------------------
// ZIP reader used by inspect3mf. Only STORE entries are accepted; every local
// header is cross-checked against its central directory record and every
// entry's CRC-32 is recomputed from the raw bytes.
// ---------------------------------------------------------------------------

std::map<std::string, std::string_view> readZip(std::string_view bytes) {
    if (bytes.size() < 22) fail("Not a 3MF package: data is too short to be a ZIP archive");
    constexpr size_t kMaxComment = 0xFFFF;
    const size_t searchLimit = bytes.size() > 22 + kMaxComment ? bytes.size() - 22 - kMaxComment : 0;
    size_t eocd = std::string_view::npos;
    for (size_t i = bytes.size() - 21; i-- > searchLimit;) {
        if (u32At(bytes, i) == 0x06054B50u && i + 22 + size_t(u16At(bytes, i + 20)) == bytes.size()) {
            eocd = i;
            break;
        }
    }
    if (eocd == std::string_view::npos)
        fail("Not a 3MF package: missing ZIP end-of-central-directory record (truncated or not a ZIP archive)");
    const std::uint16_t diskNumber = u16At(bytes, eocd + 4);
    const std::uint16_t cdDisk = u16At(bytes, eocd + 6);
    const std::uint16_t entriesOnDisk = u16At(bytes, eocd + 8);
    const std::uint16_t totalEntries = u16At(bytes, eocd + 10);
    const std::uint32_t cdSize = u32At(bytes, eocd + 12);
    const std::uint32_t cdOffset = u32At(bytes, eocd + 16);
    if (diskNumber != 0 || cdDisk != 0 || entriesOnDisk != totalEntries)
        fail("Unsupported ZIP archive: multi-disk archives are not allowed in 3MF");
    if (totalEntries == 0) fail("Invalid 3MF package: ZIP archive contains no entries");
    if (totalEntries > 4096) fail("Invalid 3MF package: too many ZIP entries");
    if (size_t(cdOffset) > eocd || size_t(cdSize) > eocd - cdOffset)
        fail("Invalid ZIP archive: central directory is out of bounds");
    if (size_t(cdOffset) + cdSize != eocd)
        fail("Invalid ZIP archive: central directory does not end at the end-of-central-directory record");

    std::map<std::string, std::string_view> entries;
    std::vector<std::pair<size_t, size_t>> ranges;
    ranges.reserve(totalEntries);
    size_t cursor = cdOffset;
    const size_t cdEnd = size_t(cdOffset) + cdSize;
    for (std::uint16_t index = 0; index < totalEntries; ++index) {
        if (cursor + 46 > cdEnd) fail("Invalid ZIP archive: truncated central directory entry");
        if (u32At(bytes, cursor) != 0x02014B50u)
            fail("Invalid ZIP archive: bad central directory entry signature");
        const std::uint16_t flags = u16At(bytes, cursor + 8);
        const std::uint16_t method = u16At(bytes, cursor + 10);
        const std::uint32_t crc = u32At(bytes, cursor + 16);
        const std::uint32_t compSize = u32At(bytes, cursor + 20);
        const std::uint32_t uncompSize = u32At(bytes, cursor + 24);
        const std::uint16_t nameLen = u16At(bytes, cursor + 28);
        const std::uint16_t extraLen = u16At(bytes, cursor + 30);
        const std::uint16_t commentLen = u16At(bytes, cursor + 32);
        const std::uint16_t diskStart = u16At(bytes, cursor + 34);
        const std::uint32_t localOffset = u32At(bytes, cursor + 42);
        const size_t recEnd = cursor + 46 + size_t(nameLen) + extraLen + commentLen;
        if (recEnd > cdEnd) fail("Invalid ZIP archive: truncated central directory entry");
        if (diskStart != 0) fail("Unsupported ZIP archive: multi-disk archives are not allowed in 3MF");
        if (nameLen == 0) fail("Invalid ZIP archive: entry with an empty name");
        const std::string name(bytes.substr(cursor + 46, nameLen));
        if (method != 0)
            fail("Unsupported ZIP compression method " + std::to_string(method) + " for entry '" + name +
                 "' (only STORE is supported)");
        if (flags & 0x0001u) fail("Unsupported ZIP feature: encrypted entry '" + name + "'");
        if (flags & 0x0040u) fail("Unsupported ZIP feature: strong encryption for entry '" + name + "'");
        if (flags & 0x0008u)
            fail("Unsupported ZIP feature: data descriptor for entry '" + name + "'");
        if (compSize != uncompSize)
            fail("Invalid ZIP archive: STORE entry '" + name + "' has mismatched compressed/uncompressed sizes");
        if (size_t(localOffset) + 30 > cdOffset)
            fail("Invalid ZIP archive: local header of entry '" + name + "' is out of bounds");
        if (u32At(bytes, localOffset) != 0x04034B50u)
            fail("Invalid ZIP archive: bad local file header signature for entry '" + name + "'");
        const std::uint16_t localFlags = u16At(bytes, localOffset + 6);
        const std::uint16_t localMethod = u16At(bytes, localOffset + 8);
        const std::uint32_t localCrc = u32At(bytes, localOffset + 14);
        const std::uint32_t localComp = u32At(bytes, localOffset + 18);
        const std::uint32_t localUncomp = u32At(bytes, localOffset + 22);
        const std::uint16_t localNameLen = u16At(bytes, localOffset + 26);
        const std::uint16_t localExtraLen = u16At(bytes, localOffset + 28);
        if (localMethod != method)
            fail("Invalid ZIP archive: local/central compression method mismatch for entry '" + name + "'");
        if (localFlags != flags)
            fail("Invalid ZIP archive: local/central flags mismatch for entry '" + name + "'");
        if (localCrc != crc || localComp != compSize || localUncomp != uncompSize)
            fail("Invalid ZIP archive: local/central header mismatch for entry '" + name + "'");
        if (size_t(localOffset) + 30 + localNameLen + localExtraLen > cdOffset)
            fail("Invalid ZIP archive: truncated local file header for entry '" + name + "'");
        if (bytes.substr(localOffset + 30, localNameLen) != name)
            fail("Invalid ZIP archive: local/central name mismatch for entry '" + name + "'");
        const size_t dataStart = size_t(localOffset) + 30 + localNameLen + localExtraLen;
        if (compSize > cdOffset - dataStart)
            fail("Invalid ZIP archive: data of entry '" + name + "' extends past the central directory");
        const std::string_view data = bytes.substr(dataStart, compSize);
        const std::uint32_t actualCrc = crc32(data);
        if (actualCrc != crc)
            fail("CRC-32 mismatch for ZIP entry '" + name + "'");
        if (!entries.emplace(name, data).second) fail("Invalid ZIP archive: duplicate entry '" + name + "'");
        ranges.emplace_back(size_t(localOffset), dataStart + compSize);
        cursor = recEnd;
    }
    if (cursor != cdEnd) fail("Invalid ZIP archive: central directory size does not match its entries");
    std::sort(ranges.begin(), ranges.end());
    for (size_t i = 1; i < ranges.size(); ++i) {
        if (ranges[i].first < ranges[i - 1].second)
            fail("Invalid ZIP archive: overlapping entry ranges");
    }
    return entries;
}

// ---------------------------------------------------------------------------
// Small XML pull parser (well-formedness, entities, UTF-8, comments, CDATA,
// processing instructions, self-closing tags). It does not know namespaces
// beyond treating "xmlns" and "prefix:local" as ordinary attribute names.
// ---------------------------------------------------------------------------

struct XmlAttribute {
    std::string name;
    std::string value;
};

struct XmlEvent {
    enum class Kind { Start, End, Text, Eof } kind = Kind::Eof;
    std::string name;
    std::vector<XmlAttribute> attributes;
    bool selfClosing = false;
    std::string text;
};

void appendDecodedEntity(std::string& out, std::string_view entity) {
    if (entity == "amp") {
        out.push_back('&');
        return;
    }
    if (entity == "lt") {
        out.push_back('<');
        return;
    }
    if (entity == "gt") {
        out.push_back('>');
        return;
    }
    if (entity == "quot") {
        out.push_back('"');
        return;
    }
    if (entity == "apos") {
        out.push_back('\'');
        return;
    }
    if (!entity.empty() && entity[0] == '#') {
        char32_t cp = 0;
        bool ok = true;
        if (entity.size() > 1 && (entity[1] == 'x' || entity[1] == 'X')) {
            if (entity.size() < 3 || entity.size() > 9) ok = false;
            for (size_t i = 2; i < entity.size() && ok; ++i) {
                const char c = entity[i];
                int digit = 0;
                if (c >= '0' && c <= '9') digit = c - '0';
                else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
                else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
                else ok = false;
                if (ok) {
                    cp = (cp << 4) | static_cast<char32_t>(digit);
                    if (cp > 0x10FFFF) ok = false;
                }
            }
        } else {
            if (entity.size() < 2 || entity.size() > 8) ok = false;
            for (size_t i = 1; i < entity.size() && ok; ++i) {
                const char c = entity[i];
                if (c < '0' || c > '9') ok = false;
                else {
                    cp = cp * 10 + static_cast<char32_t>(c - '0');
                    if (cp > 0x10FFFF) ok = false;
                }
            }
        }
        if (!ok || !isXmlChar(cp))
            fail("Malformed XML: invalid character reference &" + std::string(entity) + ";");
        appendUtf8(out, cp);
        return;
    }
    fail("Malformed XML: unknown entity &" + std::string(entity) + ";");
}

std::string decodeXmlText(std::string_view raw) {
    if (raw.find('&') == std::string_view::npos) return std::string(raw);
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] != '&') {
            out.push_back(raw[i]);
            continue;
        }
        const size_t semi = raw.find(';', i + 1);
        if (semi == std::string_view::npos || semi - i > 12)
            fail("Malformed XML: unterminated entity reference");
        appendDecodedEntity(out, raw.substr(i + 1, semi - i - 1));
        i = semi;
    }
    return out;
}

class XmlParser {
public:
    explicit XmlParser(std::string_view xml) : src(xml) {
        validateUtf8(src, false, "3MF XML");
        if (src.size() >= 3 && static_cast<unsigned char>(src[0]) == 0xEF &&
            static_cast<unsigned char>(src[1]) == 0xBB && static_cast<unsigned char>(src[2]) == 0xBF)
            pos = 3;
    }

    XmlEvent next() {
        for (;;) {
            if (pos >= src.size()) {
                if (!stack.empty()) fail("Malformed XML: unclosed element <" + stack.back() + ">");
                if (!rootSeen) fail("Malformed XML: document has no root element");
                XmlEvent e;
                e.kind = XmlEvent::Kind::Eof;
                return e;
            }
            if (src[pos] != '<') {
                size_t end = src.find('<', pos);
                if (end == std::string_view::npos) end = src.size();
                std::string text = decodeXmlText(src.substr(pos, end - pos));
                pos = end;
                if (stack.empty()) {
                    if (!isWhitespaceOnly(text)) {
                        if (!rootSeen) fail("Malformed XML: text before the root element");
                        fail("Malformed XML: text after the root element");
                    }
                    continue;
                }
                XmlEvent e;
                e.kind = XmlEvent::Kind::Text;
                e.text = std::move(text);
                return e;
            }
            if (startsWith("<!--")) {
                const size_t end = src.find("-->", pos + 4);
                if (end == std::string_view::npos) fail("Malformed XML: unterminated comment");
                pos = end + 3;
                continue;
            }
            if (startsWith("<![CDATA[")) {
                const size_t end = src.find("]]>", pos + 9);
                if (end == std::string_view::npos) fail("Malformed XML: unterminated CDATA section");
                if (stack.empty()) fail("Malformed XML: CDATA section outside the root element");
                XmlEvent e;
                e.kind = XmlEvent::Kind::Text;
                e.text = std::string(src.substr(pos + 9, end - (pos + 9)));
                pos = end + 3;
                return e;
            }
            if (startsWith("<!")) fail("Malformed XML: DOCTYPE/declarations are not supported");
            if (startsWith("<?")) {
                const size_t end = src.find("?>", pos + 2);
                if (end == std::string_view::npos) fail("Malformed XML: unterminated processing instruction");
                const std::string_view pi = src.substr(pos + 2, end - (pos + 2));
                if (pi.size() >= 3 && pi.substr(0, 3) == "xml" &&
                    (pi.size() == 3 || isXmlSpace(pi[3]) || pi[3] == '?')) {
                    const size_t enc = pi.find("encoding");
                    if (enc != std::string_view::npos) {
                        const size_t q = pi.find_first_of("\"'", enc);
                        if (q != std::string_view::npos) {
                            const char quote = pi[q];
                            const size_t q2 = pi.find(quote, q + 1);
                            if (q2 == std::string_view::npos) fail("Malformed XML: invalid encoding declaration");
                            const std::string_view value = pi.substr(q + 1, q2 - q - 1);
                            if (!iequalsAscii(value, "UTF-8") && !iequalsAscii(value, "utf8"))
                                fail("Unsupported XML encoding '" + std::string(value) + "' (expected UTF-8)");
                        }
                    }
                }
                pos = end + 2;
                continue;
            }
            if (startsWith("</")) {
                pos += 2;
                std::string name = parseName();
                skipSpace();
                if (pos >= src.size() || src[pos] != '>')
                    fail("Malformed XML: expected '>' in end tag </" + name + ">");
                ++pos;
                if (stack.empty() || stack.back() != name)
                    fail("Malformed XML: mismatched end tag </" + name + ">");
                stack.pop_back();
                if (stack.empty()) rootClosed = true;
                XmlEvent e;
                e.kind = XmlEvent::Kind::End;
                e.name = std::move(name);
                return e;
            }
            // Start tag or empty-element tag.
            ++pos;
            XmlEvent e;
            e.kind = XmlEvent::Kind::Start;
            e.name = parseName();
            for (;;) {
                skipSpace();
                if (pos >= src.size()) fail("Malformed XML: unterminated start tag <" + e.name + ">");
                const char c = src[pos];
                if (c == '>') {
                    ++pos;
                    break;
                }
                if (c == '/') {
                    if (pos + 1 >= src.size() || src[pos + 1] != '>')
                        fail("Malformed XML: malformed empty-element tag <" + e.name + ">");
                    pos += 2;
                    e.selfClosing = true;
                    break;
                }
                std::string attributeName = parseName();
                skipSpace();
                if (pos >= src.size() || src[pos] != '=')
                    fail("Malformed XML: expected '=' after attribute '" + attributeName + "'");
                ++pos;
                skipSpace();
                if (pos >= src.size() || (src[pos] != '"' && src[pos] != '\''))
                    fail("Malformed XML: attribute '" + attributeName + "' must be quoted");
                const char quote = src[pos++];
                const size_t end = src.find(quote, pos);
                if (end == std::string_view::npos)
                    fail("Malformed XML: unterminated attribute value for '" + attributeName + "'");
                const std::string_view raw = src.substr(pos, end - pos);
                if (raw.find('<') != std::string_view::npos)
                    fail("Malformed XML: '<' inside attribute value for '" + attributeName + "'");
                for (const auto& existing : e.attributes)
                    if (existing.name == attributeName)
                        fail("Malformed XML: duplicate attribute '" + attributeName + "'");
                e.attributes.push_back({std::move(attributeName), decodeXmlText(raw)});
                pos = end + 1;
            }
            if (stack.empty()) {
                if (rootSeen || rootClosed) fail("Malformed XML: multiple root elements");
                rootSeen = true;
                if (e.selfClosing) rootClosed = true;
                else stack.push_back(e.name);
            } else if (!e.selfClosing) {
                if (stack.size() >= 64) fail("Malformed XML: elements are nested too deeply");
                stack.push_back(e.name);
            }
            return e;
        }
    }

private:
    bool startsWith(std::string_view s) const { return src.substr(pos, s.size()) == s; }

    void skipSpace() {
        while (pos < src.size() && isXmlSpace(src[pos])) ++pos;
    }

    std::string parseName() {
        const size_t start = pos;
        if (pos >= src.size()) fail("Malformed XML: expected a name");
        const auto isStart = [](unsigned char c) {
            return c == ':' || c == '_' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c >= 0x80;
        };
        const auto isChar = [&](unsigned char c) {
            return isStart(c) || c == '-' || c == '.' || (c >= '0' && c <= '9');
        };
        if (!isStart(static_cast<unsigned char>(src[pos]))) fail("Malformed XML: invalid name");
        ++pos;
        while (pos < src.size() && isChar(static_cast<unsigned char>(src[pos]))) ++pos;
        return std::string(src.substr(start, pos - start));
    }

    std::string_view src;
    size_t pos = 0;
    std::vector<std::string> stack;
    bool rootSeen = false;
    bool rootClosed = false;
};

const std::string* findAttribute(const XmlEvent& e, std::string_view name) {
    for (const auto& a : e.attributes)
        if (a.name == name) return &a.value;
    return nullptr;
}

std::string requireAttribute(const XmlEvent& e, std::string_view name, std::string_view context) {
    const std::string* value = findAttribute(e, name);
    if (!value) fail("Missing attribute '" + std::string(name) + "' on " + std::string(context));
    return *value;
}

void allowOnlyAttributes(const XmlEvent& e, std::initializer_list<std::string_view> allowed,
                         std::string_view context) {
    for (const auto& a : e.attributes) {
        bool ok = false;
        for (const auto name : allowed)
            if (a.name == name) {
                ok = true;
                break;
            }
        if (!ok) fail("Unsupported attribute '" + a.name + "' on " + std::string(context));
    }
}

// Consumes the remainder of a leaf element: either it was self-closing, or only
// whitespace text may appear before its end tag.
void finishLeaf(XmlParser& parser, const XmlEvent& start, std::string_view context) {
    if (start.selfClosing) return;
    for (;;) {
        XmlEvent e = parser.next();
        if (e.kind == XmlEvent::Kind::End) return;
        if (e.kind == XmlEvent::Kind::Text && isWhitespaceOnly(e.text)) continue;
        fail("Unexpected content inside <" + start.name + "> in " + std::string(context));
    }
}

// Parses an unsigned decimal integer attribute (leading/trailing XML spaces
// and a leading '+' are tolerated, nothing else).
int parseIntValue(std::string_view text, std::string_view what) {
    size_t begin = 0, end = text.size();
    while (begin < end && isXmlSpace(text[begin])) ++begin;
    while (end > begin && isXmlSpace(text[end - 1])) --end;
    std::string_view t = text.substr(begin, end - begin);
    if (!t.empty() && t[0] == '+') t.remove_prefix(1);
    if (t.empty()) fail("Missing integer value for " + std::string(what));
    long long value = 0;
    const auto result = std::from_chars(t.data(), t.data() + t.size(), value);
    if (result.ec != std::errc{} || result.ptr != t.data() + t.size())
        fail("Invalid integer '" + std::string(text) + "' for " + std::string(what));
    if (value < 0 || value > 0x7FFFFFFF)
        fail("Integer '" + std::string(text) + "' out of range for " + std::string(what));
    return static_cast<int>(value);
}

double parseNumberValue(std::string_view text, std::string_view what) {
    size_t begin = 0, end = text.size();
    while (begin < end && isXmlSpace(text[begin])) ++begin;
    while (end > begin && isXmlSpace(text[end - 1])) --end;
    std::string_view t = text.substr(begin, end - begin);
    if (t.empty()) fail("Missing numeric value for " + std::string(what));
    if (t[0] == '+') t.remove_prefix(1);
    double value = 0;
#if defined(__APPLE__) || defined(__ANDROID__)
    std::istringstream input{std::string(t)};
    input.imbue(std::locale::classic());
    if (t.empty() || t.front() == '+' || !(input >> std::noskipws >> value) || !input.eof())
#else
    const auto result = std::from_chars(t.data(), t.data() + t.size(), value, std::chars_format::general);
    if (result.ec != std::errc{} || result.ptr != t.data() + t.size())
#endif
        fail("Invalid number '" + std::string(text) + "' for " + std::string(what));
    if (!std::isfinite(value)) fail("Non-finite number '" + std::string(text) + "' for " + std::string(what));
    return value;
}

// 3MF displaycolor: sRGB "#RRGGBB" or "#RRGGBBAA"; returned as "#RRGGBB".
std::string parseDisplayColor(std::string_view raw) {
    if ((raw.size() != 7 && raw.size() != 9) || raw[0] != '#')
        fail("Invalid displaycolor '" + std::string(raw) + "' (expected #RRGGBB or #RRGGBBAA)");
    for (size_t i = 1; i < raw.size(); ++i)
        if (!std::isxdigit(static_cast<unsigned char>(raw[i])))
            fail("Invalid displaycolor '" + std::string(raw) + "' (expected #RRGGBB or #RRGGBBAA)");
    std::string out = "#";
    for (size_t i = 1; i < 7; ++i)
        out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(raw[i]))));
    return out;
}

// ---------------------------------------------------------------------------
// OPC part validation: [Content_Types].xml and _rels/.rels
// ---------------------------------------------------------------------------

void validateContentTypes(std::string_view xml) {
    XmlParser parser(xml);
    XmlEvent root = parser.next();
    if (root.kind != XmlEvent::Kind::Start || root.name != "Types")
        fail("Invalid [Content_Types].xml: expected a <Types> root element");
    allowOnlyAttributes(root, {"xmlns"}, "<Types>");
    if (requireAttribute(root, "xmlns", "<Types>") != kContentTypesNamespace)
        fail("Invalid [Content_Types].xml: unexpected content-types namespace");
    if (root.selfClosing) fail("Invalid [Content_Types].xml: no content type declarations");
    bool relsDefault = false;
    bool relsDefaultWrong = false;
    bool modelType = false;
    for (;;) {
        XmlEvent e = parser.next();
        if (e.kind == XmlEvent::Kind::End) break;
        if (e.kind == XmlEvent::Kind::Text) {
            if (!isWhitespaceOnly(e.text)) fail("Invalid [Content_Types].xml: unexpected text content");
            continue;
        }
        if (e.name == "Default") {
            allowOnlyAttributes(e, {"Extension", "ContentType"}, "<Default> in [Content_Types].xml");
            const std::string extension = lowerAscii(requireAttribute(e, "Extension", "<Default>"));
            const std::string contentType = requireAttribute(e, "ContentType", "<Default>");
            finishLeaf(parser, e, "[Content_Types].xml");
            if (extension == "rels") {
                if (contentType != kRelsContentType) relsDefaultWrong = true;
                else relsDefault = true;
            } else if (extension == "xml") {
                if (contentType != "application/xml" && contentType != "text/xml")
                    fail("Invalid [Content_Types].xml: wrong content type for .xml parts: " + contentType);
            } else if (extension == "model") {
                if (contentType != kModelContentType)
                    fail("Invalid [Content_Types].xml: wrong content type for .model parts: " + contentType);
                modelType = true;
            } else {
                fail("Unsupported content type default extension '." + extension + "' in [Content_Types].xml");
            }
        } else if (e.name == "Override") {
            allowOnlyAttributes(e, {"PartName", "ContentType"}, "<Override> in [Content_Types].xml");
            const std::string partName = requireAttribute(e, "PartName", "<Override>");
            const std::string contentType = requireAttribute(e, "ContentType", "<Override>");
            finishLeaf(parser, e, "[Content_Types].xml");
            if (partName != kModelPart)
                fail("Unsupported content type override for part '" + partName + "'");
            if (contentType != kModelContentType)
                fail("Invalid [Content_Types].xml: wrong content type '" + contentType + "' for " + partName);
            modelType = true;
        } else {
            fail("Invalid [Content_Types].xml: unexpected element <" + e.name + ">");
        }
    }
    const XmlEvent tail = parser.next();
    if (tail.kind != XmlEvent::Kind::Eof) fail("Invalid [Content_Types].xml: trailing content");
    if (relsDefaultWrong)
        fail("Invalid [Content_Types].xml: wrong content type for .rels parts (expected " +
             std::string(kRelsContentType) + ")");
    if (!relsDefault) fail("Invalid [Content_Types].xml: missing default content type for .rels parts");
    if (!modelType)
        fail("Invalid [Content_Types].xml: missing content type for " + std::string(kModelPart));
}

void validateRelationships(std::string_view xml) {
    XmlParser parser(xml);
    XmlEvent root = parser.next();
    if (root.kind != XmlEvent::Kind::Start || root.name != "Relationships")
        fail("Invalid _rels/.rels: expected a <Relationships> root element");
    allowOnlyAttributes(root, {"xmlns"}, "<Relationships>");
    if (requireAttribute(root, "xmlns", "<Relationships>") != kRelationshipsNamespace)
        fail("Invalid _rels/.rels: unexpected relationships namespace");
    if (root.selfClosing) fail("Invalid _rels/.rels: no relationships declared");
    std::set<std::string> ids;
    int modelRelationships = 0;
    for (;;) {
        XmlEvent e = parser.next();
        if (e.kind == XmlEvent::Kind::End) break;
        if (e.kind == XmlEvent::Kind::Text) {
            if (!isWhitespaceOnly(e.text)) fail("Invalid _rels/.rels: unexpected text content");
            continue;
        }
        if (e.name != "Relationship")
            fail("Invalid _rels/.rels: unexpected element <" + e.name + ">");
        allowOnlyAttributes(e, {"Id", "Type", "Target"}, "<Relationship>");
        const std::string id = requireAttribute(e, "Id", "<Relationship>");
        const std::string type = requireAttribute(e, "Type", "<Relationship>");
        const std::string target = requireAttribute(e, "Target", "<Relationship>");
        if (id.empty()) fail("Invalid _rels/.rels: relationship Id is empty");
        if (!ids.insert(id).second) fail("Invalid _rels/.rels: duplicate relationship Id '" + id + "'");
        finishLeaf(parser, e, "_rels/.rels");
        if (type != kModelRelType)
            fail("Unsupported relationship type in _rels/.rels: " + type);
        if (target != kModelPart && target != "3D/3dmodel.model")
            fail("Invalid _rels/.rels: relationship target '" + target + "' is not " + std::string(kModelPart));
        if (++modelRelationships > 1)
            fail("Invalid _rels/.rels: duplicate 3D model relationships");
    }
    const XmlEvent tail = parser.next();
    if (tail.kind != XmlEvent::Kind::Eof) fail("Invalid _rels/.rels: trailing content");
    if (modelRelationships != 1)
        fail("Invalid _rels/.rels: missing relationship to " + std::string(kModelPart));
}

// ---------------------------------------------------------------------------
// 3D model parsing and validation
// ---------------------------------------------------------------------------

struct BaseMaterial {
    std::string name;
    std::string color; // #RRGGBB
};

struct ObjectRecord {
    int id = 0;
    std::string name;
    bool hasPid = false;
    bool hasPindex = false;
    int pid = 0;
    int pindex = 0;
    bool hasMesh = false;
    bool hasVertices = false;
    bool hasTriangles = false;
    std::vector<std::array<double, 3>> vertices;
    std::vector<std::array<std::uint32_t, 3>> triangles;
};

ThreeMfSummary parseModel(std::string_view xml) {
    enum class Ctx { Model, Metadata, Resources, BaseMaterials, Object, Mesh, Vertices, Triangles, Build, Leaf };
    struct Frame {
        Ctx ctx;
        int ref = 0; // basematerials id or object id
    };
    XmlParser parser(xml);
    std::vector<Frame> stack;
    std::map<int, std::vector<BaseMaterial>> baseMaterials;
    std::map<int, ObjectRecord> objects;
    std::vector<int> buildItems;
    bool seenResources = false;
    bool seenBuild = false;

    auto object = [&](int id) -> ObjectRecord& {
        const auto it = objects.find(id);
        if (it == objects.end()) fail("Internal error: unknown object context");
        return it->second;
    };

    for (;;) {
        XmlEvent e = parser.next();
        if (e.kind == XmlEvent::Kind::Eof) break;
        if (e.kind == XmlEvent::Kind::Text) {
            if (stack.empty()) continue; // parser already filters out-of-root text
            if (stack.back().ctx == Ctx::Metadata) continue;
            if (!isWhitespaceOnly(e.text)) fail("Malformed 3D model: unexpected text content");
            continue;
        }
        if (e.kind == XmlEvent::Kind::End) {
            if (stack.empty()) fail("Malformed 3D model: unbalanced end tag");
            const Frame frame = stack.back();
            stack.pop_back();
            if (frame.ctx == Ctx::Mesh) {
                ObjectRecord& obj = object(frame.ref);
                if (!obj.hasVertices || !obj.hasTriangles)
                    fail("Invalid mesh in object id=" + std::to_string(obj.id) +
                         ": both <vertices> and <triangles> are required");
                if (obj.triangles.empty())
                    fail("Invalid mesh in object id=" + std::to_string(obj.id) + ": no triangles");
                if (obj.vertices.size() < 3)
                    fail("Invalid mesh in object id=" + std::to_string(obj.id) + ": fewer than 3 vertices");
            } else if (frame.ctx == Ctx::BaseMaterials) {
                if (baseMaterials[frame.ref].empty())
                    fail("Invalid basematerials id=" + std::to_string(frame.ref) + ": no <base> entries");
            }
            continue;
        }
        // Start tag / empty-element tag.
        if (stack.empty()) {
            if (e.name != "model")
                fail("Invalid 3D model: expected a <model> root element, found <" + e.name + ">");
            allowOnlyAttributes(e, {"xmlns", "unit", "xml:lang"}, "<model>");
            const std::string xmlns = requireAttribute(e, "xmlns", "<model>");
            if (xmlns != kCoreNamespace)
                fail("Unsupported 3D model namespace '" + xmlns + "' (expected " + std::string(kCoreNamespace) + ")");
            const std::string unit = requireAttribute(e, "unit", "<model>");
            if (unit != "millimeter")
                fail("Unsupported 3MF unit '" + unit + "' (expected 'millimeter')");
            if (const std::string* lang = findAttribute(e, "xml:lang")) {
                if (lang->empty()) fail("Invalid xml:lang attribute on <model>");
                for (const char c : *lang) {
                    const unsigned char u = static_cast<unsigned char>(c);
                    if (!(std::isalnum(u) || c == '-')) fail("Invalid xml:lang attribute on <model>: '" + *lang + "'");
                }
            }
            if (e.selfClosing) fail("Invalid 3D model: <model> is empty");
            stack.push_back({Ctx::Model, 0});
            continue;
        }
        const Frame parent = stack.back();
        switch (parent.ctx) {
            case Ctx::Model: {
                if (e.name == "metadata") {
                    if (e.selfClosing) break;
                    stack.push_back({Ctx::Metadata, 0});
                } else if (e.name == "resources") {
                    if (seenResources) fail("Invalid 3D model: duplicate <resources> element");
                    seenResources = true;
                    if (!e.selfClosing) stack.push_back({Ctx::Resources, 0});
                } else if (e.name == "build") {
                    if (seenBuild) fail("Invalid 3D model: duplicate <build> element");
                    seenBuild = true;
                    if (e.selfClosing) fail("Invalid 3D model: <build> is empty");
                    stack.push_back({Ctx::Build, 0});
                } else {
                    fail("Unsupported element <" + e.name + "> in 3D model");
                }
                break;
            }
            case Ctx::Metadata: {
                if (!e.selfClosing) stack.push_back({Ctx::Metadata, 0});
                break;
            }
            case Ctx::Resources: {
                if (e.name == "basematerials") {
                    allowOnlyAttributes(e, {"id"}, "<basematerials>");
                    const int id = parseIntValue(requireAttribute(e, "id", "<basematerials>"), "basematerials id");
                    if (id <= 0) fail("Invalid basematerials id=" + std::to_string(id) + ": must be positive");
                    if (baseMaterials.count(id)) fail("Duplicate basematerials id=" + std::to_string(id));
                    baseMaterials.emplace(id, std::vector<BaseMaterial>{});
                    if (e.selfClosing) fail("Invalid basematerials id=" + std::to_string(id) + ": no <base> entries");
                    stack.push_back({Ctx::BaseMaterials, id});
                } else if (e.name == "object") {
                    allowOnlyAttributes(e, {"id", "type", "pid", "pindex", "name"}, "<object>");
                    const int id = parseIntValue(requireAttribute(e, "id", "<object>"), "object id");
                    if (id <= 0) fail("Invalid object id=" + std::to_string(id) + ": must be positive");
                    if (objects.count(id)) fail("Duplicate object id " + std::to_string(id) + " in 3D model");
                    if (const std::string* type = findAttribute(e, "type")) {
                        if (*type != "model")
                            fail("Unsupported object type '" + *type + "' for object id=" + std::to_string(id) +
                                 " (only 'model' is supported)");
                    }
                    ObjectRecord record;
                    record.id = id;
                    if (const std::string* name = findAttribute(e, "name")) record.name = *name;
                    if (const std::string* pid = findAttribute(e, "pid")) {
                        record.hasPid = true;
                        record.pid = parseIntValue(*pid, "object pid");
                    }
                    if (const std::string* pindex = findAttribute(e, "pindex")) {
                        record.hasPindex = true;
                        record.pindex = parseIntValue(*pindex, "object pindex");
                    }
                    objects.emplace(id, std::move(record));
                    if (e.selfClosing)
                        fail("Invalid object id=" + std::to_string(id) + ": missing <mesh>");
                    stack.push_back({Ctx::Object, id});
                } else {
                    fail("Unsupported element <" + e.name + "> in <resources>");
                }
                break;
            }
            case Ctx::BaseMaterials: {
                if (e.name != "base")
                    fail("Unsupported element <" + e.name + "> in <basematerials>");
                allowOnlyAttributes(e, {"name", "displaycolor"}, "<base>");
                BaseMaterial base;
                base.name = requireAttribute(e, "name", "<base>");
                if (base.name.empty()) fail("Invalid <base>: material name is empty");
                base.color = parseDisplayColor(requireAttribute(e, "displaycolor", "<base>"));
                baseMaterials[parent.ref].push_back(std::move(base));
                if (!e.selfClosing) stack.push_back({Ctx::Leaf, 0});
                break;
            }
            case Ctx::Object: {
                ObjectRecord& obj = object(parent.ref);
                if (e.name == "mesh") {
                    if (obj.hasMesh) fail("Invalid object id=" + std::to_string(obj.id) + ": multiple <mesh> elements");
                    obj.hasMesh = true;
                    if (e.selfClosing)
                        fail("Invalid mesh in object id=" + std::to_string(obj.id) + ": mesh is empty");
                    stack.push_back({Ctx::Mesh, obj.id});
                } else {
                    fail("Unsupported element <" + e.name + "> in <object> (only <mesh> is supported)");
                }
                break;
            }
            case Ctx::Mesh: {
                ObjectRecord& obj = object(parent.ref);
                if (e.name == "vertices") {
                    if (obj.hasVertices)
                        fail("Invalid object id=" + std::to_string(obj.id) + ": multiple <vertices> elements");
                    obj.hasVertices = true;
                    if (!e.selfClosing) stack.push_back({Ctx::Vertices, obj.id});
                } else if (e.name == "triangles") {
                    if (obj.hasTriangles)
                        fail("Invalid object id=" + std::to_string(obj.id) + ": multiple <triangles> elements");
                    obj.hasTriangles = true;
                    if (!e.selfClosing) stack.push_back({Ctx::Triangles, obj.id});
                } else {
                    fail("Unsupported element <" + e.name + "> in <mesh>");
                }
                break;
            }
            case Ctx::Vertices: {
                if (e.name != "vertex") fail("Unsupported element <" + e.name + "> in <vertices>");
                ObjectRecord& obj = object(parent.ref);
                allowOnlyAttributes(e, {"x", "y", "z"}, "<vertex>");
                std::array<double, 3> point{};
                point[0] = parseNumberValue(requireAttribute(e, "x", "<vertex>"), "vertex x");
                point[1] = parseNumberValue(requireAttribute(e, "y", "<vertex>"), "vertex y");
                point[2] = parseNumberValue(requireAttribute(e, "z", "<vertex>"), "vertex z");
                obj.vertices.push_back(point);
                if (!e.selfClosing) stack.push_back({Ctx::Leaf, 0});
                break;
            }
            case Ctx::Triangles: {
                if (e.name != "triangle") fail("Unsupported element <" + e.name + "> in <triangles>");
                ObjectRecord& obj = object(parent.ref);
                allowOnlyAttributes(e, {"v1", "v2", "v3"}, "<triangle>");
                std::array<int, 3> index{};
                index[0] = parseIntValue(requireAttribute(e, "v1", "<triangle>"), "triangle v1");
                index[1] = parseIntValue(requireAttribute(e, "v2", "<triangle>"), "triangle v2");
                index[2] = parseIntValue(requireAttribute(e, "v3", "<triangle>"), "triangle v3");
                for (int k = 0; k < 3; ++k) {
                    if (static_cast<size_t>(index[k]) >= obj.vertices.size())
                        fail("Triangle index out of range in object id=" + std::to_string(obj.id) +
                             ": v" + std::to_string(k + 1) + "=" + std::to_string(index[k]) + " but the mesh has " +
                             std::to_string(obj.vertices.size()) + " vertices");
                }
                const auto& a = obj.vertices[static_cast<size_t>(index[0])];
                const auto& b = obj.vertices[static_cast<size_t>(index[1])];
                const auto& c = obj.vertices[static_cast<size_t>(index[2])];
                const double ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
                const double vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
                const double nx = uy * vz - uz * vy;
                const double ny = uz * vx - ux * vz;
                const double nz = ux * vy - uy * vx;
                if (!(nx * nx + ny * ny + nz * nz > 0.0))
                    fail("Degenerate triangle in object id=" + std::to_string(obj.id) + " (zero area or repeated index)");
                obj.triangles.push_back({static_cast<std::uint32_t>(index[0]),
                                         static_cast<std::uint32_t>(index[1]),
                                         static_cast<std::uint32_t>(index[2])});
                if (!e.selfClosing) stack.push_back({Ctx::Leaf, 0});
                break;
            }
            case Ctx::Build: {
                if (e.name != "item") fail("Unsupported element <" + e.name + "> in <build>");
                allowOnlyAttributes(e, {"objectid"}, "<item>");
                const int id = parseIntValue(requireAttribute(e, "objectid", "<item>"), "build item objectid");
                if (id <= 0) fail("Invalid build item: objectid must be positive");
                buildItems.push_back(id);
                if (!e.selfClosing) stack.push_back({Ctx::Leaf, 0});
                break;
            }
            case Ctx::Leaf: {
                fail("Unsupported element <" + e.name + "> inside a leaf element");
            }
        }
    }

    if (!seenResources) fail("Invalid 3D model: missing <resources>");
    if (!seenBuild) fail("Invalid 3D model: missing <build>");
    if (objects.empty()) fail("Invalid 3D model: no objects");
    if (buildItems.empty()) fail("Invalid 3D model: <build> contains no items");

    // Validate basematerials references for every object.
    for (const auto& [id, obj] : objects) {
        if (!obj.hasMesh) fail("Invalid object id=" + std::to_string(id) + ": missing <mesh>");
        if (!obj.hasPid)
            fail("Invalid object id=" + std::to_string(id) + ": missing pid (basematerials reference)");
        if (obj.pid <= 0) fail("Invalid object id=" + std::to_string(id) + ": pid must be positive");
        const auto bases = baseMaterials.find(obj.pid);
        if (bases == baseMaterials.end())
            fail("Object id=" + std::to_string(id) + " references unknown basematerials pid=" +
                 std::to_string(obj.pid));
        const int pindex = obj.hasPindex ? obj.pindex : 0;
        if (pindex < 0 || static_cast<size_t>(pindex) >= bases->second.size())
            fail("Object id=" + std::to_string(id) + " pindex=" + std::to_string(pindex) +
                 " is out of range for basematerials id=" + std::to_string(obj.pid) + " (" +
                 std::to_string(bases->second.size()) + " bases)");
    }

    // Build items must reference known objects and cover each exactly once.
    std::set<int> covered;
    for (const int id : buildItems) {
        if (!objects.count(id))
            fail("Build item references unknown object id=" + std::to_string(id));
        if (!covered.insert(id).second)
            fail("Build references object id=" + std::to_string(id) + " more than once");
    }
    if (covered.size() != objects.size()) {
        for (const auto& [id, obj] : objects)
            if (!covered.count(id))
                fail("Object id=" + std::to_string(id) + " is not referenced by the build");
    }

    ThreeMfSummary summary;
    summary.unit = "millimeter";
    for (const int id : buildItems) {
        const ObjectRecord& obj = objects.at(id);
        const BaseMaterial& base = baseMaterials.at(obj.pid)[static_cast<size_t>(obj.pindex)];
        ThreeMfObject item;
        item.name = wideFromUtf8(obj.name);
        item.material = base.name;
        item.color = base.color;
        item.triangles = obj.triangles.size();
        item.min_mm = {obj.vertices[0][0], obj.vertices[0][1], obj.vertices[0][2]};
        item.max_mm = item.min_mm;
        for (const auto& v : obj.vertices) {
            for (int k = 0; k < 3; ++k) {
                item.min_mm[k] = std::min(item.min_mm[k], v[k]);
                item.max_mm[k] = std::max(item.max_mm[k], v[k]);
            }
        }
        summary.triangles += item.triangles;
        summary.objects.push_back(std::move(item));
    }
    return summary;
}

// Reference meshes keep their triangulation inside Solid's Poly_Triangulation
// rather than in a BRep shape. Solid::meshTriangles() is expected to return it
// (and is always tried first); should a build of the geometry layer only
// handle exact shapes there, fall back to the public binary-STL export of the
// single reference mesh so 3MF export still carries the original triangles.
std::vector<std::array<Point, 3>> referenceMeshTriangles(const Solid& solid) {
    std::ostringstream stream(std::ios::out | std::ios::binary);
    Solid::exportStl(stream, {solid}, true);
    const std::string bytes = stream.str();
    if (bytes.size() < 84) fail("Cannot read the triangulation of a reference mesh for 3MF export");
    const std::uint32_t count = u32At(bytes, 80);
    if (bytes.size() != 84 + static_cast<std::size_t>(count) * 50)
        fail("Unexpected STL payload while reading the triangulation of a reference mesh");
    std::vector<std::array<Point, 3>> triangles;
    triangles.reserve(count);
    const auto coordinate = [&](std::size_t offset) {
        float value = 0.0f;
        std::memcpy(&value, bytes.data() + offset, sizeof(value));
        return static_cast<double>(value);
    };
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t base = 84 + static_cast<std::size_t>(i) * 50 + 12;
        std::array<Point, 3> triangle;
        triangle[0] = {coordinate(base), coordinate(base + 4), coordinate(base + 8)};
        triangle[1] = {coordinate(base + 12), coordinate(base + 16), coordinate(base + 20)};
        triangle[2] = {coordinate(base + 24), coordinate(base + 28), coordinate(base + 32)};
        triangles.push_back(triangle);
    }
    return triangles;
}

} // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

std::string write3mf(const Document& doc) {
    doc.requireDeliverableHistory();
    struct Prepared {
        std::string name;          // validated UTF-8 (not yet XML-escaped)
        std::string material;      // validated UTF-8 (not yet XML-escaped)
        std::string color;         // canonical #RRGGBB
        std::vector<std::array<double, 3>> vertices;
        std::vector<std::array<std::uint32_t, 3>> triangles;
    };
    std::vector<Prepared> prepared;
    std::size_t totalTriangles = 0;

    for (const Body& body : doc.bodies()) {
        if (!body.visible) continue;
        const std::string label = "body " + std::to_string(body.id);
        Prepared object;
        object.name = utf8FromWide(body.name, "Object name of " + label);
        validateUtf8(body.material, true, "Material name of " + label);
        if (body.material.empty()) fail("Material name of " + label + " is empty");
        object.material = body.material;
        object.color = canonicalColor(body.color);

        std::vector<std::array<Point, 3>> mesh;
        if (body.solid.isMesh()) {
            // Reference meshes reuse their stored triangulation. Solid::meshTriangles
            // provides it on current builds; if the geometry layer cannot supply a
            // reference-mesh triangulation, fall back to the public binary-STL export.
            try {
                mesh = body.solid.meshTriangles(true);
            } catch (const std::exception&) {
                mesh.clear();
            }
            if (mesh.empty()) mesh = referenceMeshTriangles(body.solid);
        } else {
            mesh = body.solid.meshTriangles(true);
        }
        if (mesh.empty())
            fail("No triangles were generated for " + label + "; cannot export it to 3MF");
        std::map<std::array<std::uint64_t, 3>, std::uint32_t> vertexIndex;
        object.vertices.reserve(mesh.size());
        object.triangles.reserve(mesh.size());
        for (const auto& triangle : mesh) {
            std::array<std::uint32_t, 3> indices{};
            for (int k = 0; k < 3; ++k) {
                const Point& p = triangle[static_cast<size_t>(k)];
                if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
                    fail("Non-finite vertex coordinate in the mesh of " + label + "; cannot export it to 3MF");
            }
            // Skip degenerate (zero-area) triangles; a mesh consisting only of
            // those is rejected below.
            const Point& a = triangle[0];
            const Point& b = triangle[1];
            const Point& c = triangle[2];
            const double ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
            const double vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
            const double nx = uy * vz - uz * vy;
            const double ny = uz * vx - ux * vz;
            const double nz = ux * vy - uy * vx;
            if (!(nx * nx + ny * ny + nz * nz > 0.0)) continue;
            for (int k = 0; k < 3; ++k) {
                const Point& p = triangle[static_cast<size_t>(k)];
                const std::array<std::uint64_t, 3> key{std::bit_cast<std::uint64_t>(p.x),
                                                       std::bit_cast<std::uint64_t>(p.y),
                                                       std::bit_cast<std::uint64_t>(p.z)};
                const auto [it, inserted] = vertexIndex.emplace(key, static_cast<std::uint32_t>(object.vertices.size()));
                if (inserted) object.vertices.push_back({p.x, p.y, p.z});
                indices[static_cast<size_t>(k)] = it->second;
            }
            object.triangles.push_back(indices);
        }
        if (object.triangles.empty())
            fail("The mesh of " + label + " has no non-degenerate triangles; cannot export it to 3MF");
        totalTriangles += object.triangles.size();
        prepared.push_back(std::move(object));
    }
    if (prepared.empty()) fail("No visible object for 3MF");

    // ---- 3D/3dmodel.model ----
    std::string model;
    model.reserve(4096 + totalTriangles * 170 + prepared.size() * 160);
    model += "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    model += "<model unit=\"millimeter\" xml:lang=\"en-US\" xmlns=\"";
    model += kCoreNamespace;
    model += "\">\n <resources>\n  <basematerials id=\"1\">\n";
    for (const auto& object : prepared) {
        model += "   <base name=\"";
        appendEscaped(model, object.material);
        model += "\" displaycolor=\"";
        model += object.color;
        model += "FF\"/>\n";
    }
    model += "  </basematerials>\n";
    for (size_t i = 0; i < prepared.size(); ++i) {
        const auto& object = prepared[i];
        const std::string objectId = std::to_string(i + 2);
        model += "  <object id=\"";
        model += objectId;
        model += "\" type=\"model\" pid=\"1\" pindex=\"";
        model += std::to_string(i);
        model += "\" name=\"";
        appendEscaped(model, object.name);
        model += "\">\n   <mesh>\n    <vertices>\n";
        for (const auto& v : object.vertices) {
            model += "     <vertex x=\"";
            model += formatNumber(v[0]);
            model += "\" y=\"";
            model += formatNumber(v[1]);
            model += "\" z=\"";
            model += formatNumber(v[2]);
            model += "\"/>\n";
        }
        model += "    </vertices>\n    <triangles>\n";
        for (const auto& t : object.triangles) {
            model += "     <triangle v1=\"";
            model += std::to_string(t[0]);
            model += "\" v2=\"";
            model += std::to_string(t[1]);
            model += "\" v3=\"";
            model += std::to_string(t[2]);
            model += "\"/>\n";
        }
        model += "    </triangles>\n   </mesh>\n  </object>\n";
    }
    model += " </resources>\n <build>\n";
    for (size_t i = 0; i < prepared.size(); ++i) {
        model += "  <item objectid=\"";
        model += std::to_string(i + 2);
        model += "\"/>\n";
    }
    model += " </build>\n</model>\n";

    // ---- OPC package ----
    static const std::string kContentTypes =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">\n"
        " <Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>\n"
        " <Default Extension=\"xml\" ContentType=\"application/xml\"/>\n"
        " <Override PartName=\"/3D/3dmodel.model\" "
        "ContentType=\"application/vnd.ms-package.3dmanufacturing-3dmodel+xml\"/>\n"
        "</Types>\n";
    static const std::string kRels =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">\n"
        " <Relationship Id=\"rel-1\" "
        "Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\" "
        "Target=\"/3D/3dmodel.model\"/>\n"
        "</Relationships>\n";

    std::vector<ZipItem> items;
    items.reserve(3);
    items.push_back({std::string(kContentTypesPart), kContentTypes});
    items.push_back({std::string(kRelsPart), kRels});
    items.push_back({"3D/3dmodel.model", std::move(model)});
    return buildZip(items);
}

ThreeMfSummary inspect3mf(const std::string& bytes) {
    const auto entries = readZip(bytes);
    const auto require = [&](std::string_view part) -> std::string_view {
        const auto it = entries.find(std::string(part));
        if (it == entries.end()) fail("Invalid 3MF package: missing required part " + std::string(part));
        return it->second;
    };
    const std::string_view contentTypes = require(kContentTypesPart);
    const std::string_view relationships = require(kRelsPart);
    const std::string_view model = require("3D/3dmodel.model");
    validateContentTypes(contentTypes);
    validateRelationships(relationships);
    return parseModel(model);
}

} // namespace rad3d::exchange

namespace rad3d::files {

void export3mf(const Document& doc, const Path& path) {
    if (path.empty()) throw std::runtime_error("3MF export path is empty");
    const std::string bytes = exchange::write3mf(doc);
    writeAtomic(path, bytes);
}

} // namespace rad3d::files
