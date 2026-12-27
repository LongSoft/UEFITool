/* ti_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the firmware and the configurations of Texas Instruments' USB-C controllers.
 */

#include "ti_firmware.h"

#include <cstddef>
#include <vector>

#include "../../bytereader.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "controller_firmware.h"

UINT32 tiFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    TI_FIRMWARE_HEADER header;
    if (!search.reader.read(offset, header) || header.Signature2 != TI_FIRMWARE_SIGNATURE2)
        return 0;
    if (header.CodeOffset < TI_FIRMWARE_MIN_CODE_OFFSET || header.CodeOffset > TI_FIRMWARE_MAX_CODE_OFFSET)
        return 0;
    if (header.CodeSize < TI_FIRMWARE_MIN_CODE_SIZE || header.CodeSize > TI_FIRMWARE_MAX_CODE_SIZE)
        return 0;
    const UINT32 size = header.CodeOffset + header.CodeSize;
    if (!search.reader.fits(offset, size))
        return 0;
    return size;
}

USTATUS parseTiFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                        const UModelIndex & parent)
{
    TI_FIRMWARE_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    ControllerFirmwareInfo item("TI USB-C controller firmware", Types::UsbcControllerFirmware,
                                Subtypes::TiControllerFirmware);
    if (header.Version == TI_FIRMWARE_NO_VERSION) {
        item.info.text("Version", "not set");
    }
    else {
        item.text =
            usprintf("%04X.%02X.%02X", header.Version >> 16, (UINT8)(header.Version >> 8), (UINT8)header.Version);
        item.info.text("Version", item.text);
    }
    item.info.hex("Code offset", header.CodeOffset);
    item.info.size("Code size", header.CodeSize);
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}

static bool readConfiguration(const ByteReader & reader, const UINT64 offset, const UINT16 size,
                              TI_CONFIGURATION & configuration)
{
    return size == TI_CONFIGURATION_SIZE
        && reader.read(offset, configuration)
        && configuration.Zero == 0
        && configuration.Signature == TI_CONFIGURATION_SIGNATURE;
}

// The vendors whose configurations are known
static const char* usbVendorName(const UINT16 id)
{
    static const struct {
        UINT16 id;
        const char* name;
    } vendors[] = {
        { 0x03F0, "HP" },
        { 0x0451, "Texas Instruments" },
        { 0x17EF, "Lenovo" },
    };
    for (size_t i = 0; i < sizeof(vendors) / sizeof(vendors[0]); i++) {
        if (vendors[i].id == id)
            return vendors[i].name;
    }
    return NULL;
}

// Shows the main fields of the configuration in the data of a block at the offset of the firmware. Returns whether
// its hash is right
static bool describeConfiguration(const UByteArray & data, const UINT32 offset, ControllerFirmwareInfo & item)
{
    ItemInfo & info = item.info;
    TI_CONFIGURATION configuration = { };
    (void)ByteReader(data).read(0, configuration);
    const UByteArray stored = data.mid(offsetof(TI_CONFIGURATION, Hash), SHA256_HASH_SIZE);
    const UByteArray hashed = data.mid(offsetof(TI_CONFIGURATION, Signature));
    const bool valid = stored == hashOf(TCG_HASH_ALGORITHM_ID_SHA256, hashed);
    const ItemRange covered = { offset + (UINT32)offsetof(TI_CONFIGURATION, Signature), (UINT32)hashed.size() };
    const ItemRange own = { offset + (UINT32)offsetof(TI_CONFIGURATION, Hash), SHA256_HASH_SIZE };
    item.addHash(TCG_HASH_ALGORITHM_ID_SHA256, valid, covered, own);
    const UINT16 vendorId = configuration.UsbVendorId;
    if (const char* vendor = usbVendorName(vendorId))
        info.named("USB vendor ID", vendorId, UString(vendor), 4);
    else
        info.hex("USB vendor ID", vendorId, 4);
    info.hex("USB product ID", configuration.UsbProductId, 4);
    info.result("Configuration hash", valid);
    return valid;
}

UINT32 tiConfigurationSize(RawAreaSearch & search, const UINT32 offset)
{
    TI_CONFIGURATION_HEADER header;
    TI_CONFIGURATION configuration;
    const UINT32 dataOffset = offsetof(TI_CONFIGURATION_HEADER, Configuration);
    if (!search.reader.read(offset, header)
        || !readConfiguration(search.reader, (UINT64)offset + dataOffset, header.Block.Size, configuration))
        return 0;
    const UINT32 size = dataOffset + header.Block.Size + SHA256_HASH_SIZE;
    if (!search.reader.fits(offset, size))
        return 0;
    return size;
}

