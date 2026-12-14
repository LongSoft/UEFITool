/* vendordata.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of vendor data blocks, which FfsParser calls for what the raw area search finds.
 */

#include "vendordata.h"

#include <algorithm>
#include <set>
#include <string>

#include "bytereader.h"
#include "crypto/ecdsa.h"
#include "crypto/rsa.h"
#include "crypto/sha2.h"
#include "ffsparser.h"
#include "intel_fit.h"
#include "iteminfo.h"
#include "messagenumbers.h"
#include "peimage.h"
#include "types.h"
#include "utility.h"

// clang-format off
const UINT8 dellPublicKey[DELL_PUBLIC_KEY_SIZE] = {
    0xC0, 0xFA, 0x73, 0xD1, 0x34, 0xD9, 0x5C, 0xE2, 0x97, 0x37, 0x6E, 0x4E, 0x4A, 0x45, 0x85, 0x0F,
    0x9B, 0xE5, 0xAF, 0x8D, 0xE0, 0x7E, 0xB9, 0x4F, 0x92, 0x3E, 0xE4, 0xDE, 0x0B, 0x0E, 0xED, 0x72,
    0xB4, 0x14, 0x2D, 0x4F, 0x59, 0xF2, 0x52, 0x6B, 0x2D, 0xBD, 0x4C, 0x2C, 0xA2, 0xFF, 0xB7, 0x95,
    0xD0, 0x39, 0x6A, 0xAB, 0x04, 0xD6, 0x31, 0x5E, 0x22, 0x1C, 0xF4, 0xD2, 0x96, 0x7A, 0x65, 0xF1,
};
// clang-format on

bool isDellSignatureValid(const UByteArray & data, const UINT8* key)
{
    if (data.size() <= DELL_SIGNATURE_SIZE)
        return false;
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(data.constData() + DELL_SIGNATURE_SIZE, (size_t)data.size() - DELL_SIGNATURE_SIZE, hash);
    return ecdsa_check_signature(ECDSA_P256_SIZE, key, reinterpret_cast<const UINT8*>(data.constData()), hash,
                                 sizeof(hash))
        == ECDSA_SIGNATURE_VALID;
}

static UINT32 dellHashTableSize(const ByteReader & reader, const UINT32 offset)
{
    DELL_HASH_TABLE_HEADER header;
    if (!reader.read((UINT64)offset + DELL_SIGNATURE_SIZE, header)
        || header.Signature2 != DELL_HASH_TABLE_SIGNATURE2
        || header.HeaderSize != DELL_HASH_TABLE_HEADER_SIZE
        || header.EccOffset < header.HeaderSize
        || header.EccOffset > DELL_PAGE_SIZE
        || header.Size < DELL_PAGE_SIZE
        || header.Size % DELL_PAGE_SIZE != 0
        || !reader.fits((UINT64)offset + DELL_SIGNATURE_SIZE, header.Size))
        return 0;
    return DELL_SIGNATURE_SIZE + header.Size;
}

static UINT32 dellEmptyHashTableSize(const ByteReader & reader, const UINT32 offset)
{
    DELL_HASH_TABLE_HEADER header;
    return reader.read(offset, header)
            && header.Signature2 == DELL_HASH_TABLE_SIGNATURE2
            && header.HeaderSize == DELL_HASH_TABLE_HEADER_SIZE
            && header.Size == sizeof(header)
        ? header.Size
        : 0;
}

static bool isDellBiosRange(const DELL_HASH_RECORD & record)
{
    for (size_t i = 0; i < 4; i++) {
        if (record.MeVersion[i] != 0xFFFF)
            return false;
    }
    return true;
}

// How much of a range is hashed, from its start, or 0 when that isn't known. Only a range of one page is ever
// hashed in part, as the header and the partition table of the ME region are
static UINT32 dellHashedSize(const DELL_HASH_RECORD & record)
{
    const UINT32 lastPageSize = 0x100000 - (record.LastPage >> 12);
    if ((record.LastPage & 0xFFF) != 0 || lastPageSize > DELL_PAGE_SIZE)
        return 0;
    if (lastPageSize == DELL_PAGE_SIZE)
        return record.PageCount * DELL_PAGE_SIZE;
    return record.PageCount == 1 ? lastPageSize : 0;
}

