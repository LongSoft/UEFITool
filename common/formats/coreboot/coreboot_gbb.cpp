/* coreboot_gbb.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the block with the root key, called through the table of formats.
 */

#include "coreboot_gbb.h"

#include <string>
#include <vector>

#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "coreboot_vboot.h"

namespace {

struct VbootGbb {
    VBOOT_GBB_HEADER header;
    VBOOT_KEY rootKey;
    VBOOT_KEY recoveryKey;
    UINT32 size;
};

}

// Whether a part lies behind the header and in the data, and takes it into the size of the block. An empty part
// can be anywhere
static bool addPart(const UINT32 offset, const UINT32 size, const UINT64 dataSize, UINT32 & blockSize)
{
    if (size == 0)
        return true;
    const UINT64 end = (UINT64)offset + size;
    if (offset < sizeof(VBOOT_GBB_HEADER) || end > dataSize || end > INT32_MAX)
        return false;
    if (end > blockSize)
        blockSize = (UINT32)end;
    return true;
}

static bool readKeyPart(const ByteReader & reader, const UINT64 offset, const UINT32 size, VBOOT_KEY & key)
{
    return size >= sizeof(key) && reader.read(offset, key) && vbootKeyFits(0, key, size);
}

// Code that looks for the block holds its signature too, so all fields have to make sense
static bool readGbb(const ByteReader & reader, const UINT64 offset, VbootGbb & gbb)
{
    VBOOT_GBB_HEADER & header = gbb.header;
    if (!reader.read(offset, header)
        || header.Signature != VBOOT_GBB_SIGNATURE
        || header.MajorVersion != VBOOT_GBB_MAJOR_VERSION
        || header.HeaderSize != sizeof(header))
        return false;
    const UINT64 dataSize = reader.size() - offset;
    const struct {
        UINT32 offset;
        UINT32 size;
    } parts[] = { { header.HardwareIdOffset, header.HardwareIdSize },
                  { header.RootKeyOffset, header.RootKeySize },
                  { header.PicturesOffset, header.PicturesSize },
                  { header.RecoveryKeyOffset, header.RecoveryKeySize } };
    gbb.size = sizeof(header);
    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
        if (!addPart(parts[i].offset, parts[i].size, dataSize, gbb.size))
            return false;
    }
    return readKeyPart(reader, offset + header.RootKeyOffset, header.RootKeySize, gbb.rootKey)
        && readKeyPart(reader, offset + header.RecoveryKeyOffset, header.RecoveryKeySize, gbb.recoveryKey);
}

UINT32 vbootGbbSize(RawAreaSearch & search, const UINT32 offset)
{
    VbootGbb gbb;
    return readGbb(search.reader, offset, gbb) ? gbb.size : 0;
}

bool readVbootRootKey(const ByteReader & reader, const UINT64 offset, VbootPublicKey & key)
{
    VbootGbb gbb;
    if (!readGbb(reader, offset, gbb))
        return false;
    key = readVbootKey(reader, offset + gbb.header.RootKeyOffset, gbb.rootKey);
    return true;
}

static void addKeyInfo(const char* algorithmLabel, const char* versionLabel, const VBOOT_KEY & key,
                       ItemInfo & info)
{
    info.named(algorithmLabel, key.Algorithm, vbootAlgorithmName(key.Algorithm));
    info.number(versionLabel, key.Version);
}

static void addFlagsInfo(const UINT32 flags, ItemInfo & info)
{
    static const char* const names[] = {
        "short developer screen",
        "option ROMs",
        "other systems",
        "developer mode",
        "boot from USB",
        "no rollback check",
        "back to normal mode",
        "other firmware",
        "factory tests",
        "no EC update check",
        "other firmware first",
        "no check of other chips",
        "stays on with closed lid",
        "fastboot unlocked",
        "manual recovery",
        "no management parameters",
        "USB device mode",
        "CSE update",
        "no EC update",
    };
    info.bits("Flags", flags, std::vector<const char*>(names, names + sizeof(names) / sizeof(names[0])), 8);
}

USTATUS parseVbootGbb(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                      const UModelIndex & parent)
{
    VbootGbb gbb;
    if (!readGbb(ByteReader(data), 0, gbb))
        return U_INVALID_PARAMETER;

    const VBOOT_GBB_HEADER & header = gbb.header;
    const UByteArray field = data.mid((int)header.HardwareIdOffset, (int)header.HardwareIdSize);
    const UString hardwareId = paddedString(field.constData(), (UINT32)field.size());
    ItemInfo info;
    info.text("Version", usprintf("%u.%u", header.MajorVersion, header.MinorVersion));
    addFlagsInfo(header.Flags, info);
    info.text("Hardware ID", hardwareId);
    bool isHashValid = true;
    if (header.MinorVersion >= VBOOT_GBB_HASH_VERSION) {
        const std::string text(field.constData(), (size_t)field.size());
        const UByteArray hash =
            hashOf(TCG_HASH_ALGORITHM_ID_SHA256, field.left((int)text.substr(0, text.find('\0')).size()));
        const UByteArray stored(reinterpret_cast<const char*>(header.HardwareIdHash), SHA256_HASH_SIZE);
        isHashValid = hash == stored;
        info.result("Hardware ID hash", isHashValid);
    }
    addKeyInfo("Root key algorithm", "Root key version", gbb.rootKey, info);
    if (header.PicturesSize != 0)
        info.size("Size of the pictures", header.PicturesSize);
    addKeyInfo("Recovery key algorithm", "Recovery key version", gbb.recoveryKey, info);

    const int headerSize = sizeof(header);
    const UModelIndex index =
        context.model->addItem(localOffset, Types::VbootGbb, 0, UString("Google binary block"), hardwareId,
                               info.toString(), data.left(headerSize), data.mid(headerSize), UByteArray(), parent);
    if (!isHashValid)
        context.msgError(VbootMessages::HardwareIdHashInvalid,
                         UString("Hardware ID hash of the Google binary block is invalid"), index);
    return U_SUCCESS;
}
