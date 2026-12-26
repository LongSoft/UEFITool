/* lenovo_tpm_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the firmware for the TPM chip in the flash of ThinkPads, called through the table of formats.
 */

#include "lenovo_tpm_firmware.h"

#include <cstring>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// Capital letters with a zero behind them
static bool isMaker(const char (&maker)[LENOVO_TPM_MAKER_LETTERS + 1])
{
    for (int i = 0; i < LENOVO_TPM_MAKER_LETTERS; i++) {
        if (maker[i] < 'A' || maker[i] > 'Z')
            return false;
    }
    return maker[LENOVO_TPM_MAKER_LETTERS] == '\0';
}

UINT32 lenovoTpmFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    LENOVO_TPM_FIRMWARE_HEADER header;
    if (!reader.read(offset, header)
        || header.Signature != LENOVO_TPM_FIRMWARE_SIGNATURE
        || header.Revision != LENOVO_TPM_FIRMWARE_REVISION
        || !isMaker(header.Maker))
        return 0;
    const UINT64 size = (UINT64)LENOVO_TPM_FIRMWARE_HEADER_SIZE + header.DataSize;
    const UINT32 blank = LENOVO_TPM_FIRMWARE_HEADER_SIZE - sizeof(header);
    if (header.DataSize == 0
        || !reader.fits(offset, size)
        || !isFilledWith(reader, (UINT64)offset + sizeof(header), blank, ERASED_BYTE))
        return 0;
    return (UINT32)size;
}

// The makers whose version numbers are known, with the bits of the build that the last of the four numbers has
struct TpmMaker {
    const char* letters;
    const char* name;
    UINT8 lastNumberBits;
};

static const TpmMaker tpmMakers[] = {
    { "IFX", "Infineon", 8 },
    { "NTC", "Nuvoton", 16 },
};

static const TpmMaker* findTpmMaker(const char* letters)
{
    for (const TpmMaker & maker : tpmMakers) {
        if (strcmp(maker.letters, letters) == 0)
            return &maker;
    }
    return NULL;
}

USTATUS parseLenovoTpmFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                               const UModelIndex & parent)
{
    LENOVO_TPM_FIRMWARE_HEADER header;
    if (!ByteReader(data).read(0, header) || !isMaker(header.Maker))
        return U_INVALID_PARAMETER;

    const TpmMaker* const maker = findTpmMaker(header.Maker);
    const char* const makerName = maker ? maker->name : header.Maker;
    const UString name(makerName);
    UString version = usprintf("%u.%u", (UINT32)header.VersionMajor, (UINT32)header.VersionMinor);
    if (maker) {
        const UINT32 lastNumber = header.VersionBuild & ((1U << maker->lastNumberBits) - 1);
        version += usprintf(".%u.%u", header.VersionBuild >> maker->lastNumberBits, lastNumber);
    }

    ItemInfo info;
    info.text("TPM maker", name);
    info.text("Firmware version", version);
    if (!maker)
        info.hex("Build", header.VersionBuild);
    const int headerSize = LENOVO_TPM_FIRMWARE_HEADER_SIZE;
    context.model->addItem(localOffset, Types::LenovoTpmFirmware, 0, UString("Lenovo TPM firmware"),
                           name + UString(" ") + version, info.toString(), data.left(headerSize),
                           data.mid(headerSize), UByteArray(), parent);
    return U_SUCCESS;
}