// The records of a table in the bytes of its item
static std::vector<DELL_HASH_RECORD> dellHashRecords(const ByteReader & reader)
{
    std::vector<DELL_HASH_RECORD> records;
    DELL_HASH_TABLE_HEADER header;
    if (!reader.read(DELL_SIGNATURE_SIZE, header))
        return records;
    DELL_HASH_RECORD record;
    for (UINT64 offset = header.HeaderSize; offset + sizeof(record) <= header.EccOffset;
         offset += sizeof(record)) {
        if (!reader.read(DELL_SIGNATURE_SIZE + offset, record)
            || record.PageCount == 0
            || record.PageCount > 0xFFFFFFFFUL / DELL_PAGE_SIZE)
            break;
        records.push_back(record);
    }
    return records;
}

static void describeDellHashTable(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    const ByteReader reader(data);
    DELL_HASH_TABLE_HEADER header;
    (void)reader.read(DELL_SIGNATURE_SIZE, header);
    item.type = Types::DirectoryTable;
    item.subtype = Subtypes::DellHashTable;
    item.name = UString("Dell hash table");
    item.headerSize = DELL_SIGNATURE_SIZE + header.HeaderSize;
    item.check = DellHashCheck;
    const std::vector<DELL_HASH_RECORD> records = dellHashRecords(reader);
    item.info = usprintf("Version: %u\nRange count: %u\n", header.Version, (UINT32)records.size());
    UINT32 pageCount = 0;
    for (size_t i = 0; i < records.size(); i++) {
        const DELL_HASH_RECORD & record = records[i];
        const UINT32 size = record.PageCount * DELL_PAGE_SIZE;
        pageCount += record.PageCount;
        VENDOR_DATA_ENTRY entry;
        entry.offset = item.headerSize + (UINT32)(i * sizeof(record));
        entry.size = sizeof(record);
        entry.name = UString("Flash range");
        entry.info = usprintf("Range offset: %Xh\nRange size: %Xh (%u)\n", record.FlashOffset, size, size);
        const UINT32 hashedSize = dellHashedSize(record);
        if (hashedSize != 0 && hashedSize != size)
            entry.info += usprintf("Hashed size: %Xh (%u)\n", hashedSize, hashedSize);
        if (!isDellBiosRange(record))
            entry.info += usprintf("ME version: %u.%u.%u.%u\n", record.MeVersion[0], record.MeVersion[1],
                                   record.MeVersion[2], record.MeVersion[3]);
        entry.info += UString("SHA-256 hash: ")
            + hexBytes(std::string(reinterpret_cast<const char*>(record.Hash), sizeof(record.Hash)))
            + UString("\n");
        entry.dataSubtype = 0;
        item.entries.push_back(entry);
    }
    if (header.EccOffset < header.Size) {
        const UString info = usprintf("Page count: %u\nEntry size: %Xh (%u)\n", pageCount,
                                      (UINT32)sizeof(DELL_PAGE_ECC), (UINT32)sizeof(DELL_PAGE_ECC));
        const VENDOR_DATA_ENTRY ecc = { DELL_SIGNATURE_SIZE + header.EccOffset, header.Size - header.EccOffset,
                                        UString("Dell page ECC table"), info, Subtypes::DellVendorData };
        item.entries.push_back(ecc);
    }
}

static void describeDellEmptyHashTable(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    DELL_HASH_TABLE_HEADER header;
    (void)ByteReader(data).read(0, header);
    item.type = Types::DirectoryTable;
    item.subtype = Subtypes::DellHashTable;
    item.name = UString("Dell hash table");
    item.headerSize = sizeof(header);
    item.info = usprintf("Version: %u\nRange count: 0\n", header.Version);
}

static UINT32 dellSistSize(const ByteReader & reader, const UINT32 offset)
{
    DELL_SIST_HEADER header;
    const UINT64 start = (UINT64)offset + DELL_SIGNATURE_SIZE;
    if (!reader.read(start, header) || header.Size < sizeof(header))
        return 0;
    const UINT64 size = ((UINT64)header.Size + DELL_PAGE_SIZE - 1) / DELL_PAGE_SIZE * DELL_PAGE_SIZE;
    if (!reader.fits(start, size) || !isFilledWith(reader, start + header.Size, (UINT32)(size - header.Size), 0))
        return 0;
    return DELL_SIGNATURE_SIZE + (UINT32)size;
}

