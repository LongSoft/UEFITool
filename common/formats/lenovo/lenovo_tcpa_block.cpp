/* lenovo_tcpa_block.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the TCPA blocks of ThinkPads, called through the table of formats.
 */

#include "lenovo_tcpa_block.h"

#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// The size a record of this index and type has, or 0 for an unknown one
static UINT32 sizeOfRecord(const LENOVO_TCPA_RECORD_HEADER & header)
{
    switch (header.Type) {
        case LENOVO_TCPA_RECORD_MICROCODE: return sizeof(LENOVO_TCPA_MICROCODE_RECORD);
        case LENOVO_TCPA_RECORD_OTHER:
            if (header.Index == LENOVO_TCPA_INDEX_SIGNATURE)
                return sizeof(LENOVO_TCPA_SIGNATURE_RECORD);
            return sizeof(LENOVO_TCPA_HASH_RECORD);
        case LENOVO_TCPA_RECORD_EMPTY:
        case LENOVO_TCPA_RECORD_BOOT_BLOCK:
        case LENOVO_TCPA_RECORD_MAIN_FILE:
        case LENOVO_TCPA_RECORD_BOOT_BLOCK_FILE:
        case LENOVO_TCPA_RECORD_MAIN_RANGE:
        case LENOVO_TCPA_RECORD_BOOT_BLOCK_RANGE: return sizeof(LENOVO_TCPA_HASH_RECORD);
    }
    return 0;
}

static bool readRecordHeader(const ByteReader & reader, const UINT64 offset, LENOVO_TCPA_RECORD_HEADER & header)
{
    // An unknown record has no size, and a size of 0 in the data would fit that
    return reader.read(offset, header)
        && header.Size != 0
        && header.Size == sizeOfRecord(header)
        && reader.fits(offset, header.Size);
}

static bool isSignatureRecord(const LENOVO_TCPA_RECORD_HEADER & header)
{
    return header.Type == LENOVO_TCPA_RECORD_OTHER && header.Index == LENOVO_TCPA_INDEX_SIGNATURE;
}

UINT32 lenovoTcpaBlockSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    LENOVO_TCPA_BLOCK_HEADER header;
    if (!reader.read(offset, header)
        || header.Signature != LENOVO_TCPA_BLOCK_SIGNATURE
        || header.Vendor != LENOVO_TCPA_BLOCK_VENDOR)
        return 0;

    UINT64 end = offset + sizeof(header);
    LENOVO_TCPA_RECORD_HEADER record;
    UINT32 count = 0;
    do {
        count += 1;
        if (count > LENOVO_TCPA_MAX_RECORDS || !readRecordHeader(reader, end, record))
            return 0;
        end += record.Size;
    } while (record.Type != LENOVO_TCPA_RECORD_EMPTY);
    if (readRecordHeader(reader, end, record) && isSignatureRecord(record))
        end += record.Size;
    return (UINT32)(end - offset);
}

static UString recordName(const LENOVO_TCPA_RECORD_HEADER & header)
{
    switch (header.Type) {
        case LENOVO_TCPA_RECORD_EMPTY:            return UString("Empty record");
        case LENOVO_TCPA_RECORD_BOOT_BLOCK:       return UString("Boot block hash");
        case LENOVO_TCPA_RECORD_MICROCODE:        return UString("Microcode hash");
        case LENOVO_TCPA_RECORD_MAIN_FILE:
        case LENOVO_TCPA_RECORD_MAIN_RANGE:       return UString("Main range hash");
        case LENOVO_TCPA_RECORD_BOOT_BLOCK_FILE:
        case LENOVO_TCPA_RECORD_BOOT_BLOCK_RANGE: return UString("Boot block range hash");
    }
    if (header.Index == LENOVO_TCPA_INDEX_SIGNATURE)
        return UString("Signature");
    if (header.Index == LENOVO_TCPA_INDEX_VERSION)
        return UString("Version hash");
    return UString("Unknown hash");
}

static bool isRangeRecord(const UINT8 type)
{
    return type != LENOVO_TCPA_RECORD_EMPTY
        && type != LENOVO_TCPA_RECORD_MICROCODE
        && type != LENOVO_TCPA_RECORD_OTHER;
}

static UByteArray sha1Of(const UByteArray & data)
{
    return hashOf(TCG_HASH_ALGORITHM_ID_SHA1, data);
}

