/* intel_boot_policy.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the boot policies of Intel's Boot Guard, called through the table of formats and by the parser of
 the FIT.
 */

#include "intel_boot_policy.h"

#include <algorithm>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../protectedranges.h"
#include "../../resolver.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_volume.h"

struct PolicyHash {
    UINT16 algorithm;
    UByteArray hash;
};

// What an IBBS element says about the initial boot block (IBB)
struct IbbElement {
    UINT8 setNumber;
    UINT8 pbetValue;
    INTEL_BOOT_POLICY_IBB_SETTINGS settings;
    PolicyHash postIbbHash; // Of the part behind the IBB
    UINT32 entryPoint;
    UINT16 hashesSize;
    std::vector<PolicyHash> hashes; // Version 1 has one
    PolicyHash obbHash;             // Version 2 only
    std::vector<INTEL_BOOT_POLICY_IBB_SEGMENT> segments;
};

struct PmdaEntry {
    UString tag; // Version 3 only, like the version
    UINT16 version;
    UINT32 address;
    UINT32 size;
    PolicyHash hash;
};

struct PmdaElement {
    INTEL_BOOT_POLICY_PMDA header;
    std::vector<PmdaEntry> entries;
};

// Platform configuration data. The range has no hashes if there is none
struct PcdElement {
    std::vector<UString> parts; // Their signatures without the underscores
    INTEL_BOOT_POLICY_BSIS_RANGE range;
    std::vector<PolicyHash> hashes;
};

// What is in an element of one of these three kinds
struct ElementContents {
    IbbElement ibb;
    PmdaElement pmda;
    PcdElement pcd;
};

static bool isVersion1(const IntelBootPolicy & policy)
{
    return policy.header.Version < INTEL_BOOT_GUARD_MANIFEST_VERSION_2;
}

// Reads a value and moves on behind it
template <typename T> static bool readNext(const ByteReader & reader, UINT64 & offset, T & value)
{
    if (!reader.read(offset, value))
        return false;
    offset += sizeof(value);
    return true;
}

// The same for a hash with its header, which states its size
static bool readNextHash(const ByteReader & reader, UINT64 & offset, PolicyHash & hash)
{
    INTEL_BOOT_POLICY_HASH_HEADER header;
    if (!readNext(reader, offset, header))
        return false;
    std::vector<char> bytes;
    if (!reader.readArray(offset, header.HashSize, bytes))
        return false;
    offset += header.HashSize;
    hash.algorithm = header.HashAlgorithm;
    hash.hash = UByteArray(bytes.data(), header.HashSize);
    return true;
}

// The size of an element of version 1, or 0 if it can't be told. The counts come from the image, so the elements
// behind it may be past its end
static UINT64 elementSizeV1(const ByteReader & reader, const UINT64 offset, const UINT64 signature)
{
    if (signature == INTEL_BOOT_POLICY_IBBS_SIGNATURE) {
        INTEL_BOOT_POLICY_V1_IBBS ibbs;
        if (!reader.read(offset, ibbs))
            return 0;
        return sizeof(ibbs) + (UINT64)ibbs.SegmentCount * sizeof(INTEL_BOOT_POLICY_IBB_SEGMENT);
    }
    if (signature != INTEL_BOOT_POLICY_PMDA_SIGNATURE)
        return 0;
    INTEL_BOOT_POLICY_PMDA pmda;
    if (!reader.read(offset + sizeof(INTEL_BOOT_POLICY_V1_ELEMENT_HEADER), pmda))
        return 0;
    return sizeof(INTEL_BOOT_POLICY_V1_ELEMENT_HEADER) + sizeof(pmda.TotalSize) + pmda.TotalSize;
}

static bool readElementsV1(const ByteReader & reader, const UINT64 start, IntelBootPolicy & policy)
{
    UINT64 offset = policy.headerSize;
    for (UINT32 i = 0; i < INTEL_BOOT_POLICY_MAX_ELEMENTS; i++) {
        INTEL_BOOT_POLICY_V1_ELEMENT_HEADER header;
        if (!reader.read(start + offset, header))
            return false;
        const UINT64 size = elementSizeV1(reader, start + offset, header.Signature);
        const IntelBootPolicyElement element = { header.Signature, header.Version, 0, 0,
                                                 (UINT32)offset,   (UINT32)size };
        policy.elements.push_back(element);
        if (header.Signature == INTEL_BOOT_POLICY_PMSG_SIGNATURE) {
            policy.signedSize = (UINT32)offset;
            return true;
        }
        if (size == 0)
            return false;
        offset += size;
    }
    return false;
}

// The elements have to lead to the key signature that the header of the policy states
static bool readElementsV2(const ByteReader & reader, const UINT64 start, IntelBootPolicy & policy)
{
    UINT32 offset = policy.headerSize;
    for (UINT32 i = 0; i < INTEL_BOOT_POLICY_MAX_ELEMENTS; i++) {
        INTEL_BOOT_POLICY_V2_ELEMENT_HEADER header;
        if (!reader.read(start + offset, header))
            return false;
        const IntelBootPolicyElement element = { header.Signature, header.Version, header.HeaderSpecific,
                                                 header.TotalSize, offset,         header.TotalSize };
        policy.elements.push_back(element);
        if (header.Signature == INTEL_BOOT_POLICY_PMSG_SIGNATURE) {
            policy.signedSize = offset + (UINT32)sizeof(header);
            return policy.signedSize == policy.header.KeySignatureOffset;
        }
        if (header.TotalSize < sizeof(header))
            return false;
        offset += header.TotalSize;
    }
    return false;
}