static void describeDellSist(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    DELL_SIST_HEADER header;
    (void)ByteReader(data).read(DELL_SIGNATURE_SIZE, header);
    item.type = Types::VendorData;
    item.subtype = Subtypes::DellVendorData;
    item.name = UString("Dell SIST block");
    item.headerSize = DELL_SIGNATURE_SIZE + sizeof(header);
    item.info = usprintf("Version: %u\nData size: %Xh (%u)\n", header.Version, header.Size, header.Size);
    if (header.Version == DELL_SIST_VERSION_1)
        item.check = DellSistCheck;
    else
        item.info += UString("Signature: not verified, how version 2 is signed isn't known\n");
}

static UINT32 dellRecordTableSize(const ByteReader & reader, const UINT32 offset)
{
    DELL_RECORD_TABLE_HEADER header;
    if (!reader.read(offset, header)
        || memcmp(&header.VolumeGuid, DELL_HASH_TABLE_VOLUME_GUID.constData(), sizeof(EFI_GUID)) != 0
        || header.RecordCount == 0
        || header.RecordsSize != header.RecordCount * (UINT32)DELL_RECORD_SIZE)
        return 0;
    return sizeof(header) + header.RecordsSize;
}

static void describeDellRecordTable(const UByteArray & data, VENDOR_DATA_INFO & item)
{
    DELL_RECORD_TABLE_HEADER header;
    (void)ByteReader(data).read(0, header);
    item.type = Types::VendorData;
    item.subtype = Subtypes::DellVendorData;
    item.name = UString("Dell record table");
    item.headerSize = sizeof(header);
    item.info = UString("Volume GUID: ")
        + guidToUString(header.VolumeGuid, false)
        + usprintf("\nRecord offset: %Xh\nRecord count: %u\n", header.RecordOffset, header.RecordCount);
}

// A kind of vendor data: the value it is known by and the offset of that value in it, how its size is found, and
// what the item shows
struct VendorDataLayout {
    UINT32 value;
    UINT32 valueOffset;
    UINT32 (*size)(const ByteReader & reader, const UINT32 offset);
    void (*describe)(const UByteArray & data, VENDOR_DATA_INFO & item);
};

static const VendorDataLayout vendorDataLayouts[] = {
    { DELL_HASH_TABLE_SIGNATURE, DELL_SIGNATURE_SIZE, dellHashTableSize, describeDellHashTable },
    { DELL_HASH_TABLE_SIGNATURE, 0, dellEmptyHashTableSize, describeDellEmptyHashTable },
    { DELL_SIST_SIGNATURE, DELL_SIGNATURE_SIZE, dellSistSize, describeDellSist },
    { DELL_RECORD_TABLE_GUID_VALUE, DELL_RECORD_TABLE_GUID_OFFSET, dellRecordTableSize, describeDellRecordTable },
};

// Whether the block that starts at the offset has the layout, and its size then
static bool hasVendorDataLayout(const ByteReader & reader, const UINT32 offset, const VendorDataLayout & layout,
                                UINT32 & size)
{
    UINT32 value = 0;
    if (!reader.read((UINT64)offset + layout.valueOffset, value))
        return false;
    if (value != layout.value)
        return false;
    size = layout.size(reader, offset);
    return size != 0 && reader.fits(offset, size);
}

// The layout of the vendor data that starts at the offset, or NULL
static const VendorDataLayout* vendorDataLayout(const ByteReader & reader, const UINT32 offset, UINT32 & size)
{
    for (size_t i = 0; i < sizeof(vendorDataLayouts) / sizeof(vendorDataLayouts[0]); i++) {
        if (hasVendorDataLayout(reader, offset, vendorDataLayouts[i], size))
            return &vendorDataLayouts[i];
    }
    return NULL;
}

UINT32 vendorDataSize(const UByteArray & data, const UINT32 offset)
{
    UINT32 size = 0;
    return vendorDataLayout(ByteReader(data), offset, size) ? size : 0;
}

UINT32 findVendorData(const UByteArray & data, const UINT32 searchStart, const UINT32 valueOffset,
                      UINT32 & blockOffset)
{
    const ByteReader reader(data);
    for (size_t i = 0; i < sizeof(vendorDataLayouts) / sizeof(vendorDataLayouts[0]); i++) {
        const VendorDataLayout & layout = vendorDataLayouts[i];
        UINT32 size = 0;
        if (valueOffset - searchStart >= layout.valueOffset
            && hasVendorDataLayout(reader, valueOffset - layout.valueOffset, layout, size)) {
            blockOffset = valueOffset - layout.valueOffset;
            return size;
        }
    }
    return 0;
}