// Returns whether nothing is wrong with the hash of the version, the only one that is verified here
static bool addRecordFields(ItemInfo & info, const UByteArray & data, const LENOVO_TCPA_BLOCK_HEADER & block)
{
    const ByteReader reader(data);
    LENOVO_TCPA_HASH_RECORD hashRecord;
    if (!reader.read(0, hashRecord))
        return true;
    const UINT8 type = hashRecord.Header.Type;
    info.hex("Record type", type, 2);
    info.hex("Record index", hashRecord.Header.Index, 2);
    if (type == LENOVO_TCPA_RECORD_EMPTY || isSignatureRecord(hashRecord.Header))
        return true;

    const char* const sha1 = reinterpret_cast<const char*>(hashRecord.Sha1);
    info.text("SHA-1 hash", hexBytes(std::string(sha1, SHA1_HASH_SIZE)));
    if (isRangeRecord(type)) {
        info.hex("Range offset", hashRecord.Offset);
        info.size("Range size", hashRecord.Size);
        info.hex("Unknown", hashRecord.Unknown[0]);
    }
    if (type == LENOVO_TCPA_RECORD_OTHER && hashRecord.Header.Index == LENOVO_TCPA_INDEX_VERSION) {
        const UByteArray version(block.Version, sizeof(block.Version));
        const bool isValid = sha1Of(version) == UByteArray(sha1, SHA1_HASH_SIZE);
        info.result("Hash", isValid);
        return isValid;
    }
    LENOVO_TCPA_MICROCODE_RECORD microcode;
    if (type == LENOVO_TCPA_RECORD_MICROCODE && reader.read(0, microcode)) {
        info.text("Date", usprintf("%02X.%02X.%04X", microcode.DateDay, microcode.DateMonth, microcode.DateYear));
        info.hex("CPU signature", microcode.ProcessorSignature, 8);
    }
    return true;
}

USTATUS parseLenovoTcpaBlock(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent)
{
    TreeModel* model = context.model;
    const ByteReader reader(data);
    LENOVO_TCPA_BLOCK_HEADER header;
    if (!reader.read(0, header))
        return U_INVALID_PARAMETER;

    const UString kind = fieldText(header.Kind, sizeof(header.Kind));
    ItemInfo info;
    info.text("Block kind", kind);
    info.text("Version", fieldText(header.Version, sizeof(header.Version)));
    info.text("Date", fieldText(header.Date, sizeof(header.Date)));
    const int headerSize = sizeof(header);
    const UModelIndex index =
        model->addItem(localOffset, Types::LenovoTcpaBlock, 0, UString("Lenovo TCPA block"), kind, info.toString(),
                       data.left(headerSize), data.mid(headerSize), UByteArray(), parent);
    UINT32 offset = sizeof(header);
    LENOVO_TCPA_RECORD_HEADER record;
    while (readRecordHeader(reader, offset, record)) {
        const UByteArray body = data.mid((int)offset, record.Size);
        ItemInfo recordInfo;
        const bool isValid = addRecordFields(recordInfo, body, header);
        const UModelIndex item = model->addItem(offset, Types::LenovoTcpaRecord, 0, recordName(record), UString(),
                                                recordInfo.toString(), UByteArray(), body, UByteArray(), index);
        if (!isValid)
            context.msgError(TcpaMessages::VersionHashInvalid,
                             UString("Version hash of the Lenovo TCPA block is invalid"), item);
        offset += record.Size;
    }
    context.verifyLater(ItemLists::LenovoTcpaBlocks, index);
    return U_SUCCESS;
}

// Real images have a few places a range can count from, crafted ones could have thousands
#define MAX_RANGE_STARTS 64

struct HashedData {
    std::set<UINT32> starts;                                    // Where ranges can count from
    std::map<std::string, std::vector<UModelIndex>> microcodes; // By their SHA-1 hash
};

// Ranges count from the start of the main volume or of the image, and nothing says which volume is the main one
static void findHashedData(const TreeModel* model, const UModelIndex & index, HashedData & found)
{
    const UINT8 type = model->type(index);
    if (type == Types::IntelMicrocode)
        found.microcodes[byteString(sha1Of(model->full(index)))].push_back(index);
    if (type == Types::Volume && model->inImage(index) && found.starts.size() < MAX_RANGE_STARTS)
        found.starts.insert(model->base(index));
    for (int i = 0; i < model->rowCount(index); i++)
        findHashedData(model, model->index(i, 0, index), found);
}

static void addValidRange(ParserContext & context, const UModelIndex & block, const UINT32 offset,
                          const UINT32 size)
{
    context.integrityGroups++;
    context.addIntegrity(block, IntegrityMechanisms::LenovoTcpaBlock, TCG_HASH_ALGORITHM_ID_SHA1,
                         IntegrityResults::Valid, context.integrityGroups, offset, size);
}

