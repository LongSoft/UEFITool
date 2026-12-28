/* amd_apcb.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 AMD's PSP customization blocks (APCB), which hold the settings of a board.
 */

#include "amd_apcb.h"

#include <algorithm>
#include <cstring>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../third-party/amdapcb/amdapcbnames.h"
#include "../../types.h"
#include "../../utility.h"

static const char AMD_APCB_SIGNATURE[] = { 'A', 'P', 'C', 'B' };

// Real blocks have less than a hundred. One with more than this is no block
static const size_t MAX_APCB_ENTRIES = 0x1000;

namespace {

struct ApcbEntry {
    UINT32 offset; // In the block
    AMD_APCB_ENTRY_HEADER header;
};

struct ApcbGroup {
    UINT32 offset;
    AMD_APCB_GROUP_HEADER header;
    std::vector<ApcbEntry> entries;
};

}

static bool isEntryOf(const AMD_APCB_GROUP_HEADER & group, const AMD_APCB_ENTRY_HEADER & entry, const UINT32 room)
{
    return entry.GroupId == group.GroupId && entry.Size >= sizeof(entry) && entry.Size <= room;
}

static bool isGroup(const AMD_APCB_GROUP_HEADER & group, const UINT32 room)
{
    return group.HeaderSize >= sizeof(group) && group.Size >= group.HeaderSize && group.Size <= room;
}

static bool isBlock(const AMD_APCB_HEADER & header, const UINT32 room)
{
    return std::memcmp(header.Signature, AMD_APCB_SIGNATURE, sizeof(header.Signature)) == 0
        && header.HeaderSize >= sizeof(header)
        && header.Size >= header.HeaderSize
        && header.Size <= room;
}

// Reads the entries of a group, which have to fill it. The number of those that the block may still have goes down
static bool readEntries(const ByteReader & reader, ApcbGroup & group, size_t & left)
{
    const UINT32 end = group.offset + group.header.Size;
    UINT32 offset = group.offset + group.header.HeaderSize;
    while (offset < end) {
        ApcbEntry entry = { };
        entry.offset = offset;
        if (left == 0
            || !reader.read(offset, entry.header)
            || !isEntryOf(group.header, entry.header, end - offset))
            return false;
        group.entries.push_back(entry);
        offset += entry.header.Size;
        left--;
    }
    return true;
}

// Reads the groups, which have to fill the block behind its header
static bool readGroups(const UByteArray & block, const UINT32 headerSize, std::vector<ApcbGroup> & groups)
{
    const ByteReader reader(block);
    const UINT32 size = (UINT32)block.size();
    size_t left = MAX_APCB_ENTRIES;
    UINT32 offset = headerSize;
    while (offset < size) {
        ApcbGroup group = { };
        group.offset = offset;
        if (left == 0 || !reader.read(offset, group.header) || !isGroup(group.header, size - offset))
            return false;
        if (!readEntries(reader, group, left))
            return false;
        groups.push_back(group);
        offset += group.header.Size;
        left--;
    }
    return !groups.empty();
}

static bool isTokenBefore(const APCB_TOKEN_NAME & token, const UINT32 tokenId)
{
    return token.TokenId < tokenId;
}

static UString nameOfToken(const UINT32 tokenId)
{
    const APCB_TOKEN_NAME* end = APCB_TOKEN_NAMES + sizeof(APCB_TOKEN_NAMES) / sizeof(APCB_TOKEN_NAMES[0]);
    const APCB_TOKEN_NAME* found = std::lower_bound(APCB_TOKEN_NAMES, end, tokenId, isTokenBefore);
    if (found == end || found->TokenId != tokenId)
        return usprintf("%08Xh", tokenId);
    return UString(found->Name);
}

static UString nameOfTokenList(const UINT16 typeId)
{
    switch (typeId) {
        case AMD_APCB_TOKENS_BOOLEAN: return UString("yes or no");
        case AMD_APCB_TOKENS_1_BYTE:  return UString("1-byte values");
        case AMD_APCB_TOKENS_2_BYTES: return UString("2-byte values");
        case AMD_APCB_TOKENS_4_BYTES: return UString("4-byte values");
    }
    return UString();
}

// Empty for a type that isn't known
static UString nameOfEntry(const AMD_APCB_ENTRY_HEADER & header)
{
    if (header.GroupId == AMD_APCB_GROUP_TOKENS)
        return nameOfTokenList(header.TypeId);
    for (size_t i = 0; i < sizeof(APCB_ENTRY_TYPE_NAMES) / sizeof(APCB_ENTRY_TYPE_NAMES[0]); i++) {
        const APCB_ENTRY_TYPE_NAME & known = APCB_ENTRY_TYPE_NAMES[i];
        if (known.GroupId == header.GroupId && known.TypeId == header.TypeId)
            return UString(known.Name);
    }
    return UString();
}

static bool hasTokens(const AMD_APCB_ENTRY_HEADER & header)
{
    return header.GroupId == AMD_APCB_GROUP_TOKENS
        && header.UnitSize == sizeof(AMD_APCB_TOKEN)
        && header.KeySize == sizeof(UINT32)
        && header.KeyPosition == 0;
}

static UString valueOfToken(const UINT16 typeId, const UINT32 value)
{
    if (typeId == AMD_APCB_TOKENS_BOOLEAN && value <= 1)
        return value == 0 ? UString("No") : UString("Yes");
    return usprintf("%Xh", value);
}