USTATUS FfsParser::parseVendorData(const UByteArray & data, const UINT32 localOffset, const UModelIndex & parent)
{
    UINT32 size = 0;
    const VendorDataLayout* layout = vendorDataLayout(ByteReader(data), 0, size);
    if (!layout)
        return U_INVALID_PARAMETER;
    VENDOR_DATA_INFO item = VENDOR_DATA_INFO();
    layout->describe(data, item);
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    const UModelIndex index =
        model->addItem(localOffset, item.type, item.subtype, item.name, item.text, item.info,
                       data.left(item.headerSize), data.mid(item.headerSize), UByteArray(), fixed, parent);
    UINT32 end = item.headerSize;
    for (size_t i = 0; i < item.entries.size(); i++) {
        const VENDOR_DATA_ENTRY & entry = item.entries[i];
        if (end < entry.offset)
            addPadding(model, end, data.mid(end, entry.offset - end), index);
        const UByteArray bytes = data.mid(entry.offset, entry.size);
        if (entry.dataSubtype != 0)
            model->addItem(entry.offset, Types::VendorData, entry.dataSubtype, entry.name, UString(), entry.info,
                           UByteArray(), bytes, UByteArray(), fixed, index);
        else
            model->addItem(entry.offset, Types::DirectoryTableEntry, item.subtype, entry.name, UString(),
                           entry.info, bytes, UByteArray(), UByteArray(), fixed, index);
        end = entry.offset + entry.size;
    }
    if (!item.entries.empty() && end < (UINT32)data.size())
        addPadding(model, end, data.mid(end), index);
    if (item.check != NoVendorDataCheck && model->inImage(index) && vendorChecks.size() < MAX_CHECKED_VENDOR_DATA)
        vendorChecks.push_back(std::make_pair(index, item.check));
    if (!item.error.text.isEmpty())
        msgError(item.error.number, item.name + UString(" ") + item.error.text, index);
    return U_SUCCESS;
}

// The places the start of the flash can have, as offsets in the opened image. An Intel image has it at its start.
// Other images are the end of a flash or of its BIOS region, so the flash or one of the ranges ends with them. A
// table can have ranges for flashes of two sizes. Returns whether the place is certain
static bool dellFlashStarts(const TreeModel* model, const UModelIndex & table, const UINT32 imageSize,
                            const std::vector<DELL_HASH_RECORD> & records, std::vector<INT64> & starts)
{
    for (UModelIndex parent = model->parent(table); parent.isValid(); parent = model->parent(parent)) {
        if (model->type(parent) == Types::Image && model->subtype(parent) == Subtypes::IntelImage) {
            starts.push_back(model->base(parent));
            return true;
        }
    }
    std::vector<UINT64> ends;
    for (size_t i = 0; i < records.size(); i++) {
        if (isDellBiosRange(records[i]))
            ends.push_back(records[i].FlashOffset + (UINT64)records[i].PageCount * DELL_PAGE_SIZE);
    }
    if (ends.empty())
        return false;
    std::sort(ends.rbegin(), ends.rend());
    ends.push_back((ends[0] + DELL_FLASH_SIZE_STEP - 1) / DELL_FLASH_SIZE_STEP * DELL_FLASH_SIZE_STEP);
    const UINT32 imageEnd = imageSize / DELL_PAGE_SIZE * DELL_PAGE_SIZE;
    for (size_t i = 0; i < ends.size(); i++) {
        const INT64 start = (INT64)imageEnd - (INT64)ends[i];
        if (std::find(starts.begin(), starts.end(), start) == starts.end())
            starts.push_back(start);
    }
    return false;
}

void FfsParser::checkDellSignature(const UModelIndex & item)
{
    const UByteArray bytes = model->header(item) + model->body(item);
    const bool valid = isDellSignatureValid(bytes, dellPublicKey);
    const UString result = usprintf("Signature: %s\n", valid ? "valid" : "invalid");
    model->addInfoLine(item, result);
    securityInfo += model->name(item)
        + usprintf(" found at base %Xh\nECDSA signature:", model->base(item))
        + hexBytes(std::string(bytes.constData(), DELL_SIGNATURE_SIZE), true)
        + UString("\n")
        + result;
    if (!valid)
        msgError(DellMessages::SignatureInvalid,
                 UString("Signature of the ") + model->name(item) + UString(" is invalid"), item);
}