// Nothing is an error where the hash fits no place: some firmware changes the boot block after the hash was made.
// A dump can hold two images, so every place that fits counts
static void verifyRange(ParserContext & context, const UModelIndex & block, const LENOVO_TCPA_HASH_RECORD & record,
                        const std::set<UINT32> & starts, ItemInfo & info)
{
    const char* const label = "Hash";
    const std::string expected(reinterpret_cast<const char*>(record.Sha1), SHA1_HASH_SIZE);
    const char* problem = "no range of the image has it";
    bool isFound = false;
    for (std::set<UINT32>::const_iterator start = starts.begin(); start != starts.end(); ++start) {
        const UINT64 offset = (UINT64)*start + record.Offset;
        if (record.Size == 0 || offset + record.Size > (UINT64)context.openedImage.size())
            continue;
        if (!context.takeHashingBudget(record.Size)) {
            problem = "there is too much to hash";
            break;
        }
        if (byteString(sha1Of(context.openedImage.mid((int)offset, (int)record.Size))) != expected)
            continue;
        isFound = true;
        info.hex("Base of the range", offset);
        addValidRange(context, block, (UINT32)offset, record.Size);
    }
    if (isFound) {
        info.result(label, true);
        return;
    }
    info.notVerified(label, problem);
    context.addUnplacedHash(block, IntegrityMechanisms::LenovoTcpaBlock, TCG_HASH_ALGORITHM_ID_SHA1,
                            IntegrityResults::NotVerified);
}

static void verifyMicrocode(ParserContext & context, const UModelIndex & block,
                            const LENOVO_TCPA_HASH_RECORD & record, const HashedData & found, ItemInfo & info)
{
    const std::string expected(reinterpret_cast<const char*>(record.Sha1), SHA1_HASH_SIZE);
    const std::map<std::string, std::vector<UModelIndex>>::const_iterator microcodes =
        found.microcodes.find(expected);
    if (microcodes == found.microcodes.end()) {
        info.notVerified("Hash", "the image doesn't hold the microcode");
        return;
    }
    info.result("Hash", true);
    const TreeModel* model = context.model;
    for (size_t i = 0; i < microcodes->second.size() && i < MAX_RANGE_STARTS; i++) {
        const UModelIndex & microcode = microcodes->second[i];
        if (model->inImage(microcode))
            addValidRange(context, block, model->base(microcode), model->fullSize(microcode));
    }
}

static void verifyBlock(ParserContext & context, const UModelIndex & block, const HashedData & found)
{
    TreeModel* model = context.model;
    context.securityInfo += UString("Lenovo TCPA block ") + model->text(block) + UString(" found");
    if (model->inImage(block))
        context.securityInfo += usprintf(" at base %Xh", model->base(block));
    context.securityInfo += UString("\n");
    for (int i = 0; i < model->rowCount(block); i++) {
        const UModelIndex item = model->index(i, 0, block);
        LENOVO_TCPA_HASH_RECORD record;
        const UByteArray body = model->body(item);
        if (!ByteReader(body).read(0, record))
            continue;
        ItemInfo result;
        if (record.Header.Type == LENOVO_TCPA_RECORD_MICROCODE)
            verifyMicrocode(context, block, record, found, result);
        else if (isRangeRecord(record.Header.Type))
            verifyRange(context, block, record, found.starts, result);
        else
            continue;
        model->addInfoLine(item, result.toString());
        const char* const sha1 = reinterpret_cast<const char*>(record.Sha1);
        ItemInfo stored;
        stored.text("SHA-1 hash", hexBytes(std::string(sha1, SHA1_HASH_SIZE)));
        context.securityInfo += stored.toString() + result.toString();
    }
    context.securityInfo += UString("\n");
}

void verifyLenovoTcpaBlocks(ParserContext & context)
{
    const std::vector<UModelIndex> & blocks = context.itemsToVerify[ItemLists::LenovoTcpaBlocks];
    if (blocks.empty())
        return;
    HashedData found;
    found.starts.insert(0);
    findHashedData(context.model, context.model->index(0, 0), found);
    for (size_t i = 0; i < blocks.size() && i < MAX_VERIFIED_ITEMS; i++)
        verifyBlock(context, blocks[i], found);
    context.leaveUnverified(blocks, MAX_VERIFIED_ITEMS, "Hash", "Lenovo TCPA blocks",
                            IntegrityMechanisms::LenovoTcpaBlock, TCG_HASH_ALGORITHM_ID_SHA1);
}
