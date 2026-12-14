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
#include "generated/kaitai_ami_nvar.h"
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

USTATUS NvramParser::parseNvarStore(const UModelIndex & index, const bool probe, const UINT32 areaOffset,
                                    const UINT32 areaSize)
{
    if (!ffsParser->nvramMeFitParsing)
        return U_SUCCESS;

    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // A part of the body is parsed as a store of its own, with its entries at their offsets from the start of
    // the item. The GUID store that ends a whole store is out of its reach
    const bool area = areaSize != UINT32_MAX;
    const UByteArray body = model->wholeBody(index);
    UByteArray nvar = area ? body.mid(areaOffset, areaSize) : body;
    const ByteReader reader(nvar);

    // Nothing to parse in an empty store
    if (nvar.isEmpty())
        return probe ? U_STORES_NOT_FOUND : U_SUCCESS;

    // End of the last entry added to the tree, Kaitai instances are lazy and can fail after that
    UINT32 parsedSize = 0;
    const UINT32 localOffset = model->headerSize(index) + areaOffset;
    const int firstRow = model->rowCount(index);
    try {
        umemstream is(nvar.constData(), nvar.size());
        kaitai::kstream ks(&is);
        kaitai_ami_nvar_t parsed(&ks);

        UINT16 guidsInStore = 0;
        UINT32 currentEntryIndex = 0;
        for (const auto & entry : *parsed.entries()) {
            UINT8 subtype = Subtypes::FullNvarEntry;
            UString name;
            UString text;
            UString guid;
            UByteArray header;
            UByteArray body;
            UByteArray tail;

            // This is a terminating entry, needs special processing
            if (entry->_is_null_signature_rest()) {
                UINT32 guidAreaSize = guidsInStore * sizeof(EFI_GUID);
                // The GUIDs referenced by entries are at the very end, a broken store can reference more than fit
                const UINT32 restSize = (UINT32)nvar.size() - entry->offset();
                if (guidAreaSize > restSize) {
                    ffsParser->msgError(
                        NvarMessages::GuidStoreTooBig,
                        usprintf("GUID store with %u GUIDs doesn't fit into the rest of the NVAR store, "
                                 "ignored",
                                 guidsInStore),
                        index);
                    guidAreaSize = 0;
                }
                UINT32 unparsedSize = restSize - guidAreaSize;

                // Check if the data left is a free space or a padding
                UByteArray padding = nvar.mid(entry->offset(), unparsedSize);

                if (isUniformByte(padding, NVRAM_ERASED_BYTE)) { // Free space
                    if (probe && nvar.size() == padding.size())
                        return U_STORES_NOT_FOUND;
                    // Add tree item
                    model->addItem(localOffset + entry->offset(), Types::FreeSpace, 0, UString("Free space"),
                                   UString(), UString(), UByteArray(), padding, UByteArray(), Fixed, index);
                }
                else {
                    // Nothing is parsed yet, but the file is not empty
                    if (entry->offset() == 0) {
                        if (!probe)
                            ffsParser->msgError(NvarMessages::FileUnreadable,
                                                UString("File can't be parsed as NVAR variable store"), index);
                        return U_INVALID_FILE;
                    }

                    // Add tree item
                    addPadding(model, localOffset + entry->offset(), padding, index);
                }

                // Add GUID store area
                if (guidAreaSize > 0) {
                    UByteArray guidArea = nvar.right(guidAreaSize);
                    // Get info
                    name = UString("GUID store");
                    UString info = usprintf("GUIDs in store: %u", guidsInStore);
                    // Add tree item
                    model->addItem((UINT32)(localOffset + entry->offset() + padding.size()), Types::NvarGuidStore,
                                   0, name, UString(), info, UByteArray(), guidArea, UByteArray(), Fixed, index);
                }

                return U_SUCCESS;
            }

            // This is a normal entry
            const auto entry_body = entry->body();

            // Set default next to predefined last value
            NVAR_ENTRY_RECORD entryRecord = { };
            entryRecord.emptyByte = NVRAM_ERASED_BYTE;
            entryRecord.next = 0xFFFFFF;
            entryRecord.isValid = TRUE;

            // Check for invalid entry
            if (!entry->attributes()->valid()) {
                subtype = Subtypes::InvalidNvarEntry;
                name = UString("Invalid");
                entryRecord.isValid = FALSE;
                goto processing_done;
            }

            // Check for link entry
            if (entry->next() != 0xFFFFFF) {
                subtype = Subtypes::LinkNvarEntry;
                entryRecord.next = (UINT32)entry->next();
            }

            // Check for data-only entry (nameless and GUIDless entry or link)
            if (entry->attributes()->data_only()) {
                // Search backwards for a previous entry with a link to this variable
                UModelIndex prevEntryIndex;
                if (currentEntryIndex > 0) {
                    for (UINT32 i = currentEntryIndex; i-- > 0;) {
                        const auto & previousEntry = parsed.entries()->at(i);

                        if (previousEntry == entry)
                            break;

                        if ((UINT32)previousEntry->next() + (UINT32)previousEntry->offset()
                            == (UINT32)entry->offset()) { // Previous link is present and valid
                            prevEntryIndex = model->index(firstRow + (int)i, 0, index);
                            // Make sure that we are linking to a valid entry
                            NVAR_ENTRY_RECORD previousRecord;
                            if (!model->record(prevEntryIndex, previousRecord) || !previousRecord.isValid) {
                                prevEntryIndex = UModelIndex();
                            }
                            break;
                        }
                    }
                }
                // Check if the link is valid
                if (prevEntryIndex.isValid()) {
                    // Use the name and text of the previous entry
                    name = model->name(prevEntryIndex);
                    text = model->text(prevEntryIndex);

                    if (entry->next() == 0xFFFFFF)
                        subtype = Subtypes::DataNvarEntry;
                }
                else {
                    subtype = Subtypes::InvalidLinkNvarEntry;
                    name = UString("InvalidLink");
                    entryRecord.isValid = FALSE;
                }
                goto processing_done;
            }

            // Obtain text
            if (!entry_body->_is_null_ascii_name()) {
                text = uFromLatin1(entry_body->ascii_name().c_str(), entry_body->ascii_name().size());
            }
            else if (!entry_body->_is_null_ucs2_name()) {
                UByteArray temp;
                for (const auto & ch : *entry_body->ucs2_name()->ucs2_chars()) {
                    temp += UByteArray(reinterpret_cast<const char*>(&ch), sizeof(ch));
                }
                text = uFromUcs2(temp.constData(), temp.size());
            }

            // Obtain GUID
            if (!entry_body->_is_null_guid()) { // GUID is stored in the entry itself
                const EFI_GUID g = *reinterpret_cast<const EFI_GUID*>(entry_body->guid().c_str());
                name = guidToUString(g);
                guid = guidToUString(g, false);
            }
            else { // GUID is stored in GUID store at the end of the NVAR store
                // Grow the GUID store if needed
                if (guidsInStore < entry_body->guid_index() + 1)
                    guidsInStore = entry_body->guid_index() + 1;

                // The list begins at the end of the store and goes backwards
                const UINT64 guidOffset = (UINT64)sizeof(EFI_GUID) * (entry_body->guid_index() + 1);
                EFI_GUID g;
                if (area || guidOffset > reader.size() || !reader.read(reader.size() - guidOffset, g))
                    goto processing_done;
                name = guidToUString(g);
                guid = guidToUString(g, false);
            }

        processing_done:
            // This feels hacky, but I haven't found a way to ask Kaitai for raw bytes
            header = nvar.mid(entry->offset(), sizeof(NVAR_ENTRY_HEADER) + entry_body->data_start_offset());
            body = nvar.mid(entry->offset() + sizeof(NVAR_ENTRY_HEADER) + entry_body->data_start_offset(),
                            entry_body->data_size());
            tail = nvar.mid(entry->end_offset() - entry_body->extended_header_size(),
                            entry_body->extended_header_size());

            // Add GUID info for valid entries
            UString info;
            if (!guid.isEmpty())
                info += UString("Variable GUID: ") + guid + "\n";

            // Add GUID index information
            if (!entry_body->_is_null_guid_index())
                info += usprintf("GUID index: %u\n", entry_body->guid_index());

            // Add attributes info, after the lines above, which end in a line break, as the model's own do
            // Kaitai has parsed the entry from these bytes, so the read can't fail
            NVAR_ENTRY_HEADER entryHeader = { };
            (void)reader.read(entry->offset(), entryHeader);
            info += nvarAttributesInfo(entryHeader.Attributes).lines();

            // Add next node info
            if (entry->next() != 0xFFFFFF)
                info +=
                    usprintf("\nNext node at offset: %Xh", localOffset + entry->offset() + (UINT32)entry->next());

            // Add extended header info
            if (entry_body->extended_header_size() > 0) {
                info += usprintf("\nExtended header size: %Xh (%u)", entry_body->extended_header_size(),
                                 entry_body->extended_header_size());

                const UINT8 extendedAttributes = *tail.constData();
                info += nvarExtendedAttributesInfo(extendedAttributes).below();

                // Add checksum
                if (!entry_body->_is_null_extended_header_checksum()) {
                    UINT8 calculatedChecksum = 0;
                    UByteArray wholeBody = body + tail;

                    // Include entry body
                    const UINT8* start = reinterpret_cast<const UINT8*>(wholeBody.constData());
                    for (const UINT8* p = start; p < start + wholeBody.size(); p++) {
                        calculatedChecksum += *p;
                    }
                    // Include entry size and flags
                    start = reinterpret_cast<const UINT8*>(&entryHeader.Size);
                    for (const UINT8* p = start; p < start + sizeof(UINT16); p++) {
                        calculatedChecksum += *p;
                    }
                    // Include entry attributes
                    calculatedChecksum += entryHeader.Attributes;
                    // The sum includes the stored checksum, so a valid entry sums to zero and the right checksum
                    // is the stored one less the sum
                    const UINT8 storedChecksum = entry_body->extended_header_checksum();
                    info += usprintf("\nChecksum: %02Xh", storedChecksum)
                        + (calculatedChecksum ? usprintf(", invalid, should be %02Xh",
                                                         (UINT8)(storedChecksum - calculatedChecksum))
                                              : UString(", valid"));
                }

                // Add timestamp
                if (!entry_body->_is_null_extended_header_timestamp())
                    info += usprintf("\nTimestamp: %" PRIX64 "h", entry_body->extended_header_timestamp());

                // Add hash
                if (!entry_body->_is_null_extended_header_hash()) {
                    UByteArray hash = UByteArray(entry_body->extended_header_hash().c_str(),
                                                 (UINT32)entry_body->extended_header_hash().size());
                    info += UString("\nHash: ") + UString(hash.toHex().constData());
                }
            }

            // Add tree item
            UModelIndex varIndex = model->addItem(localOffset + entry->offset(), Types::NvarEntry, subtype, name,
                                                  text, info, header, body, tail, Fixed, index);
            parsedSize = (UINT32)entry->offset() + model->fullSize(varIndex);
            currentEntryIndex++;

            // Add the entry's record
            model->addRecord(varIndex, entryRecord);

            // Try parsing the entry data as NVAR storage if it begins with NVAR signature
            UINT32 signature = 0;
            if ((subtype == Subtypes::DataNvarEntry || subtype == Subtypes::FullNvarEntry)
                && ByteReader(body).read(0, signature)
                && signature == NVRAM_NVAR_ENTRY_SIGNATURE)
                (void)parseNvarStore(varIndex);
        }
    }
    catch (...) {
        if (!probe)
            ffsParser->msgError(NvarMessages::StoreUnreadable,
                                usprintf("Unable to parse AMI NVAR storage: %s", exceptionReason().c_str()),
                                index);
        // Entries added before the failure stay, the rest of the store becomes padding
        if (parsedSize > 0 && parsedSize < (UINT32)nvar.size()) {
            UByteArray padding = nvar.mid(parsedSize);
            addPadding(model, localOffset + parsedSize, padding, index);
        }
        return U_INVALID_STORE;
    }

    return U_SUCCESS;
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
