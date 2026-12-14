/* snapshot.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Parses one image and writes a deterministic text dump of everything FfsParser produces.
 Usage: uefitool_snapshot [--brute-force] [--bf-work] [--guids guids.csv] [--keys leakedkeys.pem]
                          [--unpacked DIR] [-o output.txt] image
 -o - writes to stdout, as no -o does. --bf-work writes the most work each brute-force detector did in one
 leaf to stderr, in hundredths of the leaf's size.
 */

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "../../common/basetypes.h"
#include "../../common/ustring.h"
#include "../../common/ubytearray.h"
#include "../../common/treemodel.h"
#include "../../common/treeitem.h"
#include "../../common/ffsparser.h"
#include "../../common/ffs.h"
#include "../../common/types.h"
#include "../../common/records.h"
#include "../../common/guiddatabase.h"
#include "../../common/keydatabase.h"
#include "../../common/utility.h"

// Same conversion on both backends
static std::string str(const UString & s)
{
#if defined(QT_CORE_LIB)
    return s.toUtf8().toStdString();
#else
    return std::string(static_cast<const char*>(s), (size_t)s.length());
#endif
}

// Escape control characters so every record stays on one line
static std::string esc(const std::string & s)
{
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\\') {
            out += "\\\\";
        }
        else if (c < 0x20 || c == 0x7F) {
            char buf[8];
            snprintf(buf, sizeof(buf), "\\x%02X", c);
            out += buf;
        }
        else {
            out += (char)c;
        }
    }
    return out;
}

static std::string hex(UINT64 v)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "%" PRIX64 "h", v);
    return buf;
}

// Size and CRC32 of an item part
static std::string part(const UByteArray & a)
{
    if (a.isEmpty())
        return "0";
    char buf[48];
    UINT32 crc = (UINT32)crc32(0, reinterpret_cast<const Bytef*>(a.constData()), (uInt)a.size());
    snprintf(buf, sizeof(buf), "%Xh:%08X", (UINT32)a.size(), crc);
    return buf;
}

static std::string guid(const EFI_GUID & g)
{
    return str(guidToUString(g, false));
}

// Rows from the top, e.g. 0.3.1; "-" for an invalid index
static std::string path(const UModelIndex & index)
{
    if (!index.isValid())
        return "-";
    std::vector<int> rows;
    for (UModelIndex i = index; i.isValid(); i = i.parent())
        rows.push_back(i.row());
    std::string out;
    for (size_t k = rows.size(); k > 0; k--) {
        if (!out.empty())
            out += '.';
        out += std::to_string(rows[k - 1]);
    }
    return out;
}

static void lines(std::ostream & out, const std::string & prefix, const std::string & text)
{
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos)
            end = text.size();
        out << prefix << esc(text.substr(start, end - start)) << '\n';
        start = end + 1;
    }
}

// Parsing data is a raw struct copy; decode field by field so padding bytes don't matter
// The parsing data of an item, from its records, in the text the snapshots had when an item kept one blob:
// the facts learned later are records of their own now, and are folded back into the item's line
static std::string parsingData(const TreeModel & model, const UModelIndex & index)
{
    const std::vector<ItemRecord> records = model.records(index);
    if (records.empty())
        return std::string();
    const UINT8 type = model.type(index);
    const UINT8 subtype = model.subtype(index);
    std::ostringstream o;
    if (type == Types::Volume) {
        VOLUME_RECORD p;
        if (model.record(index, p)) {
            VOLUME_CUT_RECORD cut = { };
            model.record(index, cut);
            o
                << "volume ffsVersion="
                << (unsigned)p.ffsVersion
                << " revision="
                << (unsigned)p.revision
                << " emptyByte="
                << hex(p.emptyByte)
                << " alignment="
                << hex(p.alignment)
                << " usedSpace="
                << hex(p.usedSpace)
                << " hasValidUsedSpace="
                << (model.records(index, RecordKinds::VolumeUsedSpace).empty() ? 0 : 1)
                << " hasExtendedHeader="
                << (unsigned)p.hasExtendedHeader;
            if (cut.cutSize)
                o << " cutSize=" << hex(cut.cutSize);
            if (p.hasExtendedHeader)
                o << " extendedHeaderGuid=" << guid(p.extendedHeaderGuid);
            o << " hasAppleCrc32=" << (unsigned)p.hasAppleCrc32 << " isWeakAligned=" << (unsigned)p.isWeakAligned;
            return o.str();
        }
    }
    else if (type == Types::File) {
        FILE_RECORD p;
        if (model.record(index, p)) {
            o << "file emptyByte=" << hex(p.emptyByte) << " guid=" << guid(p.guid);
            return o.str();
        }
    }
    else if (type == Types::Section && subtype == EFI_SECTION_COMPRESSION) {
        COMPRESSED_SECTION_RECORD p;
        if (model.record(index, p)) {
            COMPRESSED_SECTION_BODY_RECORD body = { };
            model.record(index, body);
            o
                << "compressed uncompressedSize="
                << hex(p.uncompressedSize)
                << " compressionType="
                << (unsigned)p.compressionType
                << " algorithm="
                << (unsigned)body.algorithm
                << " dictionarySize="
                << hex(body.dictionarySize);
            return o.str();
        }
    }
    else if (type == Types::Section && subtype == EFI_SECTION_GUID_DEFINED) {
        GUIDED_SECTION_RECORD p;
        if (model.record(index, p)) {
            GUIDED_SECTION_BODY_RECORD body = { };
            model.record(index, body);
            o << "guided guid=" << guid(p.guid) << " dictionarySize=" << hex(body.dictionarySize);
            return o.str();
        }
    }
    else if (type == Types::Section && subtype == EFI_SECTION_FREEFORM_SUBTYPE_GUID) {
        FREEFORM_GUIDED_SECTION_RECORD p;
        if (model.record(index, p)) {
            o << "freeform guid=" << guid(p.guid);
            return o.str();
        }
    }
    else if ((type == Types::Section && subtype == EFI_SECTION_TE)
             || (type == Types::ExecutableImage && subtype == Subtypes::TeExecutableImage)) {
        TE_IMAGE_SECTION_RECORD p;
        if (model.record(index, p)) {
            TE_IMAGE_BASE_TYPE_RECORD baseType = { };
            model.record(index, baseType);
            o
                << "te originalImageBase="
                << hex(p.originalImageBase)
                << " adjustedImageBase="
                << hex(p.adjustedImageBase)
                << " imageBaseType="
                << (unsigned)baseType.imageBaseType;
            return o.str();
        }
    }
    else if (type == Types::NvarEntry) {
        NVAR_ENTRY_RECORD p;
        if (model.record(index, p)) {
            o
                << "nvar emptyByte="
                << hex(p.emptyByte)
                << " isValid="
                << (unsigned)p.isValid
                << " next="
                << hex(p.next);
            return o.str();
        }
    }
    return "unknown " + part(records[0].data);
}