static bool readHeaderV1(const ByteReader & reader, const UINT64 offset, IntelBootPolicy & policy)
{
    INTEL_BOOT_POLICY_V1_HEADER header;
    if (!reader.read(offset, header))
        return false;
    policy.revision = header.BpmRevision;
    policy.bpSvn = header.BpSvn;
    policy.acmSvn = header.AcmSvn;
    policy.nemDataSize = header.NemDataSize;
    policy.headerSize = sizeof(header);
    return true;
}

static bool readHeaderV2(const ByteReader & reader, const UINT64 offset, IntelBootPolicy & policy)
{
    INTEL_BOOT_POLICY_V2_HEADER header;
    if (!reader.read(offset, header) || header.Header.TotalSize != sizeof(header))
        return false;
    policy.revision = header.BpmRevision;
    policy.bpSvn = header.BpSvn;
    policy.acmSvn = header.AcmSvn;
    policy.nemDataSize = header.NemDataSize;
    policy.headerSize = sizeof(header);
    return true;
}

bool readIntelBootPolicy(const ByteReader & reader, const UINT64 offset, IntelBootPolicy & policy)
{
    if (!reader.read(offset, policy.header) || policy.header.Signature != INTEL_BOOT_POLICY_SIGNATURE)
        return false;
    UINT64 keySignature = offset;
    if (isVersion1(policy)) {
        if (!readHeaderV1(reader, offset, policy) || !readElementsV1(reader, offset, policy))
            return false;
        keySignature += policy.signedSize + sizeof(INTEL_BOOT_POLICY_V1_ELEMENT_HEADER);
    }
    else {
        if (!readHeaderV2(reader, offset, policy) || !readElementsV2(reader, offset, policy))
            return false;
        keySignature += policy.signedSize;
    }
    if (!readIntelKeySignature(reader, keySignature, policy.keySignature))
        return false;
    policy.size = (UINT32)(policy.keySignature.end - offset);
    policy.elements.back().size = policy.size - policy.elements.back().offset;
    return true;
}

static bool readIbbElementV1(const ByteReader & reader, IbbElement & ibb)
{
    INTEL_BOOT_POLICY_V1_IBBS ibbs;
    if (!reader.read(0, ibbs))
        return false;
    const char* const postIbbHash = reinterpret_cast<const char*>(ibbs.PostIbbHashData);
    const char* const ibbHash = reinterpret_cast<const char*>(ibbs.IbbHashData);
    const UINT16 room = INTEL_BOOT_POLICY_V1_HASH_SIZE;
    const UINT16 postIbbSize = ibbs.PostIbbHash.HashSize;
    const UINT16 ibbSize = ibbs.IbbHash.HashSize;
    ibb.settings = ibbs.Settings;
    ibb.entryPoint = ibbs.EntryPoint;
    ibb.postIbbHash.algorithm = ibbs.PostIbbHash.HashAlgorithm;
    ibb.postIbbHash.hash = UByteArray(postIbbHash, std::min(room, postIbbSize));
    const PolicyHash hash = { ibbs.IbbHash.HashAlgorithm, UByteArray(ibbHash, std::min(room, ibbSize)) };
    ibb.hashes.push_back(hash);
    return reader.readArray(sizeof(ibbs), ibbs.SegmentCount, ibb.segments);
}

static bool readIbbElementV2(const ByteReader & reader, IbbElement & ibb)
{
    INTEL_BOOT_POLICY_V2_IBBS ibbs;
    INTEL_BOOT_POLICY_V2_IBB_HASHES hashes;
    UINT64 offset = 0;
    if (!readNext(reader, offset, ibbs)
        || !readNextHash(reader, offset, ibb.postIbbHash)
        || !readNext(reader, offset, hashes))
        return false;
    ibb.setNumber = ibbs.SetNumber;
    ibb.pbetValue = ibbs.PbetValue;
    ibb.settings = ibbs.Settings;
    ibb.entryPoint = hashes.EntryPoint;
    ibb.hashesSize = hashes.HashesSize;
    for (UINT16 i = 0; i < hashes.HashCount; i++) {
        PolicyHash hash;
        if (!readNextHash(reader, offset, hash))
            return false;
        ibb.hashes.push_back(hash);
    }
    INTEL_BOOT_POLICY_V2_IBB_SEGMENTS segments;
    return readNextHash(reader, offset, ibb.obbHash)
        && readNext(reader, offset, segments)
        && reader.readArray(offset, segments.SegmentCount, ibb.segments);
}

static bool readPmdaEntry(const ByteReader & reader, UINT64 & offset, const UINT32 version, PmdaEntry & entry)
{
    entry.version = 0;
    if (version == INTEL_BOOT_POLICY_PMDA_V3) {
        INTEL_BOOT_POLICY_PMDA_ENTRY_V3 tagged;
        if (!readNext(reader, offset, tagged))
            return false;
        entry.tag = uFromLatin1(reinterpret_cast<const char*>(tagged.Tag), sizeof(tagged.Tag));
        entry.version = tagged.Version;
        entry.address = tagged.Address;
        entry.size = tagged.Size;
        return readNextHash(reader, offset, entry.hash);
    }
    INTEL_BOOT_POLICY_PMDA_ENTRY range;
    if (!readNext(reader, offset, range))
        return false;
    entry.address = range.Address;
    entry.size = range.Size;
    if (version == INTEL_BOOT_POLICY_PMDA_V2)
        return readNextHash(reader, offset, entry.hash);
    UINT8 hash[INTEL_BOOT_POLICY_V1_HASH_SIZE];
    if (!readNext(reader, offset, hash))
        return false;
    entry.hash.algorithm = TCG_HASH_ALGORITHM_ID_SHA256;
    entry.hash.hash = UByteArray(reinterpret_cast<const char*>(hash), sizeof(hash));
    return true;
}