// Compares a range with its hash. Returns the result, or 0 when the image doesn't hold the range
static UINT8 dellRangeResult(ParserContext & context, const INT64 flashStart, const DELL_HASH_RECORD & record)
{
    const UByteArray & image = context.openedImage;
    const INT64 offset = flashStart + record.FlashOffset;
    const UINT64 size = dellHashedSize(record);
    if (size == 0 || offset < 0 || (UINT64)offset + size > (UINT64)image.size())
        return 0;
    if (!context.takeHashingBudget(size))
        return 0;
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(image.constData() + offset, (size_t)size, hash);
    return memcmp(hash, record.Hash, sizeof(hash)) == 0 ? IntegrityResults::Valid : IntegrityResults::Invalid;
}

static DELL_PAGE_ECC dellPageEcc(const UByteArray & data)
{
    UINT8 page[DELL_PAGE_SIZE] = { };
    memcpy(page, data.constData(), std::min((size_t)data.size(), sizeof(page)));
    DELL_PAGE_ECC ecc = { };
    for (UINT32 i = 0; i < DELL_PAGE_SIZE; i += DELL_ECC_BLOCK_SIZE) {
        UINT8 bits = 0;
        for (UINT32 j = 0; j < DELL_ECC_BLOCK_SIZE; j++) {
            const UINT8 byte = page[i + j];
            ecc.BlockXor[j] ^= byte;
            ecc.Sum += (UINT32)byte << j % 4 * 8;
            bits ^= byte;
        }
        bits ^= bits >> 4;
        bits ^= bits >> 2;
        bits ^= bits >> 1;
        const UINT32 block = i / DELL_ECC_BLOCK_SIZE;
        ecc.Parity[block / 8] |= (bits & 1) << block % 8;
    }
    return ecc;
}

// Which pages of a range with a wrong hash differ from the ones the table was made for. Says nothing when the
// range is a single page, or when the table doesn't hold the entries of all pages
static UString dellChangedPages(const UByteArray & table, const UByteArray & image, const INT64 flashStart,
                                const DELL_HASH_RECORD & record)
{
    const ByteReader reader(table);
    DELL_HASH_TABLE_HEADER header;
    if (record.PageCount == 1 || !reader.read(DELL_SIGNATURE_SIZE, header))
        return UString();
    const UByteArray range = image.mid((UINT32)(flashStart + record.FlashOffset), dellHashedSize(record));
    UINT32 changed = 0;
    UINT32 first = 0;
    for (UINT32 i = 0; i < record.PageCount; i++) {
        DELL_PAGE_ECC ecc;
        const UINT64 entry = (UINT64)record.FirstPage + i;
        if (!reader.read(DELL_SIGNATURE_SIZE + header.EccOffset + entry * sizeof(ecc), ecc))
            return UString();
        const DELL_PAGE_ECC found = dellPageEcc(range.mid(i * DELL_PAGE_SIZE, DELL_PAGE_SIZE));
        if (memcmp(&found, &ecc, sizeof(ecc)) == 0)
            continue;
        if (changed++ == 0)
            first = record.FlashOffset + i * DELL_PAGE_SIZE;
    }
    return usprintf("Pages that differ: %u of %u", changed, record.PageCount)
        + (changed == 0 ? UString() : usprintf(", first at %Xh", first))
        + UString("\n");
}