USTATUS parseTiConfiguration(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const UModelIndex & parent)
{
    const UINT32 dataOffset = offsetof(TI_CONFIGURATION_HEADER, Configuration);
    if ((UINT32)data.size() != dataOffset + TI_CONFIGURATION_SIZE + SHA256_HASH_SIZE)
        return U_INVALID_PARAMETER;
    ControllerFirmwareInfo item("TI USB-C controller configuration", Types::UsbcControllerFirmware,
                                Subtypes::TiControllerFirmware);
    const bool valid = describeConfiguration(data.mid(dataOffset, TI_CONFIGURATION_SIZE), dataOffset, item);
    const UINT32 blockSize = dataOffset + TI_CONFIGURATION_SIZE;
    const bool blockValid = data.mid(blockSize) == hashOf(TCG_HASH_ALGORITHM_ID_SHA256, data.left(blockSize));
    const ItemRange block = { 0, blockSize };
    const ItemRange blockHash = { blockSize, SHA256_HASH_SIZE };
    item.addHash(TCG_HASH_ALGORITHM_ID_SHA256, blockValid, block, blockHash);
    item.info.result("Block hash", blockValid);
    if (!valid || !blockValid)
        item.addError(ControllerMessages::TiConfigurationHashInvalid, "hash is invalid");
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}

// Finds the numbered blocks behind the first one, and where the last of them ends. Returns false if they aren't
// the stated number of data blocks and a configuration
static bool findBlocks(const ByteReader & reader, const UINT32 offset, std::vector<UINT32> & blocks, UINT64 & end)
{
    TI_CHAIN_HEADER header;
    if (!reader.read(offset, header)
        || header.Block.Number == 0
        || header.Block.Number > TI_MAX_BLOCKS
        || header.Block.Size <= sizeof(header.Hash))
        return false;
    end = (UINT64)offset + offsetof(TI_CHAIN_HEADER, Hash) + header.Block.Size;
    TI_BLOCK_HEADER block;
    for (UINT32 number = 1; number <= (UINT32)header.Block.Number + 1; number++) {
        if (!reader.read(end, block) || block.Number != number || block.Size == 0)
            return false;
        blocks.push_back((UINT32)end);
        end += sizeof(block) + block.Size;
    }
    TI_CONFIGURATION configuration;
    return reader.fits(offset, end - offset)
        && readConfiguration(reader, blocks.back() + sizeof(block), block.Size, configuration);
}

// Some firmware has a hash of all of it at the end, other firmware has something else there
UINT32 tiChainSize(RawAreaSearch & search, const UINT32 offset)
{
    std::vector<UINT32> blocks;
    UINT64 end = 0;
    if (!findBlocks(search.reader, offset, blocks, end))
        return 0;
    const UINT32 size = (UINT32)(end - offset);
    const UByteArray hash = hashOf(TCG_HASH_ALGORITHM_ID_SHA256, search.data.mid(offset, size));
    if (search.data.mid((UINT32)end, SHA256_HASH_SIZE) == hash)
        return size + SHA256_HASH_SIZE;
    return size;
}

USTATUS parseTiChain(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                     const UModelIndex & parent)
{
    const ByteReader reader(data);
    std::vector<UINT32> blocks;
    UINT64 end = 0;
    TI_CHAIN_HEADER header;
    if (!findBlocks(reader, 0, blocks, end) || !reader.read(0, header))
        return U_INVALID_PARAMETER;
    ControllerFirmwareInfo item("TI USB-C controller firmware", Types::UsbcControllerFirmware,
                                Subtypes::TiControllerFirmware);
    item.info.number("Number of data blocks", header.Block.Number);
    const UByteArray stored = data.mid(offsetof(TI_CHAIN_HEADER, Hash), SHA256_HASH_SIZE);
    const UByteArray hashed = data.mid(sizeof(header), blocks[0] - (UINT32)sizeof(header));
    const bool headerValid = stored == hashOf(TCG_HASH_ALGORITHM_ID_SHA256, hashed);
    const ItemRange covered = { (UINT32)sizeof(header), (UINT32)hashed.size() };
    const ItemRange own = { (UINT32)offsetof(TI_CHAIN_HEADER, Hash), SHA256_HASH_SIZE };
    item.addHash(TCG_HASH_ALGORITHM_ID_SHA256, headerValid, covered, own);
    item.info.result("Header hash", headerValid);
    if (!headerValid)
        item.addError(ControllerMessages::TiHeaderHashInvalid, "header hash is invalid");

    // The last block is the configuration, and its hash covers it up to its end
    const UINT32 configurationOffset = blocks.back() + (UINT32)sizeof(TI_BLOCK_HEADER);
    const UByteArray configuration = data.mid(configurationOffset, (UINT32)end - configurationOffset);
    if (!describeConfiguration(configuration, configurationOffset, item))
        item.addError(ControllerMessages::TiConfigurationBlockHashInvalid, "configuration hash is invalid");
    // A hash of the whole firmware belongs to it only if it is right
    if (end < (UINT64)data.size()) {
        const ItemRange firmware = { 0, (UINT32)end };
        const ItemRange firmwareHash = { (UINT32)end, SHA256_HASH_SIZE };
        item.addHash(TCG_HASH_ALGORITHM_ID_SHA256, true, firmware, firmwareHash);
        item.info.result("Firmware hash", true);
    }
    addControllerFirmware(context, data, localOffset, parent, item);
    return U_SUCCESS;
}