static bool readPmdaElement(const ByteReader & reader, const bool inVersion1, PmdaElement & pmda)
{
    UINT64 offset = sizeof(INTEL_BOOT_POLICY_V2_ELEMENT_HEADER) + sizeof(UINT16);
    UINT32 firstVersion = INTEL_BOOT_POLICY_PMDA_V2;
    if (inVersion1) {
        offset = sizeof(INTEL_BOOT_POLICY_V1_ELEMENT_HEADER);
        firstVersion = INTEL_BOOT_POLICY_PMDA_V1;
    }
    if (!readNext(reader, offset, pmda.header))
        return false;
    const UINT32 version = pmda.header.Version;
    if (version < firstVersion || version > firstVersion + 1)
        return false;
    for (UINT32 i = 0; i < pmda.header.EntryCount; i++) {
        PmdaEntry entry;
        if (!readPmdaEntry(reader, offset, version, entry))
            return false;
        pmda.entries.push_back(entry);
    }
    // In version 1 they are all that is in the element
    return !inVersion1 || offset == reader.size();
}

// The data can end in front of the last hash, which then isn't there
static void readBsisRange(const UByteArray & data, PcdElement & pcd)
{
    const ByteReader reader(data);
    UINT64 offset = INTEL_BOOT_POLICY_BSIS_FIXED_SIZE;
    if (!readNext(reader, offset, pcd.range))
        return;
    PolicyHash hash;
    while (pcd.hashes.size() < INTEL_BOOT_POLICY_BSIS_MAX_HASHES && readNextHash(reader, offset, hash))
        pcd.hashes.push_back(hash);
}

// Older versions have a part whose header tells no size, and what follows it isn't known
static PcdElement readPcdElement(const UByteArray & data)
{
    const ByteReader reader(data);
    const std::string mark = "__"; // In front of the name of a part and behind it
    const size_t nameSize = sizeof(UINT64) - 2 * mark.size();
    PcdElement pcd = { };
    UINT64 offset = sizeof(INTEL_BOOT_POLICY_V2_ELEMENT_HEADER) + sizeof(UINT32);
    INTEL_BOOT_POLICY_PCD_PART_HEADER header;
    while (readNext(reader, offset, header)) {
        const std::string signature(reinterpret_cast<const char*>(&header.Signature), sizeof(header.Signature));
        const std::string name = signature.substr(mark.size(), nameSize);
        if (signature != mark + name + mark)
            break;
        pcd.parts.push_back(visibleAsciiOrHex(reinterpret_cast<const UINT8*>(name.data()), (UINT32)nameSize));
        const bool isBsis = header.Signature == INTEL_BOOT_POLICY_BSIS_SIGNATURE
            && header.Version == INTEL_BOOT_POLICY_BSIS_VERSION;
        if (isBsis && pcd.hashes.empty())
            readBsisRange(data.mid((int)offset, header.DataSize), pcd);
        offset += header.DataSize;
    }
    return pcd;
}

// Reads what is in the elements of the policy, which starts the data
static bool readContents(const UByteArray & data, const IntelBootPolicy & policy,
                         std::vector<ElementContents> & contents)
{
    const bool inVersion1 = isVersion1(policy);
    contents.resize(policy.elements.size());
    for (size_t i = 0; i < policy.elements.size(); i++) {
        const IntelBootPolicyElement & element = policy.elements[i];
        const UByteArray elementData = data.mid((int)element.offset, (int)element.size);
        const ByteReader reader(elementData);
        bool isRead = true;
        if (element.signature == INTEL_BOOT_POLICY_PMDA_SIGNATURE)
            isRead = readPmdaElement(reader, inVersion1, contents[i].pmda);
        else if (element.signature == INTEL_BOOT_POLICY_IBBS_SIGNATURE && inVersion1)
            isRead = readIbbElementV1(reader, contents[i].ibb);
        else if (element.signature == INTEL_BOOT_POLICY_IBBS_SIGNATURE)
            isRead = readIbbElementV2(reader, contents[i].ibb);
        else if (element.signature == INTEL_BOOT_POLICY_PCDS_SIGNATURE)
            contents[i].pcd = readPcdElement(elementData);
        if (!isRead)
            return false;
    }
    return true;
}

UINT32 intelBootPolicySize(RawAreaSearch & search, const UINT32 offset)
{
    IntelBootPolicy policy;
    if (!readIntelBootPolicy(search.reader, offset, policy) || isBodyOfRawFile(search.reader, offset, policy.size))
        return 0;
    return policy.size;
}

static const char* elementName(const UINT64 signature)
{
    switch (signature) {
        case INTEL_BOOT_POLICY_IBBS_SIGNATURE: return "IBB element";
        case INTEL_BOOT_POLICY_TXTS_SIGNATURE: return "TXT element";
        case INTEL_BOOT_POLICY_PCDS_SIGNATURE: return "Platform configuration data element";
        case INTEL_BOOT_POLICY_PFRS_SIGNATURE: return "PFR element";
        case INTEL_BOOT_POLICY_PMDA_SIGNATURE: return "Platform manufacturer data element";
        case INTEL_BOOT_POLICY_PMSG_SIGNATURE: return "Key signature";
    }
    return "Unknown element";
}

static void addPcdLines(ItemInfo & info, const PcdElement & pcd)
{
    info.names("Parts", pcd.parts);
    if (!pcd.hashes.empty())
        info.text("Hashed range", usprintf("%08Xh, %Xh bytes", pcd.range.Address, pcd.range.Size));
}

// The name of a value in the flags of a TXT element, or its number
static UString txtValueName(const std::vector<const char*> & names, const char* const field, const UINT32 value)
{
    if (value < names.size())
        return UString(names[value]);
    return usprintf("%s %Xh", field, value);
}