// A line for each token of the entry
static UString tokenLines(const AMD_APCB_ENTRY_HEADER & header, const UByteArray & data)
{
    UString lines;
    const ByteReader reader(data);
    AMD_APCB_TOKEN token = { };
    for (UINT32 offset = 0; reader.read(offset, token); offset += (UINT32)sizeof(token)) {
        const UString value = valueOfToken(header.TypeId, token.Value);
        lines += UString("\n") + nameOfToken(token.TokenId) + UString(": ") + value;
    }
    return lines;
}

static ItemInfo entryInfo(const AMD_APCB_ENTRY_HEADER & header, const UByteArray & data)
{
    static const std::vector<ItemInfo::BitName> priorities = {
        { AMD_APCB_PRIORITY_HARD_FORCE, "hard force" },
        { AMD_APCB_PRIORITY_HIGH, "high" },
        { AMD_APCB_PRIORITY_MEDIUM, "medium" },
        { AMD_APCB_PRIORITY_EVENT_LOGGING, "event logging" },
        { AMD_APCB_PRIORITY_LOW, "low" },
        { AMD_APCB_PRIORITY_NORMAL, "normal" },
    };
    ItemInfo info;
    info.hex("Type", header.TypeId);
    info.hex("Instance", header.InstanceId);
    info.hex("Context type", header.ContextType);
    info.hex("Context format", header.ContextFormat);
    if (header.UnitSize != 0) {
        UString tokens = usprintf("%u", (UINT32)data.size() / header.UnitSize);
        if (hasTokens(header))
            tokens += tokenLines(header, data);
        info.text("Tokens", tokens);
        info.hex("Size of a token with its value", header.UnitSize);
        info.hex("Key size", header.KeySize);
        info.hex("Key position", header.KeyPosition);
    }
    info.bitsByMask("Priority mask", header.PriorityMask, priorities, 2);
    info.hex("Board mask", header.BoardMask, 4);
    return info;
}

static void addGroup(ParserContext & context, const UByteArray & block, const ApcbGroup & group,
                     const UModelIndex & blockIndex)
{
    TreeModel* model = context.model;
    const UINT32 headerSize = group.header.HeaderSize;
    ItemInfo info;
    info.hex("Group ID", group.header.GroupId, 4);
    info.number("Version", group.header.Version);
    info.number("Entry count", group.entries.size());
    const UModelIndex groupIndex =
        model->addItem(group.offset, Types::ApcbGroup, 0, UString("APCB group"),
                       paddedString(group.header.Signature, sizeof(group.header.Signature)), info.lines(),
                       block.mid((int)group.offset, (int)headerSize),
                       block.mid((int)(group.offset + headerSize), (int)(group.header.Size - headerSize)),
                       UByteArray(), blockIndex);
    for (size_t i = 0; i < group.entries.size(); i++) {
        const ApcbEntry & entry = group.entries[i];
        const int entryHeaderSize = (int)sizeof(entry.header);
        const UByteArray data =
            block.mid((int)entry.offset + entryHeaderSize, (int)entry.header.Size - entryHeaderSize);
        UString text = usprintf("Type %Xh", (UINT32)entry.header.TypeId);
        const UString name = nameOfEntry(entry.header);
        if (!name.isEmpty())
            text += UString(" (") + name + UString(")");
        model->addItem(entry.offset - group.offset, Types::ApcbEntry, 0, UString("APCB entry"), text,
                       entryInfo(entry.header, data).lines(), block.mid((int)entry.offset, entryHeaderSize), data,
                       UByteArray(), groupIndex);
    }
}

USTATUS parseAmdApcb(ParserContext & context, const UByteArray & file, const UModelIndex & fileIndex)
{
    TreeModel* model = context.model;
    AMD_APCB_HEADER header = { };
    if (!ByteReader(file).read(0, header) || !isBlock(header, (UINT32)file.size()))
        return U_INVALID_PARAMETER;
    const UByteArray block = file.left((int)header.Size);
    std::vector<ApcbGroup> groups;
    if (!readGroups(block, header.HeaderSize, groups))
        return U_INVALID_PARAMETER;

    const UINT8 sum = calculateChecksum8(reinterpret_cast<const UINT8*>(block.constData()), header.Size);
    const UINT8 checksum = (UINT8)(header.Checksum + sum);
    const bool hasChecksum = header.Checksum != 0;
    ItemInfo info;
    info.hex("Version", header.Version);
    info.hex("Unique instance", header.UniqueInstance);
    if (hasChecksum || checksum == 0)
        info.checksum("Checksum", header.Checksum, checksum, 2);
    else
        info.text("Checksum", UString("00h, not used"));
    info.number("Group count", groups.size());
    const UModelIndex blockIndex = model->addItem(0, Types::ApcbBlock, 0, UString("APCB"), UString(), info.lines(),
                                                  block.left((int)header.HeaderSize),
                                                  block.mid((int)header.HeaderSize), UByteArray(), fileIndex);
    if (hasChecksum && checksum != header.Checksum)
        context.msgError(PspMessages::ApcbChecksumInvalid, UString("Checksum of the APCB is invalid"), blockIndex);
    for (size_t i = 0; i < groups.size(); i++)
        addGroup(context, block, groups[i], blockIndex);
    if (file.size() > block.size())
        addPadding(model, header.Size, file.mid((int)header.Size), fileIndex);
    return U_SUCCESS;
}