// The first line of an item, which the brute-force section repeats for each find
static void itemHead(std::ostream & out, const TreeModel & model, const UModelIndex & index)
{
    const UINT8 type = model.type(index);
    const UINT8 subtype = model.subtype(index);

    out
        << '['
        << path(index)
        << "] "
        << str(itemTypeToUString(type))
        << " / "
        << str(itemSubtypeToUString(type, subtype))
        << " | "
        << esc(str(model.name(index)));
    if (!model.text(index).isEmpty())
        out << " | " << esc(str(model.text(index)));
    out << '\n';
}

static void dumpItem(std::ostream & out, const TreeModel & model, const UModelIndex & index)
{
    const TreeItem* item = static_cast<const TreeItem*>(index.internalPointer());
    itemHead(out, model, index);

    // Base is only valid for items physically present in the image, not for children of compressed ones
    const UModelIndex parent = index.parent();
    const bool hasBase = !model.compressed(index) || (parent.isValid() && !model.compressed(parent));
    out
        << "  offset="
        << hex(model.offset(index))
        << " base="
        << (hasBase ? hex(model.base(index)) : "-")
        << " fixed="
        << (model.fixed(index) ? 1 : 0)
        << " compressed="
        << (model.compressed(index) ? 1 : 0)
        << " marking="
        << (unsigned)model.marking(index);
    if (model.action(index) != Actions::NoAction)
        out << " action=" << str(actionTypeToUString(model.action(index)));
    out << '\n';

    out << "  header=" << part(item->header()) << " body=" << part(item->body()) << " tail=" << part(item->tail());
    if (!model.hasEmptyAlignmentBytes(index))
        out << " align=" << part(model.alignmentBytes(index));
    if (!model.hasEmptyUncompressedData(index))
        out << " uncompressed=" << part(model.uncompressedData(index));
    out << '\n';

    const std::string pdata = parsingData(model, index);
    if (!pdata.empty())
        out << "  pdata: " << pdata << '\n';
    lines(out, "  | ", str(model.info(index)));

    for (int i = 0; i < model.rowCount(index); i++)
        dumpItem(out, model, model.index(i, 0, index));
}