static std::vector<UString> txtFlagNames(const UINT32 flags)
{
    const UINT32 profile = flags & INTEL_BOOT_POLICY_TXTS_PROFILE_MASK;
    const UINT32 clearing = (flags >> INTEL_BOOT_POLICY_TXTS_CLEARING_SHIFT) & INTEL_BOOT_POLICY_TXTS_FIELD_MASK;
    const UINT32 backup = (flags >> INTEL_BOOT_POLICY_TXTS_BACKUP_SHIFT) & INTEL_BOOT_POLICY_TXTS_FIELD_MASK;
    std::vector<UString> names;
    names.push_back(txtValueName({ "profile A", "profile B", "profile C" }, "profile", profile));
    if (clearing != 0)
        names.push_back(
            txtValueName({ "", "BIOS clears memory", "startup ACM clears memory" }, "memory clearing", clearing));
    if (backup != 0)
        names.push_back(
            txtValueName({ "", "memory power-down as backup action", "Boot Guard shutdown as backup action" },
                         "backup action", backup));
    if (flags & INTEL_BOOT_POLICY_TXTS_PCRS_UNEXTENDED)
        names.push_back(UString("static PCRs not extended by startup ACM"));
    if (flags & INTEL_BOOT_POLICY_TXTS_AUX_DELETED)
        names.push_back(UString("reset deletes AUX index"));
    const UINT32 unknown = flags & ~(UINT32)INTEL_BOOT_POLICY_TXTS_KNOWN_FLAGS;
    if (unknown != 0)
        names.push_back(usprintf("unknown %Xh", unknown));
    return names;
}

// Adds nothing when the hashes and segments don't take exactly the rest of the element
static void addTxtLines(ItemInfo & info, const ByteReader & reader)
{
    UINT64 offset = 0;
    INTEL_BOOT_POLICY_V2_TXTS txt;
    if (!readNext(reader, offset, txt))
        return;
    const UINT64 hashesStart = offset;
    std::vector<PolicyHash> hashes;
    for (UINT32 i = 0; i < txt.HashCount; i++) {
        PolicyHash hash;
        if (!readNextHash(reader, offset, hash))
            return;
        hashes.push_back(hash);
    }
    const UINT64 hashesSize = offset - hashesStart + sizeof(txt.HashesSize) + sizeof(txt.HashCount);
    INTEL_BOOT_POLICY_V2_IBB_SEGMENTS counted;
    std::vector<INTEL_BOOT_POLICY_IBB_SEGMENT> segments;
    if (txt.HashesSize != hashesSize
        || !readNext(reader, offset, counted)
        || !reader.readArray(offset, counted.SegmentCount, segments)
        || offset + segments.size() * sizeof(INTEL_BOOT_POLICY_IBB_SEGMENT) != reader.size())
        return;

    info.hex("Set number", txt.SetNumber, 2);
    info.hex("Minimum SINIT SVN", txt.MinSinitSvn, 2);
    info.names("Flags", txt.Flags, txtFlagNames(txt.Flags), 8);
    info.text("Power-down interval",
              usprintf("%u s", (UINT32)txt.PowerDownInterval * INTEL_BOOT_POLICY_TXTS_INTERVAL_UNIT));
    info.text("PTT CMOS offsets", usprintf("%02Xh, %02Xh", txt.PttCmosOffsets[0], txt.PttCmosOffsets[1]));
    info.hex("ACPI base offset", txt.AcpiBaseOffset);
    info.hex("Power management base", txt.PowerManagementBase, 8);
    info.number("Hash count", hashes.size());
    for (size_t i = 0; i < hashes.size(); i++) {
        const std::string label = uToUtf8(hashTypeToUString(hashes[i].algorithm)) + " hash";
        info.text(label.c_str(), hexBytes(byteString(hashes[i].hash)));
    }
    info.number("Segment count", segments.size());
    for (const INTEL_BOOT_POLICY_IBB_SEGMENT & segment : segments)
        info.text("Segment flags",
                  usprintf("%04Xh, address: %08Xh, size: %Xh", segment.Flags, segment.Address, segment.Size));
}

// The main fields of an element
static UString elementInfo(const UByteArray & data, const IntelBootPolicyElement & element,
                           const IntelBootPolicy & policy)
{
    const ByteReader reader(data);
    ItemInfo info;
    const LE_UINT64 signature = element.signature;
    info.text("Structure ID", visibleAsciiOrHex(reinterpret_cast<const UINT8*>(&signature), sizeof(signature)));
    info.hex("Version", element.version, 2);
    if (element.signature == INTEL_BOOT_POLICY_PMSG_SIGNATURE) {
        const IntelKeySignature & keySignature = policy.keySignature;
        const bool isEcc = keySignature.keyHeader.KeyAlgorithm == INTEL_BOOT_GUARD_KEY_ALGORITHM_ECC;
        const char* const algorithm = isEcc ? "ECC" : "RSA";
        info.text("Key algorithm", UString(algorithm));
        info.text("Key size", usprintf("%u bits", keySignature.keyHeader.KeySize));
        info.hex("Signature scheme", keySignature.signatureHeader.Scheme, 4);
        info.text("Hash algorithm", hashTypeToUString(keySignature.signatureHeader.HashAlgorithm));
    }
    else if (element.signature == INTEL_BOOT_POLICY_IBBS_SIGNATURE && isVersion1(policy)) {
        INTEL_BOOT_POLICY_V1_IBBS ibbs;
        if (reader.read(0, ibbs)) {
            info.hex("Flags", ibbs.Settings.Flags, 8);
            info.number("IBB segment count", ibbs.SegmentCount);
        }
    }
    else if (element.signature == INTEL_BOOT_POLICY_IBBS_SIGNATURE) {
        INTEL_BOOT_POLICY_V2_IBBS ibbs;
        if (reader.read(0, ibbs)) {
            info.hex("Set number", ibbs.SetNumber, 2);
            info.hex("Flags", ibbs.Settings.Flags, 8);
        }
    }
    else if (element.signature == INTEL_BOOT_POLICY_PCDS_SIGNATURE) {
        addPcdLines(info, readPcdElement(data));
    }
    else if (element.signature == INTEL_BOOT_POLICY_TXTS_SIGNATURE && !isVersion1(policy)) {
        addTxtLines(info, reader);
    }
    return info.lines();
}

