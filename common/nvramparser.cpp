/* nvramparser.cpp

 Copyright (c) 2016, Nikolaj Schlej. All rights reserved.

 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php.

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include <cstring>
#include <exception>
#include <ios>
#include <map>
#include <string>

#include "nvramparser.h"
#include "bytereader.h"
#include "messagenumbers.h"
#include "records.h"
#include "ustring.h"
#include "utility.h"
#include "nvram.h"
#include "ffs.h"
#include "formats/intel/intel_microcode.h"
#include "iteminfo.h"

#include "umemstream.h"
#include "kaitai/kaitaistream.h"
#include "formats/formats.h"

#ifndef MIN
#define MIN(x, y) (((x) < (y)) ? (x) : (y))
#endif

// Why a parser threw, for the message about a store that failed after its signature matched. Called in a catch
// block, it rethrows the exception to read it. Kaitai reads past the end through a failing stream, whose text
// differs between C++ libraries, so that reason gets a fixed text.
static std::string exceptionReason()
{
    try {
        throw;
    }
    catch (const std::ios_base::failure &) {
        return "unexpected end of data";
    }
    catch (const std::exception & e) {
        return e.what();
    }
    catch (...) {
        return "unknown error";
    }
}

USTATUS NvramParser::parseNvramVolumeBody(const UModelIndex & index)
{
    if (!ffsParser->nvramMeFitParsing)
        return U_SUCCESS;

    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    const UINT32 localOffset = model->headerSize(index);
    const UByteArray volumeBody = model->wholeBody(index);
    const UINT32 volumeBodySize = (UINT32)volumeBody.size();
    const ByteReader reader(volumeBody);

    // Iterate over all bytes inside the volume body, trying to parse every next byte offset by one of the known parsers
    UByteArray outerPadding;
    UINT32 previousStoreEndOffset = 0;
    // Between the stores of a volume lies other data, such as a FIT with the components it lists, which a raw area
    // is searched for
    const bool wholeVolume = model->type(index) == Types::Volume;
    auto addOuterPadding = [&]() {
        if (!wholeVolume
            || ffsParser->parseRawArea(index, previousStoreEndOffset, (UINT32)outerPadding.size())
                == U_STORES_NOT_FOUND) {
            addPadding(model, localOffset + previousStoreEndOffset, outerPadding, index);
        }
    };
    // Adds the bytes no parser claimed, and starts the next padding at the candidate's offset, so a candidate that
    // fails to parse later can't produce overlapping padding items
    auto flushOuterPadding = [&](const UINT32 candidateOffset) {
        if (!outerPadding.isEmpty()) {
            addOuterPadding();
            outerPadding.clear();
        }
        previousStoreEndOffset = candidateOffset;
    };
    const bool isInFdcStore = model->type(index) == Types::FdcStore;
    RawAreaSearch search(*ffsParser, volumeBody, index);
    search.dataOffset = localOffset;
    RawAreaItem found;
    for (UINT32 storeOffset = 0; storeOffset < volumeBodySize; storeOffset++) {
        // An FDC store holds nothing but variable stores
        if (variableStoreFormats.find(search, storeOffset, storeOffset, found)
            || (!isInFdcStore && nvramFormats.find(search, storeOffset, storeOffset, found))) {
            flushOuterPadding(storeOffset);
            const UByteArray store = volumeBody.mid(storeOffset, found.size);
            if (found.format->parse(*ffsParser, store, localOffset + storeOffset, index) == U_SUCCESS) {
                storeOffset += found.size - 1;
                previousStoreEndOffset = storeOffset + 1;
                continue;
            }
        }
        if (isInFdcStore) {
            goto not_ffs_volume;
        }

        // Intel uCode
        try {
            INTEL_MICROCODE_HEADER ucodeHeader;
            const UINT32 storeSize = readIntelMicrocodeHeader(reader, storeOffset, ucodeHeader);
            if (storeSize == 0) {
                goto not_ucode;
            }

            // We still have enough data left to fit the whole update
            if (!reader.fits(storeOffset, storeSize)) {
                goto not_ucode;
            }

            // All checks passed, microcode found
            // Check if we need to add a padding before it
            flushOuterPadding(storeOffset);

            // Parse microcode header
            const UByteArray ucode = volumeBody.mid(storeOffset, storeSize);
            if (addIntelMicrocode(*ffsParser, ucode, localOffset + storeOffset, index)) {
                goto not_ucode;
            }

            storeOffset += storeSize - 1;
            previousStoreEndOffset = storeOffset + 1;
            continue;
        }
        catch (...) {
            ffsParser->msgError(NvramMessages::MicrocodeUnreadable,
                                usprintf("Microcode candidate at offset %Xh can't be parsed: %s",
                                         localOffset + storeOffset, exceptionReason().c_str()),
                                index);
        }
    not_ucode:
        // FFS volume
        try {
            // Check volume header candidate
            EFI_FIRMWARE_VOLUME_HEADER volumeHeader;
            if (!reader.read(storeOffset, volumeHeader) || volumeHeader.Signature != EFI_FV_SIGNATURE) {
                goto not_ffs_volume;
            }

            // The volume takes the length its header gives, which must hold the header, as in raw areas. Some
            // images start their boot block volume inside the NVRAM volume, so one running past the end of the
            // data is parsed as far as it goes, with its cut recorded for the builder
            if (volumeHeader.FvLength < sizeof(EFI_FIRMWARE_VOLUME_HEADER) + 2 * sizeof(EFI_FV_BLOCK_MAP_ENTRY)
                || volumeHeader.FvLength >= 0xFFFFFFFFULL) {
                goto not_ffs_volume;
            }
            const UINT32 restSize = volumeBodySize - storeOffset;
            const UINT32 cutSize =
                volumeHeader.FvLength > restSize ? (UINT32)(volumeHeader.FvLength - restSize) : 0;

            // All checks passed, volume found
            // Check if we need to add a padding before it
            flushOuterPadding(storeOffset);
            UByteArray volume = volumeBody.mid(storeOffset, (UINT32)volumeHeader.FvLength - cutSize);
            UModelIndex volumeIndex;
            if (U_SUCCESS != ffsParser->parseVolumeHeader(volume, localOffset + storeOffset, index, volumeIndex)) {
                goto not_ffs_volume;
            }
            if (cutSize > 0) {
                ffsParser->msgError(
                    NvramMessages::VolumeCutShort,
                    usprintf("Volume size stored in header %Xh is cut short by %Xh bytes at the end of the data",
                             restSize + cutSize, cutSize),
                    volumeIndex);
                VOLUME_CUT_RECORD cutRecord = { };
                cutRecord.cutSize = cutSize;
                model->addRecord(volumeIndex, cutRecord);
            }

            (VOID) ffsParser->parseVolumeBody(volumeIndex);
            UINT32 storeSize = (UINT32)(model->header(volumeIndex).size() + model->body(volumeIndex).size());

            storeOffset += storeSize - 1;
            previousStoreEndOffset = storeOffset + 1;
            continue;
        }
        catch (...) {
            ffsParser->msgError(NvramMessages::VolumeUnreadable,
                                usprintf("Volume candidate at offset %Xh can't be parsed: %s",
                                         localOffset + storeOffset, exceptionReason().c_str()),
                                index);
        }
    not_ffs_volume:
        // Padding
        if (storeOffset < volumeBodySize) {
            outerPadding += volumeBody.at(storeOffset);
        }
    }

    // An FDC store without any store inside stays a single item, otherwise its unparsed bytes are padding
    if (isInFdcStore && model->rowCount(index) == 0) {
        outerPadding.clear();
    }

    // Add padding at the very end
    if (!outerPadding.isEmpty()) {
        // Check that remaining unparsed bytes are actually empty
        if (isUniformByte(outerPadding, NVRAM_ERASED_BYTE)) {
            // Add tree item
            model->addItem(localOffset + previousStoreEndOffset, Types::FreeSpace, 0, UString("Free space"),
                           UString(), UString(), UByteArray(), outerPadding, UByteArray(), Fixed, index);
        }
        else {
            addOuterPadding();
        }
    }

    return U_SUCCESS;
}