static void dump(std::ostream & out, const TreeModel & model, const FfsParser & parser, USTATUS result,
                 size_t size)
{
    out << "# uefitool_snapshot v1\n# size " << hex(size) << "\n## tree\n";
    for (int i = 0; i < model.rowCount(); i++)
        dumpItem(out, model, model.index(i, 0));

    out << "## messages\n";
    std::vector<std::pair<UString, UModelIndex>> messages = parser.getMessages();
    for (size_t i = 0; i < messages.size(); i++)
        out << '[' << path(messages[i].second) << "] " << esc(str(messages[i].first)) << '\n';

    if (parser.getBruteForce()) {
        out << "## brute force\n";
        std::vector<UModelIndex> finds = parser.getBruteForceFinds();
        for (size_t i = 0; i < finds.size(); i++)
            itemHead(out, model, finds[i]);
    }

    out << "## fit\n";
    std::vector<std::pair<std::vector<UString>, UModelIndex>> fit = parser.getFitTable();
    for (size_t i = 0; i < fit.size(); i++) {
        out << '[' << path(fit[i].second) << ']';
        for (size_t j = 0; j < fit[i].first.size(); j++)
            out << " | " << esc(str(fit[i].first[j]));
        out << '\n';
    }

    out << "## security\n";
    lines(out, "| ", str(parser.getSecurityInfo()));

    out << "## addresses\naddressDiff=" << hex(parser.getAddressDiff()) << '\n';
    std::vector<std::pair<UModelIndex, UINT64>> diffs = parser.getIndexesAddressDiffs();
    for (size_t i = 0; i < diffs.size(); i++)
        out << '[' << path(diffs[i].first) << "] " << hex(diffs[i].second) << '\n';

    out << "## result\nparse=" << result << " (" << esc(str(errorCodeToUString(result))) << ")\n";
}

// Writes the uncompressed data of every item that has some into dir, as <path>.bin, so a search for bytes the
// image holds only compressed reads them from the same parse. dir must exist
static bool writeUnpacked(const TreeModel & model, const UModelIndex & index, const std::string & dir)
{
    if (index.isValid() && !model.hasEmptyUncompressedData(index)) {
        const UByteArray data = model.uncompressedData(index);
        std::ofstream f((dir + "/" + path(index) + ".bin").c_str(), std::ios::binary | std::ios::trunc);
        f.write(data.constData(), data.size());
        if (!f)
            return false;
    }
    for (int i = 0; i < model.rowCount(index); i++) {
        if (!writeUnpacked(model, model.index(i, 0, index), dir))
            return false;
    }
    return true;
}

int main(int argc, char* argv[])
{
    std::string imagePath, outPath, guidsPath, unpackedPath;
#ifdef UEFITOOL_LEAKED_KEYS
    std::string keysPath = UEFITOOL_LEAKED_KEYS;
#else
    std::string keysPath;
#endif
    bool bruteForce = false, bruteForceWork = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc)
            outPath = argv[++i];
        else if (!strcmp(argv[i], "--brute-force"))
            bruteForce = true;
        else if (!strcmp(argv[i], "--bf-work"))
            bruteForceWork = true;
        else if (!strcmp(argv[i], "--guids") && i + 1 < argc)
            guidsPath = argv[++i];
        else if (!strcmp(argv[i], "--keys") && i + 1 < argc)
            keysPath = argv[++i];
        else if (!strcmp(argv[i], "--unpacked") && i + 1 < argc)
            unpackedPath = argv[++i];
        else if (argv[i][0] != '-' && imagePath.empty())
            imagePath = argv[i];
        else {
            imagePath.clear();
            break;
        }
    }
    if (imagePath.empty()) {
        std::cerr
            << "Usage: uefitool_snapshot [--brute-force] [--bf-work] [--guids guids.csv] [--keys leakedkeys.pem] "
               "[--unpacked DIR] [-o output.txt] image"
            << std::endl;
        return 2;
    }

    // Without --guids the database stays empty, so guids.csv updates don't change snapshots
    if (!guidsPath.empty())
        initGuidDatabase(UString(guidsPath.c_str()));
    // Unlike guids.csv, the leaked keys file is read by default: it changes rarely, and the warnings it brings
    // belong in the snapshots
    if (!keysPath.empty())
        initKeyDatabase(UString(keysPath.c_str()));

    std::ifstream in(imagePath.c_str(), std::ios::binary);
    if (!in) {
        std::cerr << "Can't open " << imagePath << std::endl;
        return 2;
    }
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.size() > (size_t)INT32_MAX) {
        std::cerr << "Image too large: " << imagePath << std::endl;
        return 2;
    }

    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(bruteForce);
    USTATUS result = parser.parse(UByteArray(bytes.data(), (int32_t)bytes.size()));

    // Apart from the snapshot, which stays the same with or without it
    if (bruteForceWork) {
        std::vector<std::pair<UString, UINT32>> work = parser.getBruteForceWork();
        for (size_t i = 0; i < work.size(); i++)
            std::cerr << "bf-work " << str(work[i].first) << ": " << work[i].second << '\n';
    }
    if (!unpackedPath.empty() && !writeUnpacked(model, UModelIndex(), unpackedPath)) {
        std::cerr << "Can't write the uncompressed data into " << unpackedPath << std::endl;
        return 2;
    }

    std::ostringstream out;
    dump(out, model, parser, result, bytes.size());
    if (outPath.empty() || outPath == "-") {
        std::cout << out.str();
        return 0;
    }
    std::ofstream f(outPath.c_str(), std::ios::binary | std::ios::trunc);
    f << out.str();
    if (!f) {
        std::cerr << "Can't write " << outPath << std::endl;
        return 2;
    }
    return 0;
}