static void addVersions(ItemInfo & info, const IntelBootPolicy & policy)
{
    info.hex("BPM revision", policy.revision, 2);
    info.hex("BP SVN", policy.bpSvn, 2);
    info.hex("ACM SVN", policy.acmSvn, 2);
    info.hex("NEM data size", policy.nemDataSize, 4);
}

USTATUS parseIntelBootPolicy(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent)
{
    IntelBootPolicy policy;
    if (!readIntelBootPolicy(ByteReader(data), 0, policy))
        return U_INVALID_BOOT_GUARD_BOOT_POLICY;
    ItemInfo info;
    info.hex("Version", policy.header.Version, 2);
    addVersions(info, policy);
    TreeModel* model = context.model;
    const UModelIndex index = model->addItem(
        localOffset, Types::BootGuardBootPolicy, 0, UString("Boot Guard boot policy"), UString(), info.lines(),
        data.left((int)policy.headerSize), data.mid((int)policy.headerSize), UByteArray(), parent);
    for (size_t i = 0; i < policy.elements.size(); i++) {
        const IntelBootPolicyElement & element = policy.elements[i];
        const UByteArray body = data.mid((int)element.offset, (int)element.size);
        model->addItem(element.offset, Types::BootPolicyElement, 0, UString(elementName(element.signature)),
                       UString(), elementInfo(body, element, policy), UByteArray(), body, UByteArray(), index);
    }
    return U_SUCCESS;
}

static UString hashText(const PolicyHash & hash)
{
    return hexBytes(byteString(hash.hash));
}

// An empty hash, as policies with the NULL algorithm hold, or one of FFh or 00h bytes verifies nothing
static bool isHash(const PolicyHash & hash)
{
    return !hash.hash.isEmpty() && getPaddingType(hash.hash) == Subtypes::DataPadding;
}

// Some policies store the hash of no data as the one of the part behind the IBB, which no range of the image can
// match: they protect no such range
static bool isHashOfNoData(const PolicyHash & hash)
{
    return !hash.hash.isEmpty() && hash.hash == hashOf(hash.algorithm, UByteArray());
}

// Some policies store the SM3 hash of four zero bytes, next to hashes of other algorithms that match the IBB: a
// placeholder, which the other hashes overrule
static bool isSm3Placeholder(const PolicyHash & hash)
{
    return hash.algorithm == TCG_HASH_ALGORITHM_ID_SM3
        && hash.hash == hashOf(hash.algorithm, UByteArray(sizeof(UINT32), '\0'));
}

// Whether a range of the policy is one of the flash
static bool isRange(const UINT32 address, const UINT32 size)
{
    return address != INTEL_BOOT_POLICY_NOT_SET && size != 0 && size != INTEL_BOOT_POLICY_NOT_SET;
}

static UString settingsText(const IbbElement & ibb, const bool inVersion1)
{
    const INTEL_BOOT_POLICY_IBB_SETTINGS & settings = ibb.settings;
    ItemInfo info;
    if (!inVersion1) {
        info.hex("Set number", ibb.setNumber, 2);
        info.hex("PBET value", ibb.pbetValue, 2);
    }
    info.hex("Flags", settings.Flags, 8);
    info.hex("MCH BAR", settings.MchBar, 16);
    info.hex("VT-d BAR", settings.VtdBar, 16);
    info.hex("DMA protection base 0", settings.DmaProtectionBase0, 8);
    info.hex("DMA protection limit 0", settings.DmaProtectionLimit0, 8);
    info.hex("DMA protection base 1", settings.DmaProtectionBase1, 16);
    info.hex("DMA protection limit 1", settings.DmaProtectionLimit1, 16);
    info.hex("IBB entry point", ibb.entryPoint, 8);
    if (!inVersion1) {
        info.hex("IBB hashes size", ibb.hashesSize, 2);
        info.hex("IBB hash count", ibb.hashes.size(), 2);
    }
    info.hex("IBB segment count", ibb.segments.size(), 2);
    return info.toString();
}

static UString hashesText(const IbbElement & ibb)
{
    if (ibb.hashes.empty())
        return UString("IBB hashes: N/A\n");
    UString text("IBB hashes:\n");
    for (size_t i = 0; i < ibb.hashes.size(); i++) {
        const PolicyHash & hash = ibb.hashes[i];
        text += hashTypeToUString(hash.algorithm) + UString(": ") + hashText(hash);
        if (isSm3Placeholder(hash))
            text += UString(", a placeholder, not verified");
        text += UString("\n");
    }
    return text;
}

static UString segmentsText(const IbbElement & ibb)
{
    if (ibb.segments.empty())
        return UString("IBB segments: N/A\n");
    UString text("IBB segments:\n");
    for (size_t i = 0; i < ibb.segments.size(); i++) {
        const INTEL_BOOT_POLICY_IBB_SEGMENT & segment = ibb.segments[i];
        text +=
            usprintf("Flags: %04Xh, Address: %08Xh, Size: %08Xh\n", segment.Flags, segment.Address, segment.Size);
    }
    return text;
}

static UString hashLine(const char* label, const PolicyHash & hash, const char* remark = "")
{
    return UString(label)
        + UString(" (")
        + hashTypeToUString(hash.algorithm)
        + UString("): ")
        + hashText(hash)
        + UString(remark)
        + UString("\n");
}