// The ranges of the ME are the header of its region, its partition table and its boot partition, and the table was
// made for one version of them. An image can have another one, so a wrong hash is only a warning for these ranges
void FfsParser::checkDellHashTable(const UModelIndex & index, const UModelIndex & item)
{
    const UByteArray bytes = model->header(item) + model->body(item);
    const std::vector<DELL_HASH_RECORD> records = dellHashRecords(ByteReader(bytes));
    std::vector<INT64> starts;
    const bool certain = dellFlashStarts(model, item, (UINT32)openedImage.size(), records, starts);

    // The right place is the one where most hashes of BIOS ranges match
    std::vector<UINT8> results(records.size(), 0);
    INT64 flashStart = 0;
    size_t mostValid = 0;
    for (size_t j = 0; j < starts.size(); j++) {
        std::vector<UINT8> found(records.size(), 0);
        size_t valid = 0;
        size_t invalid = 0;
        for (size_t k = 0; k < records.size(); k++) {
            if (!isDellBiosRange(records[k]))
                continue;
            found[k] = dellRangeResult(*this, starts[j], records[k]);
            valid += found[k] == IntegrityResults::Valid;
            invalid += found[k] == IntegrityResults::Invalid;
        }
        if (j == 0 || valid > mostValid) {
            results = found;
            flashStart = starts[j];
            mostValid = valid;
        }
        if (valid != 0 && invalid == 0)
            break;
    }
    // Without a match nothing tells if the image lies there
    const bool placed = certain || mostValid != 0;
    for (size_t j = 0; j < records.size(); j++) {
        if (!placed)
            results[j] = 0;
        else if (!isDellBiosRange(records[j]))
            results[j] = dellRangeResult(*this, flashStart, records[j]);
    }

    checkDellSignature(item);
    bool checked = false;
    bool failed = false;
    for (size_t j = 0; j < records.size(); j++) {
        const DELL_HASH_RECORD & record = records[j];
        const bool isBiosRange = isDellBiosRange(record);
        const bool valid = results[j] == IntegrityResults::Valid;
        const bool invalid = results[j] == IntegrityResults::Invalid;
        // A table can name the same ranges at their places in flashes of two sizes
        bool otherPlace = false;
        for (size_t k = 0; k < records.size() && invalid; k++)
            otherPlace = otherPlace
                || (results[k] == IntegrityResults::Valid
                    && memcmp(records[k].Hash, record.Hash, sizeof(record.Hash)) == 0);

        UString result("valid");
        if (!placed)
            result = UString("not verified, no range fits the image");
        else if (dellHashedSize(record) == 0)
            result = UString("not verified, the size of the hashed data isn't known");
        else if (otherPlace)
            result = UString("not verified, the data belongs to another entry");
        else if (invalid)
            result = UString(isBiosRange ? "invalid" : "invalid, the image has other ME data");
        else if (!valid)
            result = UString("not verified, the image doesn't hold the range");
        result = UString("Hash: ") + result + UString("\n");
        if (invalid && !otherPlace)
            result += dellChangedPages(bytes, openedImage, flashStart, record);
        const UModelIndex entry = model->index((int)j, 0, item);
        model->addInfoLine(entry, result);

        securityInfo +=
            usprintf("Flash offset: %08Xh Size: %Xh", record.FlashOffset, record.PageCount * DELL_PAGE_SIZE);
        if (!isBiosRange)
            securityInfo += usprintf(" ME version: %u.%u.%u.%u", record.MeVersion[0], record.MeVersion[1],
                                     record.MeVersion[2], record.MeVersion[3]);
        securityInfo += UString("\nSHA-256 hash: ")
            + hexBytes(std::string(reinterpret_cast<const char*>(record.Hash), sizeof(record.Hash)), false)
            + UString("\n")
            + result;
        if (invalid && !otherPlace && !isBiosRange)
            msgWarning(DellMessages::MeRangeHashInvalid,
                       usprintf("ME range at flash offset %Xh in the Dell hash table has an invalid hash",
                                record.FlashOffset),
                       entry);
        if (!valid && (!invalid || otherPlace || !isBiosRange))
            continue;

        checked = checked || isBiosRange;
        PROTECTED_RANGE range = { };
        range.Offset = (UINT32)(flashStart + record.FlashOffset);
        range.Size = dellHashedSize(record);
        range.AlgorithmId = TCG_HASH_ALGORITHM_ID_SHA256;
        range.Type = PROTECTED_RANGE_VENDOR_HASH_DELL;
        range.Source = item;
        addIntegrity(item, IntegrityMechanisms::DellRanges, range.AlgorithmId, results[j], ++integrityGroups,
                     range.Offset, range.Size);
        markProtectedRange(index, range);
        if (invalid) {
            failed = true;
            msgError(DellMessages::RangeHashInvalid,
                     usprintf("Range at flash offset %Xh in the Dell hash table has an invalid hash",
                              record.FlashOffset),
                     entry);
        }
    }
    const UString result = UString("BIOS ranges: ")
        + UString(!checked     ? "not verified, no range fits the image"
                      : failed ? "invalid"
                               : "valid");
    model->addInfoLine(item, result);
    securityInfo += result + UString("\n\n");
}

void FfsParser::checkVendorData(const UModelIndex & index)
{
    for (size_t i = 0; i < vendorChecks.size(); i++) {
        if (vendorChecks[i].second == DellHashCheck)
            checkDellHashTable(index, vendorChecks[i].first);
        else if (vendorChecks[i].second == DellSistCheck) {
            checkDellSignature(vendorChecks[i].first);
            securityInfo += UString("\n");
        }
    }
}