static UString ibbText(const IbbElement & ibb, const bool inVersion1)
{
    UString text = settingsText(ibb, inVersion1);
    if (ibb.postIbbHash.hash.isEmpty())
        text += UString("Post-IBB hash: N/A\n");
    else if (isHashOfNoData(ibb.postIbbHash))
        text += hashLine("Post-IBB hash", ibb.postIbbHash, ", the hash of no data, no post-IBB range");
    else
        text += hashLine("Post-IBB hash", ibb.postIbbHash);
    if (inVersion1)
        return text + hashLine("IBB hash", ibb.hashes[0]) + segmentsText(ibb);
    return text + hashLine("OBB hash", ibb.obbHash) + hashesText(ibb) + segmentsText(ibb);
}

static PROTECTED_RANGE rangeOfPolicy(const UINT8 type, const UModelIndex & item, const PolicyHash & hash)
{
    PROTECTED_RANGE range = { };
    range.Type = type;
    range.Source = item;
    range.AlgorithmId = hash.algorithm;
    range.Hash = hash.hash;
    return range;
}

// The hashes are compared with the ranges they cover once the addresses are known
static void keepIbbHashes(ParserContext & context, const UModelIndex & item, const IbbElement & ibb)
{
    const PolicyHash & postIbb = ibb.postIbbHash;
    if (isHash(postIbb) && !isHashOfNoData(postIbb))
        context.protectedRanges.push_back(rangeOfPolicy(PROTECTED_RANGE_INTEL_BOOT_GUARD_POST_IBB, item, postIbb));
    if (isHash(ibb.obbHash)) {
        context.protectedRanges.push_back(rangeOfPolicy(PROTECTED_RANGE_INTEL_BOOT_GUARD_OBB, item, ibb.obbHash));
        // The policy names no OBB range, and a guessed one would free or block the wrong bytes
        context.addUnplacedHash(item, IntegrityMechanisms::BootGuardObb, ibb.obbHash.algorithm,
                                IntegrityResults::NotVerified);
    }
    for (size_t i = 0; i < ibb.hashes.size(); i++) {
        if (isSm3Placeholder(ibb.hashes[i]))
            continue;
        PROTECTED_RANGE hash = rangeOfPolicy(0, UModelIndex(), ibb.hashes[i]);
        hash.IbbSet = ibb.setNumber;
        context.ibbHashes.push_back(hash);
    }
}

static bool isHashedSegment(const INTEL_BOOT_POLICY_IBB_SEGMENT & segment)
{
    return segment.Flags == INTEL_BOOT_POLICY_IBB_SEGMENT_HASHED && isRange(segment.Address, segment.Size);
}

static void keepIbbSegments(ParserContext & context, const UModelIndex & item, const IbbElement & ibb)
{
    const PolicyHash noHash = { TCG_HASH_ALGORITHM_ID_SHA256, UByteArray() };
    for (size_t i = 0; i < ibb.segments.size(); i++) {
        const INTEL_BOOT_POLICY_IBB_SEGMENT & segment = ibb.segments[i];
        if (!isHashedSegment(segment))
            continue;
        PROTECTED_RANGE range = rangeOfPolicy(PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB, item, noHash);
        range.Offset = segment.Address;
        range.Size = segment.Size;
        range.IbbSet = ibb.setNumber;
        context.protectedRanges.push_back(range);
    }
}

static void keepIbbRanges(ParserContext & context, const UModelIndex & item, const IbbElement & ibb)
{
    keepIbbHashes(context, item, ibb);
    keepIbbSegments(context, item, ibb);
}

static UString pmdaText(const PmdaElement & pmda)
{
    ItemInfo info;
    info.hex("Total size", pmda.header.TotalSize, 4);
    info.hex("Version", pmda.header.Version, 8);
    info.hex("Entry count", pmda.header.EntryCount, 8);
    if (pmda.entries.empty())
        return info.toString() + UString("PMDA entries: N/A\n");
    UString text = info.toString() + UString("PMDA entries:\n");
    for (size_t i = 0; i < pmda.entries.size(); i++) {
        const PmdaEntry & entry = pmda.entries[i];
        if (pmda.header.Version == INTEL_BOOT_POLICY_PMDA_V3)
            text += UString("Entry ID: '") + entry.tag + usprintf("', Version: %04Xh, ", entry.version);
        text += usprintf("Address: %08Xh, Size: %08Xh\n", entry.address, entry.size);
        text += hashTypeToUString(entry.hash.algorithm) + UString(": ") + hashText(entry.hash) + UString("\n");
    }
    return text;
}

static void keepPmdaRanges(ParserContext & context, const UModelIndex & item, const PmdaElement & pmda,
                           std::vector<IntelPmdaRange> & pmdaRanges)
{
    for (size_t i = 0; i < pmda.entries.size(); i++) {
        const PmdaEntry & entry = pmda.entries[i];
        if (pmda.header.Version == INTEL_BOOT_POLICY_PMDA_V3) {
            const IntelPmdaRange tagged = { entry.address, entry.size, entry.tag };
            pmdaRanges.push_back(tagged);
        }
        if (!isRange(entry.address, entry.size))
            continue;
        PROTECTED_RANGE range = rangeOfPolicy(PROTECTED_RANGE_VENDOR_HASH_MICROSOFT_PMDA, item, entry.hash);
        range.Offset = entry.address;
        range.Size = entry.size;
        context.protectedRanges.push_back(range);
    }
}

static UString pcdText(const PcdElement & pcd)
{
    ItemInfo info;
    addPcdLines(info, pcd);
    UString text = info.toString();
    for (size_t i = 0; i < pcd.hashes.size(); i++)
        text += hashTypeToUString(pcd.hashes[i].algorithm) + UString(": ") + hashText(pcd.hashes[i]) + "\n";
    return text;
}

static void keepPcdRange(ParserContext & context, const UModelIndex & item, const PcdElement & pcd)
{
    if (!isRange(pcd.range.Address, pcd.range.Size))
        return;
    for (size_t i = 0; i < pcd.hashes.size(); i++) {
        if (!isHash(pcd.hashes[i]))
            continue;
        PROTECTED_RANGE range = rangeOfPolicy(PROTECTED_RANGE_INTEL_BOOT_GUARD_BSIS, item, pcd.hashes[i]);
        range.Offset = pcd.range.Address;
        range.Size = pcd.range.Size;
        context.protectedRanges.push_back(range);
    }
}

static UString policyText(const IntelBootPolicy & policy, const UINT32 base)
{
    ItemInfo info;
    info.text("Structure ID", UString("'__ACBP__'"));
    info.hex("Version", policy.header.Version, 2);
    if (!isVersion1(policy)) {
        info.hex("Header specific", policy.header.HeaderSpecific, 2);
        info.hex("Total size", policy.header.TotalSize, 4);
        info.hex("Key signature offset", policy.header.KeySignatureOffset, 4);
    }
    addVersions(info, policy);
    return usprintf("Intel Boot Guard Boot Policy Manifest found at base %Xh\n", base)
        + info.toString()
        + UString("Boot policy elements:\n");
}

static UString elementText(const IntelBootPolicyElement & element, const bool inVersion1)
{
    const LE_UINT64 signatureBytes = element.signature;
    const char* const signature = reinterpret_cast<const char*>(&signatureBytes);
    ItemInfo info;
    info.text("Structure ID", UString("'") + uFromLatin1(signature, sizeof(element.signature)) + UString("'"));
    info.hex("Version", element.version, 2);
    if (!inVersion1) {
        info.hex("Header specific", element.headerSpecific, 2);
        info.hex("Total size", element.totalSize, 4);
    }
    return info.toString();
}

static void reportMissingParts(ParserContext & context, const UModelIndex & item, const IbbElement & ibb)
{
    if (ibb.hashes.empty())
        context.msgError(BootPolicyMessages::WithoutIbbHashes, UString("Boot Policy without IBB hashes"), item);
    if (ibb.segments.empty())
        context.msgError(BootPolicyMessages::WithoutIbbSegments, UString("Boot Policy without IBB segments"),
                         item);
}

static UByteArray keyBytes(const IntelKeySignature & keySignature)
{
    return UByteArray(reinterpret_cast<const char*>(keySignature.key.data()), (int)keySignature.key.size());
}

static UString signatureText(ParserContext & context, const UByteArray & data, const IntelBootPolicy & policy,
                             const BootGuardManifest & place, BootGuardChain & chain)
{
    const BootGuardPart & part = bootGuardBootPolicy;
    const IntelKeySignature & keySignature = policy.keySignature;
    const UByteArray key = keyBytes(keySignature);
    if (place.checked)
        chain.policyKey = key;
    UString text = bootGuardKeyText(context, part, keySignature, place.item);
    if (keySignature.keyHeader.KeyAlgorithm == INTEL_BOOT_GUARD_KEY_ALGORITHM_RSA) {
        text += bootGuardKeyHashLine(part, "", TCG_HASH_ALGORITHM_ID_SHA256, key);
        text += bootGuardKeyHashLine(part, "", TCG_HASH_ALGORITHM_ID_SHA384, key);
    }
    return text + bootGuardSignatureText(context, part, keySignature, data.left((int)policy.signedSize), place);
}

USTATUS showIntelBootPolicy(ParserContext & context, const UByteArray & data, const BootGuardManifest & place,
                            BootGuardChain & chain, std::vector<IntelPmdaRange> & pmdaRanges, ItemInfo & info)
{
    IntelBootPolicy policy;
    if (!readIntelBootPolicy(ByteReader(data), place.offset, policy))
        return U_INVALID_BOOT_GUARD_BOOT_POLICY;
    const UByteArray policyData = data.mid((int)place.offset, (int)policy.size);
    std::vector<ElementContents> contents;
    if (!readContents(policyData, policy, contents))
        return U_INVALID_BOOT_GUARD_BOOT_POLICY;
    info.hex("Local offset", place.offset, 8);
    info.hex("Manifest version", policy.header.Version, 2);
    info.hex("BP SVN", policy.bpSvn, 2);
    info.hex("ACM SVN", policy.acmSvn, 2);

    const bool inVersion1 = isVersion1(policy);
    UString text = policyText(policy, context.model->base(place.item) + place.offset);
    for (size_t i = 0; i < policy.elements.size(); i++) {
        const UINT64 signature = policy.elements[i].signature;
        text += elementText(policy.elements[i], inVersion1);
        if (signature == INTEL_BOOT_POLICY_IBBS_SIGNATURE) {
            text += ibbText(contents[i].ibb, inVersion1);
            reportMissingParts(context, place.item, contents[i].ibb);
            if (place.checked)
                keepIbbRanges(context, place.item, contents[i].ibb);
        }
        else if (signature == INTEL_BOOT_POLICY_PMDA_SIGNATURE) {
            text += pmdaText(contents[i].pmda);
            if (place.checked)
                keepPmdaRanges(context, place.item, contents[i].pmda, pmdaRanges);
        }
        else if (signature == INTEL_BOOT_POLICY_PCDS_SIGNATURE) {
            text += pcdText(contents[i].pcd);
            if (place.checked)
                keepPcdRange(context, place.item, contents[i].pcd);
        }
        if (!inVersion1)
            text += UString("\n");
    }
    text += signatureText(context, policyData, policy, place, chain);
    context.securityInfo += text + UString("\n");
    return U_SUCCESS;
}

// The places in the image of the segments that are hashed, as they lie after a top swap. A segment that isn't
// whole in the image then has the size 0
static std::vector<PROTECTED_RANGE> segmentsAfterSwap(const ParserContext & context, const UModelIndex & item,
                                                      const IbbElement & ibb, const UINT32 blockSize)
{
    const UINT64 addressDiff = context.imageState.addressDiff;
    std::vector<PROTECTED_RANGE> segments;
    for (size_t i = 0; i < ibb.segments.size(); i++) {
        const INTEL_BOOT_POLICY_IBB_SEGMENT & segment = ibb.segments[i];
        if (!isHashedSegment(segment))
            continue;
        const UINT64 last = (UINT64)segment.Address + segment.Size - 1;
        const UINT64 start = swappedAddress(segment.Address, blockSize);
        const bool isWhole = swappedAddress(last, blockSize) - start == segment.Size - 1
            && start >= addressDiff
            && ByteReader(context.openedImage).fits(start - addressDiff, segment.Size);
        PROTECTED_RANGE range = { };
        range.Source = item;
        range.Offset = segment.Address;
        if (isWhole) {
            range.Offset = (UINT32)(start - addressDiff);
            range.Size = segment.Size;
        }
        segments.push_back(range);
    }
    return segments;
}

// Compares the IBB hashes with those of the bytes. Hashes of unknown algorithms only leave them not verified. Of
// several algorithms that match, the one with the lowest number is named, as for the first policy
static UINT8 compareIbbHashes(const IbbElement & ibb, const UByteArray & bytes, UINT16 & algorithm)
{
    UINT8 result = IntegrityResults::NotVerified;
    for (size_t i = 0; i < ibb.hashes.size(); i++) {
        const PolicyHash & stored = ibb.hashes[i];
        const UByteArray computed = hashOf(stored.algorithm, bytes);
        if (computed.isEmpty() || isSm3Placeholder(stored))
            continue;
        if (computed != stored.hash) {
            algorithm = stored.algorithm;
            return IntegrityResults::Invalid;
        }
        if (result != IntegrityResults::Valid || stored.algorithm < algorithm)
            algorithm = stored.algorithm;
        result = IntegrityResults::Valid;
    }
    return result;
}

static bool startsWithVolume(const ParserContext & context, const UINT32 offset)
{
    UINT32 signature = 0;
    return ByteReader(context.openedImage).read((UINT64)offset + EFI_FV_SIGNATURE_OFFSET, signature)
        && signature == EFI_FV_SIGNATURE;
}

// The policy is made for a backup of the volumes the IBB starts with. The update writes this backup, and until
// then, and in many images for good, other data is there. Such an image has no fault, it just can't start from the
// second boot block. Only a volume in that place that doesn't match is a modified backup
static void verifySecondIbb(ParserContext & context, const UModelIndex & item, const IbbElement & ibb,
                            const UINT32 blockSize)
{
    const char* const label = "IBB hash after a top swap";
    ItemInfo line;
    const std::vector<PROTECTED_RANGE> segments = segmentsAfterSwap(context, item, ibb, blockSize);
    for (size_t i = 0; i < segments.size(); i++) {
        if (segments[i].Size == 0) {
            line.phrases(
                label,
                usprintf("not verified, the segment at %08Xh isn't whole in the image", segments[i].Offset));
            context.model->addInfoLine(item, line.lines());
            return;
        }
    }
    UByteArray bytes;
    if (!joinRanges(context, segments, (UINT32)ibb.hashes.size(), bytes)) {
        line.notVerified(label, "there is too much to hash");
        context.model->addInfoLine(item, line.lines());
        return;
    }
    UINT16 algorithm = TCG_HASH_ALGORITHM_ID_NULL;
    const UINT8 result = compareIbbHashes(ibb, bytes, algorithm);
    if (segments.empty() || result == IntegrityResults::NotVerified)
        return;
    if (result == IntegrityResults::Invalid && !startsWithVolume(context, segments[0].Offset)) {
        const UINT32 address = segments[0].Offset + (UINT32)context.imageState.addressDiff;
        line.phrases(label, usprintf("not verified, no backup at %08Xh", address));
        context.model->addInfoLine(item, line.lines());
        return;
    }

    const bool matches = result == IntegrityResults::Valid;
    line.result(label, matches);
    context.model->addInfoLine(item, line.lines());
    if (!matches) {
        context.msgWarning(
            ProtectedRangeMessages::SecondIbbHashInvalid,
            UString("Boot Guard IBB hash of the second boot block mismatch, opened image may refuse "
                    "to boot after a top swap"),
            item);
    }
    context.integrityGroups++;
    for (size_t i = 0; i < segments.size(); i++) {
        context.addIntegrity(item, IntegrityMechanisms::BootGuardIbb, algorithm, result, context.integrityGroups,
                             segments[i].Offset, segments[i].Size);
    }
}

bool verifySecondBootPolicy(ParserContext & context, const UModelIndex & item, const UINT32 offset,
                            const UINT32 blockSize, BootGuardChain & chain)
{
    const UByteArray data = context.model->full(item);
    IntelBootPolicy policy;
    if (!readIntelBootPolicy(ByteReader(data), offset, policy))
        return false;
    const UByteArray policyData = data.mid((int)offset, (int)policy.size);
    std::vector<ElementContents> contents;
    if (!readContents(policyData, policy, contents))
        return false;
    const bool wasVerified = isBootGuardSignatureVerified(context.model, bootGuardBootPolicy, item);
    if (!wasVerified) {
        chain.policyKey = keyBytes(policy.keySignature);
        const BootGuardManifest place = { item, offset, true };
        (void)bootGuardSignatureText(context, bootGuardBootPolicy, policy.keySignature,
                                     policyData.left((int)policy.signedSize), place);
    }
    for (size_t i = 0; i < policy.elements.size(); i++) {
        if (policy.elements[i].signature == INTEL_BOOT_POLICY_IBBS_SIGNATURE)
            verifySecondIbb(context, item, contents[i].ibb, blockSize);
    }
    return !wasVerified;
}
