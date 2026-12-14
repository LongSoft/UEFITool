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
#include "intel_microcode.h"
#include "iteminfo.h"

#include "umemstream.h"
#include "kaitai/kaitaistream.h"
#include "generated/kaitai_ami_nvar.h"
#include "generated/kaitai_apple_sysf.h"
#include "generated/kaitai_edk2_vss.h"
#include "generated/kaitai_edk2_vss2.h"
#include "generated/kaitai_edk2_ftw.h"
#include "generated/kaitai_insyde_fdc.h"
#include "generated/kaitai_ms_slic_pubkey.h"
#include "generated/kaitai_ms_slic_marker.h"
#include "generated/kaitai_phoenix_flm.h"
#include "generated/kaitai_phoenix_evsa.h"

#ifndef MIN
#define MIN(x, y) (((x) < (y)) ? (x) : (y))
#endif

// Compares the bytes of a store candidate with a signature, without copying them into a new array
static bool bytesEqual(const void* bytes, const UByteArray & signature)
{
    return memcmp(bytes, signature.constData(), (size_t)signature.size()) == 0;
}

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

// A store header whose size was never written, with no variable after it, belongs to an unused store and is
// not worth a message: Insyde NVRAM volumes and Apple's second store hold many of them. A VSS store with a
// variable right after such a header is parsed anyway; anything else after one is lost, and the message says so.
static bool unusedStoreHeader(const ByteReader & reader, const UINT32 headerEnd, const UINT32 size)
{
    UINT16 next = 0;
    return size == 0xFFFFFFFF && (!reader.read(headerEnd, next) || next == 0xFFFF);
}

// Adds a Phoenix flash map that Kaitai has parsed from the store bytes, with an item for each entry
static void addPhoenixFlashMap(TreeModel* model, const UByteArray & store, const UINT32 offset,
                               kaitai_phoenix_flm_t & parsed, const UModelIndex & parent)
{
    const UByteArray header = store.left(sizeof(PHOENIX_FLASH_MAP_HEADER));
    const UByteArray body = store.mid(header.size());
    const UString info = usprintf("Entries: %u\nReserved: %08Xh", parsed.num_entries(), parsed.reserved());
    const UModelIndex headerIndex =
        model->addItem(offset, Types::PhoenixFlashMapStore, 0, UString("Phoenix SCT flash map"), UString(), info,
                       header, body, UByteArray(), Fixed, parent);

    UINT32 entryOffset = sizeof(PHOENIX_FLASH_MAP_HEADER);
    for (const auto & entry : *parsed.entries()) {
        UINT8 subtype;
        if (entry->data_type() == NVRAM_PHOENIX_FLASH_MAP_ENTRY_DATA_TYPE_VOLUME)
            subtype = Subtypes::VolumeFlashMapEntry;
        else if (entry->data_type() == NVRAM_PHOENIX_FLASH_MAP_ENTRY_DATA_TYPE_DATA_BLOCK)
            subtype = Subtypes::DataFlashMapEntry;
        else
            subtype = Subtypes::UnknownFlashMapEntry;

        // Kaitai parsed every entry from the store, so each one is there to read
        const UByteArray entryHeader = store.mid(entryOffset, sizeof(PHOENIX_FLASH_MAP_ENTRY));
        PHOENIX_FLASH_MAP_ENTRY rawEntry;
        if (!ByteReader(entryHeader).read(0, rawEntry))
            break;
        const UString entryInfo = usprintf("Data type: %04Xh\nEntry type: %04Xh\nSize: %08Xh\nOffset: %08Xh\n"
                                           "Physical address: %" PRIX64 "h",
                                           entry->data_type(), entry->entry_type(), entry->size(), entry->offset(),
                                           entry->physical_address());
        model->addItem(entryOffset, Types::PhoenixFlashMapEntry, subtype, guidToUString(rawEntry.Guid),
                       phoenixFlashMapGuidToUString(rawEntry.Guid), entryInfo, entryHeader, UByteArray(),
                       UByteArray(), Fixed, headerIndex);
        entryOffset += (UINT32)entryHeader.size();
    }
}

// Whether a VSS or VSS2 store ends with a trailer
template <typename HEADER>
static bool vssStoreTrailer(const ByteReader & reader, const UINT32 offset, const HEADER & header,
                            VSS_STORE_TRAILER & trailer)
{
    if ((header.Reserved1 >> 16) != sizeof(trailer) || header.Size <= sizeof(header) + sizeof(trailer))
        return false;

    return reader.read((UINT64)offset + header.Size - sizeof(trailer), trailer)
        && trailer.Signature == NVRAM_VSS_TRAILER_SIGNATURE
        && trailer.Size == sizeof(trailer);
}

// The info lines of a trailer, to add below those of its store
static UString vssTrailerInfo(const VSS_STORE_TRAILER & trailer)
{
    UString data;
    for (size_t i = 0; i < sizeof(trailer.Data); i++)
        data += usprintf("%02X", trailer.Data[i]);
    ItemInfo info;
    info.text("Trailer", "$EVS");
    info.text("Trailer data", data);
    return info.below();
}

// The size of a VSS variable, header, name and data, as the VSS store parser adds it to the tree
static UINT32 vssVariableSize(kaitai_edk2_vss_t::vss_variable_t* variable)
{
    if (variable->is_intel_legacy())
        return variable->len_total();
    if (variable->is_auth())
        return variable->len_auth_header() + variable->len_name_auth() + variable->len_data_auth();
    if (!variable->_is_null_apple_data_crc32())
        return variable->len_apple_header() + variable->len_name() + variable->len_data();
    return variable->len_standard_header() + variable->len_name() + variable->len_data();
}

// Phoenix firmware can keep a copy of its flash map in an NVRAM variable; it shows the same layout as a map
// stored in flash, so it gets the same items
void NvramParser::parsePhoenixFlashMapVariable(const UModelIndex & index)
{
    const UByteArray data = model->body(index);
    PHOENIX_FLASH_MAP_HEADER flashMapHeader;
    if (!ByteReader(data).read(0, flashMapHeader)
        || !bytesEqual(flashMapHeader.Signature, NVRAM_PHOENIX_FLASH_MAP_SIGNATURE)
        || flashMapHeader.NumEntries > NVRAM_PHOENIX_FLASH_MAP_MAX_ENTRIES)
        return;

    // The entries can claim more space than the variable holds, and Kaitai reports a shortfall
    const UINT32 claimedSize =
        sizeof(PHOENIX_FLASH_MAP_HEADER) + flashMapHeader.NumEntries * sizeof(PHOENIX_FLASH_MAP_ENTRY);
    const UINT32 storeSize = MIN((UINT32)data.size(), claimedSize);
    const UINT32 headerSize = (UINT32)model->header(index).size();
    try {
        umemstream is(data.constData(), storeSize);
        kaitai::kstream ks(&is);
        kaitai_phoenix_flm_t parsed(&ks);
        addPhoenixFlashMap(model, data.left(storeSize), headerSize, parsed, index);
        if (storeSize < (UINT32)data.size())
            addPadding(model, headerSize + storeSize, data.mid(storeSize), index);
    }
    catch (...) {
        ffsParser->msgError(
            PhoenixMessages::FlashMapVariableUnreadable,
            usprintf("Phoenix SCT flash map in variable data can't be parsed: %s", exceptionReason().c_str()),
            index);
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
                for (const LE_UINT16 ch : *entry_body->ucs2_name()->ucs2_chars()) {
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

// The checksum of an FTW header, made before it and the two bits of the state are written: the firmware takes them
// as FFh and 1 whatever erase polarity the volume states. Both kinds of header have these fields at one place
static UINT32 ftwHeaderChecksum(UByteArray header)
{
    EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER32* fields =
        reinterpret_cast<EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER32*>(header.data());
    fields->Crc = 0xFFFFFFFF;
    fields->State |= EFI_FAULT_TOLERANT_WORKING_BLOCK_VALID | EFI_FAULT_TOLERANT_WORKING_BLOCK_INVALID;
    return (UINT32)crc32(0, reinterpret_cast<const UINT8*>(header.constData()), (uInt)header.size());
}

// Firmware can write the 64-bit header of an FTW store over the 32-bit one it came with, without an erase. Flash
// then keeps the bits that are set in both checksums. Chance doesn't: 32 bits have to agree
static bool writtenOverFtwHeader32(const UByteArray & header, const UINT64 queueSize, const UINT32 storedCrc)
{
    if (header.size() != sizeof(EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER64))
        return false;
    UByteArray header32 = header.left(sizeof(EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER32));
    reinterpret_cast<EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER32*>(header32.data())->WriteQueueSize =
        (UINT32)(queueSize + header.size() - header32.size());
    return storedCrc == (ftwHeaderChecksum(header) & ftwHeaderChecksum(header32));
}

static UString ftwStateToUString(const UINT8 state)
{
    if (!(state & EFI_FAULT_TOLERANT_WORKING_BLOCK_INVALID))
        return UString("marked as invalid");
    return state & EFI_FAULT_TOLERANT_WORKING_BLOCK_VALID ? UString("not valid yet") : UString("valid");
}

USTATUS NvramParser::parseNvramVolumeBody(const UModelIndex & index, const UINT32 fdcStoreSizeOverride,
                                          const UINT32 areaOffset, const UINT32 areaSize)
{
    if (!ffsParser->nvramMeFitParsing)
        return U_SUCCESS;

    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Get local offset, items of a part of the body are at their offset from the start of the item
    const UINT32 localOffset = model->headerSize(index) + areaOffset;

    // Get item data
    const UByteArray wholeBody = model->wholeBody(index);
    UByteArray volumeBody = areaSize ? wholeBody.mid(areaOffset, areaSize) : wholeBody;
    const UINT32 volumeBodySize = (UINT32)volumeBody.size();
    const ByteReader reader(volumeBody);

    // Iterate over all bytes inside the volume body, trying to parse every next byte offset by one of the known parsers
    UByteArray outerPadding;
    UINT32 previousStoreEndOffset = 0;
    // Between the stores of a volume lies other data, such as a FIT with the components it lists, which a raw area
    // is searched for. A raw area calls this function for the stores it finds, so a part of a body isn't searched
    const bool wholeVolume = areaSize == 0 && model->type(index) == Types::Volume;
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
    // Declared once and cleared for every offset, as constructing them for every byte of the volume is slow
    UString name, text, info;
    UByteArray header, body;
    for (UINT32 storeOffset = 0; storeOffset < volumeBodySize; storeOffset++) {
        name.clear();
        text.clear();
        info.clear();
        header.clear();
        body.clear();

        // VSS
        try {
            VSS_VARIABLE_STORE_HEADER storeHeader;
            if (!reader.read(storeOffset, storeHeader)) {
                // No need to parse further, the rest of the volume is too small
                goto not_vss;
            }

            // Perform initial sanity check
            if ((storeHeader.Signature != NVRAM_VSS_STORE_SIGNATURE
                 && storeHeader.Signature != NVRAM_APPLE_SVS_STORE_SIGNATURE
                 && storeHeader.Signature != NVRAM_APPLE_NSS_STORE_SIGNATURE)
                || storeHeader.Format != NVRAM_VSS_VARIABLE_STORE_FORMATTED) {
                // No need to parse further, not a VSS store
                goto not_vss;
            }
            // A store whose size runs past the volume fails to parse below and stays unparsed, with a message;
            // the copy is cut only to stay in the data, and for the stores whose size is taken from the room left
            UINT32 storeSize = MIN(volumeBodySize - storeOffset, (UINT32)storeHeader.Size);

            // This copy is required for possible FDC workaround
            UByteArray vss = volumeBody.mid(storeOffset, storeSize);

            // Inside an FDC store, a VSS store takes the size left in it when its own size was never written, or
            // is the size of the main store it was copied from, which the FDC store doesn't hold
            UINT32 originalStoreSize = 0;
            bool fdcHeaderSizeOverrideRequired =
                (fdcStoreSizeOverride > 0
                 && storeHeader.Signature == NVRAM_VSS_STORE_SIGNATURE
                 && (storeHeader.Size == 0xFFFFFFFF || storeHeader.Size > storeSize));
            // Outside an FDC store, a store whose size was never written but has a variable right after its
            // header, as Insyde NVRAM volumes have it, is parsed over the rest of the volume and cut after its
            // free space
            UINT16 firstVariableStartId = 0;
            const bool unsizedStore = !fdcHeaderSizeOverrideRequired
                && storeHeader.Size == 0xFFFFFFFF
                && reader.read(storeOffset + sizeof(storeHeader), firstVariableStartId)
                && firstVariableStartId == NVRAM_VSS_VARIABLE_START_ID;
            // A size that was never written, or can't hold the header, leaves no store to parse
            if (!fdcHeaderSizeOverrideRequired
                && !unsizedStore
                && (storeHeader.Size <= sizeof(VSS_VARIABLE_STORE_HEADER) || storeHeader.Size == 0xFFFFFFFF)) {
                if (!unusedStoreHeader(reader, storeOffset + sizeof(storeHeader), storeHeader.Size))
                    ffsParser->msgError(VssMessages::SizeInvalid,
                                        usprintf("VSS store candidate at offset %Xh has invalid size %Xh, skipped",
                                                 localOffset + storeOffset, storeHeader.Size),
                                        index);
                goto not_vss;
            }
            // The variables end where the trailer starts
            VSS_STORE_TRAILER trailer;
            const bool hasTrailer = !fdcHeaderSizeOverrideRequired
                && !unsizedStore
                && vssStoreTrailer(reader, storeOffset, storeHeader, trailer);
            const bool sizeOverrideRequired = fdcHeaderSizeOverrideRequired || unsizedStore || hasTrailer;
            if (sizeOverrideRequired) {
                VSS_VARIABLE_STORE_HEADER* vssHeader = reinterpret_cast<VSS_VARIABLE_STORE_HEADER*>(vss.data());
                originalStoreSize = vssHeader->Size;
                vssHeader->Size = storeSize;
                if (hasTrailer)
                    vssHeader->Size -= (UINT32)sizeof(trailer);
            }

            // Try parsing VSS store candidate
            umemstream is(vss.constData(), vss.size());
            kaitai::kstream ks(&is);
            kaitai_edk2_vss_t parsed(&ks);

            // Restore original store size, if needed
            if (sizeOverrideRequired) {
                VSS_VARIABLE_STORE_HEADER* vssHeader = reinterpret_cast<VSS_VARIABLE_STORE_HEADER*>(vss.data());
                vssHeader->Size = originalStoreSize;
            }

            // An unsized store ends with the empty bytes after its variables, where the next store starts
            if (unsizedStore) {
                storeSize = parsed.len_vss_store_header();
                for (const auto & variable : *parsed.body()->variables()) {
                    if (variable->_is_null_signature_last())
                        break;
                    storeSize += vssVariableSize(variable.get());
                }
                while (storeSize < (UINT32)vss.size() && (UINT8)vss.at(storeSize) == NVRAM_ERASED_BYTE)
                    storeSize++;
            }

            // VSS store at current offset parsed correctly
            // Check if we need to add a padding before it
            flushOuterPadding(storeOffset);

            // Construct header and body
            UINT32 variablesEnd = storeSize;
            if (hasTrailer)
                variablesEnd -= (UINT32)sizeof(trailer);
            header = vss.left(parsed.len_vss_store_header());
            body = vss.mid(header.size(), variablesEnd - header.size());

            // Add info
            if (parsed.signature() == NVRAM_APPLE_SVS_STORE_SIGNATURE) {
                name = UString("Apple SVS store");
            }
            else if (parsed.signature() == NVRAM_APPLE_NSS_STORE_SIGNATURE) {
                name = UString("Apple NSS store");
            }
            else {
                name = UString("VSS store");
            }

            info = usprintf("Format: %02Xh\nState: %02Xh\nReserved: %02Xh\nReserved1: %04Xh", parsed.format(),
                            parsed.state(), parsed.reserved(), parsed.reserved1());
            if (hasTrailer)
                info += vssTrailerInfo(trailer);

            // Add header tree item
            UModelIndex headerIndex =
                model->addItem(localOffset + storeOffset, Types::VssStore, 0, name, UString(), info, header, body,
                               vss.mid(variablesEnd, storeSize - variablesEnd), Fixed, index);

            // Add variables
            UINT32 entryOffset = parsed.len_vss_store_header();
            for (const auto & variable : *parsed.body()->variables()) {
                UINT8 subtype;

                // This is the terminating entry, needs special processing
                if (variable->_is_null_signature_last()) {
                    // Add free space or padding after all variables, if needed
                    if (entryOffset < variablesEnd) {
                        UByteArray freeSpace = vss.mid(entryOffset, variablesEnd - entryOffset);
                        // Check that remaining unparsed bytes are actually empty
                        if (isUniformByte(freeSpace, NVRAM_ERASED_BYTE)) { // Free space
                            // Add tree item
                            model->addItem(entryOffset, Types::FreeSpace, 0, UString("Free space"), UString(),
                                           UString(), UByteArray(), freeSpace, UByteArray(), Fixed, headerIndex);
                        }
                        else {
                            // Add tree item
                            addPadding(model, entryOffset, freeSpace, headerIndex);
                        }
                    }
                    break;
                }

                // This is a normal entry
                UINT32 variableSize;
                if (variable->is_intel_legacy()) { // Intel legacy
                    subtype = Subtypes::IntelVssEntry;
                    // Needs some additional parsing of variable->intel_legacy_data to separate the name from the value
                    text = uFromUcs2(variable->intel_legacy_data().c_str(), variable->intel_legacy_data().size());
                    UINT32 textLengthInBytes = (UINT32)text.length() * 2 + 2;
                    header = vss.mid(entryOffset, variable->len_intel_legacy_header() + textLengthInBytes);
                    body =
                        vss.mid(entryOffset + header.size(),
                                variable->len_total() - variable->len_intel_legacy_header() - textLengthInBytes);
                    variableSize = (UINT32)(header.size() + body.size());
                    const EFI_GUID variableGuid =
                        *reinterpret_cast<const EFI_GUID*>(variable->vendor_guid().c_str());
                    name = guidToUString(variableGuid);
                    info = UString("Variable GUID: ") + guidToUString(variableGuid, false) + "\n";
                }
                else if (variable->is_auth()) { // Authenticated
                    subtype = Subtypes::AuthVssEntry;
                    header = vss.mid(entryOffset, variable->len_auth_header() + variable->len_name_auth());
                    body = vss.mid(entryOffset + header.size(), variable->len_data_auth());
                    variableSize = (UINT32)(header.size() + body.size());
                    const EFI_GUID variableGuid =
                        *reinterpret_cast<const EFI_GUID*>(variable->vendor_guid().c_str());
                    name = guidToUString(variableGuid);
                    text = uFromUcs2(variable->name_auth().c_str(), variable->name_auth().size());
                    info = UString("Variable GUID: ") + guidToUString(variableGuid, false) + "\n";
                }
                else if (!variable->_is_null_apple_data_crc32()) { // Apple CRC32
                    subtype = Subtypes::AppleVssEntry;
                    header = vss.mid(entryOffset, variable->len_apple_header() + variable->len_name());
                    body = vss.mid(entryOffset + header.size(), variable->len_data());
                    variableSize = (UINT32)(header.size() + body.size());
                    const EFI_GUID variableGuid =
                        *reinterpret_cast<const EFI_GUID*>(variable->vendor_guid().c_str());
                    name = guidToUString(variableGuid);
                    text = uFromUcs2(variable->name().c_str(), variable->name().size());
                    info = UString("Variable GUID: ") + guidToUString(variableGuid, false) + "\n";
                }
                else { // Standard
                    subtype = Subtypes::StandardVssEntry;
                    header = vss.mid(entryOffset, variable->len_standard_header() + variable->len_name());
                    body = vss.mid(entryOffset + header.size(), variable->len_data());
                    variableSize = (UINT32)(header.size() + body.size());
                    const EFI_GUID variableGuid =
                        *reinterpret_cast<const EFI_GUID*>(variable->vendor_guid().c_str());
                    name = guidToUString(variableGuid);
                    text = uFromUcs2(variable->name().c_str(), variable->name().size());
                    info = UString("Variable GUID: ") + guidToUString(variableGuid, false) + "\n";
                }

                // Override variable type to Invalid, if needed
                if (!variable->is_valid()) {
                    subtype = Subtypes::InvalidVssEntry;
                    name = UString("Invalid");
                    text.clear();
                }

                const UINT32 variableAttributes = variable->attributes()->non_volatile()
                    + (variable->attributes()->boot_service() << 1)
                    + (variable->attributes()->runtime() << 2)
                    + (variable->attributes()->hw_error_record() << 3)
                    + (variable->attributes()->auth_write() << 4)
                    + (variable->attributes()->time_based_auth() << 5)
                    + (variable->attributes()->append_write() << 6)
                    + (UINT32)(variable->attributes()->reserved() << 7)
                    + (UINT32)(variable->attributes()->apple_data_checksum() << 31);

                // Add generic info
                ItemInfo fields;
                fields.hex("State", variable->state(), 2);
                fields.hex("Reserved", variable->reserved(), 2);
                fields.add(vssAttributesInfo(variableAttributes));
                info += fields.lines();

                // Add specific info
                if (variable->is_auth()) {
                    UINT64 monotonicCounter = (UINT64)variable->len_name() + ((UINT64)variable->len_data() << 32);
                    info += usprintf("\nMonotonic counter: %" PRIX64 "h\nTimestamp: ", monotonicCounter)
                        + efiTimeToUString(*reinterpret_cast<const EFI_TIME*>(variable->timestamp().c_str()))
                        + usprintf("\nPublic key index: %u", variable->pubkey_index());
                }
                else if (!variable->_is_null_apple_data_crc32()) {
                    // Calculate CRC32 of the variable data
                    UINT32 calculatedCrc32 =
                        (UINT32)crc32(0, reinterpret_cast<const UINT8*>(body.constData()), (uInt)body.size());

                    info += usprintf("\nData checksum: %08Xh", variable->apple_data_crc32())
                        + (variable->apple_data_crc32() != calculatedCrc32
                               ? usprintf(", invalid, should be %08Xh", calculatedCrc32)
                               : UString(", valid"));
                }

                // Add tree item
                model->addItem(entryOffset, Types::VssEntry, subtype, name, text, info, header, body, UByteArray(),
                               Fixed, headerIndex);

                entryOffset += variableSize;
            }

            storeOffset += storeSize - 1;
            previousStoreEndOffset = storeOffset + 1;
            continue;
        }
        catch (...) {
            ffsParser->msgError(VssMessages::Unreadable,
                                usprintf("VSS store candidate at offset %Xh can't be parsed: %s",
                                         localOffset + storeOffset, exceptionReason().c_str()),
                                index);
        }
    not_vss:
        // VSS2
        try {
            VSS2_VARIABLE_STORE_HEADER storeHeader;
            if (!reader.read(storeOffset, storeHeader)) {
                // No need to parse further, the rest of the volume is too small
                goto not_vss2;
            }

            // Perform initial sanity check
            const bool isFdcStore = bytesEqual(&storeHeader.Signature, NVRAM_FDC_STORE_GUID);

            if ((!bytesEqual(&storeHeader.Signature, NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID)
                 && !bytesEqual(&storeHeader.Signature, NVRAM_VSS2_STORE_GUID)
                 && !isFdcStore)
                || storeHeader.Format != NVRAM_VSS_VARIABLE_STORE_FORMATTED) {
                // No need to parse further, not a VSS2 store
                goto not_vss2;
            }
            UINT32 storeSize = MIN(volumeBodySize - storeOffset, (UINT32)storeHeader.Size);

            // This copy is required for possible FDC workaround
            UByteArray vss2 = volumeBody.mid(storeOffset, storeSize);

            // Inside an FDC store, a VSS2 store takes the size left in it, as a VSS store does
            UINT32 originalStoreSize = 0;
            bool fdcHeaderSizeOverrideRequired =
                (fdcStoreSizeOverride > 0
                 && isFdcStore
                 && (storeHeader.Size == 0xFFFFFFFF || storeHeader.Size > storeSize));
            // A size that was never written, or can't hold the header, leaves no store to parse
            if (!fdcHeaderSizeOverrideRequired
                && (storeHeader.Size <= sizeof(VSS2_VARIABLE_STORE_HEADER) || storeHeader.Size == 0xFFFFFFFF)) {
                if (!unusedStoreHeader(reader, storeOffset + sizeof(storeHeader), storeHeader.Size))
                    ffsParser->msgError(
                        VssMessages::Vss2SizeInvalid,
                        usprintf("VSS2 store candidate at offset %Xh has invalid size %Xh, skipped",
                                 localOffset + storeOffset, storeHeader.Size),
                        index);
                goto not_vss2;
            }
            // The variables end where the trailer starts
            VSS_STORE_TRAILER trailer;
            const bool hasTrailer =
                !fdcHeaderSizeOverrideRequired && vssStoreTrailer(reader, storeOffset, storeHeader, trailer);
            const UINT32 variablesEnd = storeSize - (hasTrailer ? (UINT32)sizeof(trailer) : 0);
            if (fdcHeaderSizeOverrideRequired || hasTrailer) {
                VSS2_VARIABLE_STORE_HEADER* vss2Header =
                    reinterpret_cast<VSS2_VARIABLE_STORE_HEADER*>(vss2.data());
                originalStoreSize = vss2Header->Size;
                vss2Header->Size = variablesEnd;
            }

            // Try parsing VSS store candidate
            umemstream is(vss2.constData(), vss2.size());
            kaitai::kstream ks(&is);
            kaitai_edk2_vss2_t parsed(&ks);

            // Restore original store size, if needed
            if (fdcHeaderSizeOverrideRequired || hasTrailer) {
                VSS2_VARIABLE_STORE_HEADER* vss2Header =
                    reinterpret_cast<VSS2_VARIABLE_STORE_HEADER*>(vss2.data());
                vss2Header->Size = originalStoreSize;
            }

            // VSS2 store at current offset parsed correctly
            // Check if we need to add a padding before it
            flushOuterPadding(storeOffset);

            // Construct header and body
            header = vss2.left(parsed.len_vss2_store_header());
            body = vss2.mid(header.size(), variablesEnd - header.size());

            // Add info
            name = UString("VSS2 store");
            info = usprintf("Format: %02Xh\nState: %02Xh\nReserved: %02Xh\nReserved1: %04Xh", parsed.format(),
                            parsed.state(), parsed.reserved(), parsed.reserved1());
            if (hasTrailer)
                info += vssTrailerInfo(trailer);

            // Add header tree item
            UModelIndex headerIndex =
                model->addItem(localOffset + storeOffset, Types::Vss2Store, 0, name, UString(), info, header, body,
                               vss2.mid(variablesEnd), Fixed, index);

            // Add variables
            UINT32 entryOffset = parsed.len_vss2_store_header();
            for (const auto & variable : *parsed.body()->variables()) {
                UINT8 subtype;

                // This is the terminating entry, needs special processing
                if (variable->_is_null_signature_last()) {
                    // Add free space or padding after all variables, if needed
                    if (entryOffset < variablesEnd) {
                        UByteArray freeSpace = vss2.mid(entryOffset, variablesEnd - entryOffset);

                        // Check that remaining unparsed bytes are actually empty
                        if (isUniformByte(freeSpace, NVRAM_ERASED_BYTE)) { // Free space
                            // Add tree item
                            model->addItem(entryOffset, Types::FreeSpace, 0, UString("Free space"), UString(),
                                           UString(), UByteArray(), freeSpace, UByteArray(), Fixed, headerIndex);
                        }
                        else {
                            // Add tree item
                            addPadding(model, entryOffset, freeSpace, headerIndex);
                        }
                    }
                    break;
                }

                // This is a normal entry
                UINT32 variableSize;
                UINT32 alignmentSize;
                if (variable->is_auth()) { // Authenticated
                    subtype = Subtypes::AuthVssEntry;
                    header = vss2.mid(entryOffset, variable->len_auth_header() + variable->len_name_auth());
                    body = vss2.mid(entryOffset + header.size(), variable->len_data_auth());
                    variableSize = (UINT32)(header.size() + body.size());
                    alignmentSize = variable->len_alignment_padding_auth();
                    const EFI_GUID variableGuid =
                        *reinterpret_cast<const EFI_GUID*>(variable->vendor_guid().c_str());
                    name = guidToUString(variableGuid);
                    text = uFromUcs2(variable->name_auth().c_str(), variable->name_auth().size());
                    info = UString("Variable GUID: ") + guidToUString(variableGuid, false) + "\n";
                }
                else { // Standard
                    subtype = Subtypes::StandardVssEntry;
                    header = vss2.mid(entryOffset, variable->len_standard_header() + variable->len_name());
                    body = vss2.mid(entryOffset + header.size(), variable->len_data());
                    variableSize = (UINT32)(header.size() + body.size());
                    alignmentSize = variable->len_alignment_padding();
                    const EFI_GUID variableGuid =
                        *reinterpret_cast<const EFI_GUID*>(variable->vendor_guid().c_str());
                    name = guidToUString(variableGuid);
                    text = uFromUcs2(variable->name().c_str(), variable->name().size());
                    info = UString("Variable GUID: ") + guidToUString(variableGuid, false) + "\n";
                }

                // Override variable type to Invalid if needed
                if (!variable->is_valid()) {
                    subtype = Subtypes::InvalidVssEntry;
                    name = UString("Invalid");
                    text.clear();
                }

                const UINT32 variableAttributes = variable->attributes()->non_volatile()
                    + (variable->attributes()->boot_service() << 1)
                    + (variable->attributes()->runtime() << 2)
                    + (variable->attributes()->hw_error_record() << 3)
                    + (variable->attributes()->auth_write() << 4)
                    + (variable->attributes()->time_based_auth() << 5)
                    + (variable->attributes()->append_write() << 6)
                    + (UINT32)(variable->attributes()->reserved() << 7);

                // Add generic info
                ItemInfo fields;
                fields.hex("State", variable->state(), 2);
                fields.hex("Reserved", variable->reserved(), 2);
                fields.add(vssAttributesInfo(variableAttributes));
                info += fields.lines();

                // Add specific info
                if (variable->is_auth()) {
                    UINT64 monotonicCounter = (UINT64)variable->len_name() + ((UINT64)variable->len_data() << 32);
                    info += usprintf("\nMonotonic counter: %" PRIX64 "h\nTimestamp: ", monotonicCounter)
                        + efiTimeToUString(*reinterpret_cast<const EFI_TIME*>(variable->timestamp().c_str()))
                        + usprintf("\nPublic key index: %u", variable->pubkey_index());
                }

                // Add tree item
                UModelIndex entryIndex = model->addItem(entryOffset, Types::VssEntry, subtype, name, text, info,
                                                        header, body, UByteArray(), Fixed, headerIndex);

                // Store alignment bytes to uphold parsing pre/post-conditions (aka "every byte is accounted for")
                if (alignmentSize > 0) {
                    model->setAlignmentBytes(entryIndex, vss2.mid(entryOffset + variableSize, alignmentSize));
                }

                entryOffset += (variableSize + alignmentSize);
            }

            storeOffset += storeSize - 1;
            previousStoreEndOffset = storeOffset + 1;
            continue;
        }
        catch (...) {
            ffsParser->msgError(VssMessages::Vss2Unreadable,
                                usprintf("VSS2 store candidate at offset %Xh can't be parsed: %s",
                                         localOffset + storeOffset, exceptionReason().c_str()),
                                index);
        }
    not_vss2:
        // Do not try any other parsers if we are here for FDC store parsing, but keep the byte as padding
        if (fdcStoreSizeOverride != 0) {
            goto not_ffs_volume;
        }

        // FTW
        try {
            EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER32 storeHeader;
            if (!reader.read(storeOffset, storeHeader)) {
                // No need to parse further, the rest of the volume is too small
                goto not_ftw;
            }
            // Perform initial sanity check
            if (!bytesEqual(&storeHeader.Signature, NVRAM_MAIN_STORE_VOLUME_GUID)
                && !bytesEqual(&storeHeader.Signature, EDKII_WORKING_BLOCK_SIGNATURE_GUID)
                && !bytesEqual(&storeHeader.Signature, VSS2_WORKING_BLOCK_SIGNATURE_GUID)) {
                // No need to parse further, not a FTW store
                goto not_ftw;
            }
            // Determine store size
            UINT32 headerSize;
            UINT64 queueSize;
            if (storeHeader.WriteQueueSize % 0x10 == 4) {
                headerSize = sizeof(EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER32);
                queueSize = storeHeader.WriteQueueSize;
            }
            else if (storeHeader.WriteQueueSize % 0x10 == 0) {
                EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER64 storeHeader64;
                if (!reader.read(storeOffset, storeHeader64)) {
                    // No need to parse further, the rest of the volume is too small
                    goto not_ftw;
                }
                headerSize = sizeof(EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER64);
                queueSize = storeHeader64.WriteQueueSize;
            }
            else {
                // No need to parse further, unknown FTW store size
                ffsParser->msgError(FtwMessages::SizeUnknown,
                                    usprintf("Can not determine FTW store size for candidate at offset %Xh",
                                             localOffset + storeOffset),
                                    index);
                goto not_ftw;
            }
            const UINT32 availableSize = volumeBodySize - storeOffset - headerSize;
            const bool cut = queueSize > availableSize;
            const UINT32 storeSize = headerSize + (cut ? availableSize : (UINT32)queueSize);

            umemstream is(volumeBody.constData() + storeOffset, storeSize);
            kaitai::kstream ks(&is);
            kaitai_edk2_ftw_t parsed(&ks);

            // Construct header and calculate its checksum
            header = volumeBody.mid(storeOffset, headerSize);
            const UINT32 calculatedCrc = ftwHeaderChecksum(header);
            const bool validCrc = parsed.crc() == calculatedCrc;
            const bool writtenOver = !validCrc && writtenOverFtwHeader32(header, queueSize, parsed.crc());

            // A store can be larger than what its volume has left for it. Only the checksum tells its header from
            // a GUID that is there by chance
            if (cut && !validCrc && !writtenOver) {
                ffsParser->msgError(
                    FtwMessages::RunsPastVolume,
                    usprintf("FTW store candidate at offset %Xh can't be parsed: it runs past the end of the "
                             "volume, and its header checksum is invalid",
                             localOffset + storeOffset),
                    index);
                goto not_ftw;
            }

            // FTW store at current offset parsed correctly
            // Check if we need to add a padding before it
            flushOuterPadding(storeOffset);

            // Construct body
            body = volumeBody.mid(storeOffset + headerSize, storeSize - headerSize);

            // Add info
            name = UString("FTW store");
            info = usprintf("State: %02Xh, ", parsed.state()) + ftwStateToUString(parsed.state());
            ItemInfo fields;
            fields.checksum("Header CRC32", parsed.crc(), calculatedCrc, 8);
            if (writtenOver)
                fields.text("  Not erased", UString("written over the one of a 32-bit header"));
            if (cut)
                fields.text("Write queue size", usprintf("%" PRIX64 "h, cut at the end of the volume", queueSize));
            info += fields.below();

            // Add header tree item
            const UModelIndex storeIndex =
                model->addItem(localOffset + storeOffset, Types::FtwStore, 0, name, UString(), info, header, body,
                               UByteArray(), Fixed, index);
            if (cut) {
                ffsParser->msgError(
                    FtwMessages::CutShort,
                    usprintf("FTW store at offset %Xh is cut at the end of the volume: its write queue is "
                             "%" PRIX64 "h bytes, %Xh fit",
                             localOffset + storeOffset, queueSize, availableSize),
                    storeIndex);
            }

            storeOffset += storeSize - 1;
            previousStoreEndOffset = storeOffset + 1;
            continue;
        }
        catch (...) {
            ffsParser->msgError(FtwMessages::Unreadable,
                                usprintf("FTW store candidate at offset %Xh can't be parsed: %s",
                                         localOffset + storeOffset, exceptionReason().c_str()),
                                index);
        }
    not_ftw:
        // Insyde FDC
        try {
            INSYDE_FDC_STORE_HEADER storeHeader;
            if (!reader.read(storeOffset, storeHeader)) {
                // No need to parse further, the rest of the volume is too small
                goto not_fdc;
            }
            // Perform initial sanity check
            if (storeHeader.Signature != INSYDE_FDC_STORE_SIGNATURE) {
                // No need to parse further, not a FDC store
                goto not_fdc;
            }
            UINT32 storeSize = MIN(volumeBodySize - storeOffset, (UINT32)storeHeader.Size);

            umemstream is(volumeBody.constData() + storeOffset, storeSize);
            kaitai::kstream ks(&is);
            kaitai_insyde_fdc_t parsed(&ks);

            // Insyde FDC store at current offset parsed correctly
            // Check if we need to add a padding before it
            flushOuterPadding(storeOffset);

            // Construct header and body
            header = volumeBody.mid(storeOffset, sizeof(INSYDE_FDC_STORE_HEADER));
            body = volumeBody.mid(storeOffset + header.size(), storeSize - header.size());

            // Add info
            name = UString("Insyde FDC store");

            // Add header tree item
            UModelIndex headerIndex =
                model->addItem(localOffset + storeOffset, Types::FdcStore, 0, name, UString(), UString(), header,
                               body, UByteArray(), Fixed, index);

            // Parse FDC body as normal VSS/VSS2 storage with size override
            parseNvramVolumeBody(headerIndex, (UINT32)body.size());

            storeOffset += storeSize - 1;
            previousStoreEndOffset = storeOffset + 1;
            continue;
        }
        catch (...) {
            ffsParser->msgError(FdcMessages::Unreadable,
                                usprintf("Insyde FDC store candidate at offset %Xh can't be parsed: %s",
                                         localOffset + storeOffset, exceptionReason().c_str()),
                                index);
        }
    not_fdc:
        // Apple SysF
        try {
            APPLE_SYSF_STORE_HEADER storeHeader;
            if (!reader.read(storeOffset, storeHeader)) {
                // No need to parse further, the rest of the volume is too small
                goto not_sysf;
            }
            // Perform initial sanity check
            if (storeHeader.Signature != NVRAM_APPLE_SYSF_STORE_SIGNATURE
                && storeHeader.Signature != NVRAM_APPLE_DIAG_STORE_SIGNATURE) {
                // No need to parse further, not a SysF/Diag store
                goto not_sysf;
            }
            UINT32 storeSize = MIN(volumeBodySize - storeOffset, (UINT16)storeHeader.Size);

            umemstream is(volumeBody.constData() + storeOffset, storeSize);
            kaitai::kstream ks(&is);
            kaitai_apple_sysf_t parsed(&ks);

            // Apple SysF/Diag store at current offset parsed correctly
            // Check if we need to add a padding before it
            flushOuterPadding(storeOffset);

            // Construct header and body
            header = volumeBody.mid(storeOffset, sizeof(APPLE_SYSF_STORE_HEADER));
            body = volumeBody.mid(storeOffset + header.size(), storeSize - header.size());

            // Check store checksum
            UINT32 calculatedCrc =
                (UINT32)crc32(0, reinterpret_cast<const UINT8*>(volumeBody.constData() + storeOffset),
                              storeSize - sizeof(UINT32));

            // Add info
            if (storeHeader.Signature == NVRAM_APPLE_SYSF_STORE_SIGNATURE) {
                name = UString("Apple SysF store");
            }
            else {
                name = UString("Apple Diag store");
            }
            info += usprintf("Unknown: %02Xh\nUnknown1: %08Xh\nCRC32: %08Xh", parsed.unknown(), parsed.unknown1(),
                             parsed.crc())
                + (parsed.crc() != calculatedCrc ? usprintf(", invalid, should be %08Xh", calculatedCrc)
                                                 : UString(", valid"));

            // Add header tree item
            UModelIndex headerIndex = model->addItem(localOffset + storeOffset, Types::SysFStore, 0, name,
                                                     UString(), info, header, body, UByteArray(), Fixed, index);

            // Add variables
            UINT32 entryOffset = sizeof(APPLE_SYSF_STORE_HEADER);
            for (const auto & variable : *parsed.body()->variables()) {
                UINT8 subtype;

                if (variable->invalid_flag()) {
                    subtype = Subtypes::InvalidSysFEntry;
                    name = UString("Invalid");
                }
                else {
                    subtype = Subtypes::NormalSysFEntry;
                    name = uFromLatin1(variable->name().c_str(), variable->name().size());
                }

                // The parser reads no data length after a name that reads as "EOF", whatever its length is,
                // so len_data() isn't set then
                if (variable->_is_null_len_data()) {
                    header =
                        volumeBody.mid(storeOffset + entryOffset, sizeof(UINT8) + (UINT32)variable->len_name());
                    body.clear();
                }
                else {
                    header = volumeBody.mid(storeOffset + entryOffset,
                                            sizeof(UINT8) + (UINT32)variable->len_name() + sizeof(UINT16));
                    body = volumeBody.mid(storeOffset + entryOffset + header.size(), (UINT32)variable->len_data());
                }
                // Add generic info
                UINT32 variableSize = (UINT32)header.size() + (UINT32)body.size();

                // Add tree item
                model->addItem(entryOffset, Types::SysFEntry, subtype, name, UString(), UString(), header, body,
                               UByteArray(), Fixed, headerIndex);

                entryOffset += variableSize;
            }

            // Add free space or padding after all variables, if needed
            if (entryOffset < storeSize) {
                UByteArray freeSpace = volumeBody.mid(storeOffset + entryOffset, storeSize - entryOffset);

                // Check that remaining unparsed bytes are actually zeroes
                if (isUniformByte(freeSpace.left(freeSpace.size() - 4),
                                  0)) { // Free space, 4 last bytes are always CRC32
                    // Add tree item
                    model->addItem(entryOffset, Types::FreeSpace, 0, UString("Free space"), UString(), UString(),
                                   UByteArray(), freeSpace, UByteArray(), Fixed, headerIndex);
                }
                else {
                    // Add tree item
                    addPadding(model, entryOffset, freeSpace, headerIndex);
                }
            }

            storeOffset += storeSize - 1;
            previousStoreEndOffset = storeOffset + 1;
            continue;
        }
        catch (...) {
            ffsParser->msgError(SysfMessages::Unreadable,
                                usprintf("Apple SysF store candidate at offset %Xh can't be parsed: %s",
                                         localOffset + storeOffset, exceptionReason().c_str()),
                                index);
        }
    not_sysf:
        // Phoenix Flash Map
        try {
            PHOENIX_FLASH_MAP_HEADER storeHeader;
            if (!reader.read(storeOffset, storeHeader)) {
                // No need to parse further, the rest of the volume is too small
                goto not_flm;
            }
            // Perform initial sanity check
            if (!bytesEqual(storeHeader.Signature, NVRAM_PHOENIX_FLASH_MAP_SIGNATURE)
                || storeHeader.NumEntries > NVRAM_PHOENIX_FLASH_MAP_MAX_ENTRIES) {
                // No need to parse further, not a Phoenix Flash Map
                goto not_flm;
            }
            // The entries can claim more space than is left in the volume, the parser must not read past it
            UINT32 storeSize =
                MIN(volumeBodySize - storeOffset,
                    sizeof(PHOENIX_FLASH_MAP_HEADER) + storeHeader.NumEntries * sizeof(PHOENIX_FLASH_MAP_ENTRY));

            umemstream is(volumeBody.constData() + storeOffset, storeSize);
            kaitai::kstream ks(&is);
            kaitai_phoenix_flm_t parsed(&ks);

            // Phoenix FlashMap store at current offset parsed correctly
            // Check if we need to add a padding before it
            flushOuterPadding(storeOffset);
            addPhoenixFlashMap(model, volumeBody.mid(storeOffset, storeSize), localOffset + storeOffset, parsed,
                               index);

            storeOffset += storeSize - 1;
            previousStoreEndOffset = storeOffset + 1;
            continue;
        }
        catch (...) {
            ffsParser->msgError(PhoenixMessages::FlashMapUnreadable,
                                usprintf("Phoenix SCT flash map candidate at offset %Xh can't be parsed: %s",
                                         localOffset + storeOffset, exceptionReason().c_str()),
                                index);
        }
    not_flm:
        // Phoenix EVSA store
        try {
            EVSA_STORE_ENTRY storeHeader;
            if (!reader.read(storeOffset, storeHeader)) {
                // No need to parse further, the rest of the volume is too small
                goto not_evsa;
            }
            // Perform initial sanity check
            if (storeHeader.Signature != NVRAM_EVSA_STORE_SIGNATURE
                || storeHeader.Header.Type != NVRAM_EVSA_ENTRY_TYPE_STORE
                || storeHeader.Header.Size != sizeof(EVSA_STORE_ENTRY)) {
                // No need to parse further, not a EVSA store
                goto not_evsa;
            }
            UINT32 storeSize = MIN(volumeBodySize - storeOffset, (UINT32)storeHeader.StoreSize);

            umemstream is(volumeBody.constData() + storeOffset, storeSize);
            kaitai::kstream ks(&is);
            kaitai_phoenix_evsa_t parsed(&ks);

            // Phoenix EVSA store at current offset parsed correctly
            // Check if we need to add a padding before it
            flushOuterPadding(storeOffset);

            // Construct header and body
            header = volumeBody.mid(storeOffset, sizeof(EVSA_STORE_ENTRY));
            body = volumeBody.mid(storeOffset + header.size(), storeSize - header.size());

            // Calculate header checksum
            UINT8 calculated =
                calculateChecksum8(reinterpret_cast<const UINT8*>(&storeHeader) + 2, storeHeader.Header.Size - 2);

            // Add info
            name = UString("Phoenix EVSA store");
            info = usprintf("Attributes: %08Xh\nReserved: %08Xh\nChecksum: %02Xh", parsed.attributes(),
                            parsed.reserved(), parsed.checksum())
                + (parsed.checksum() != calculated ? usprintf(", invalid, should be %02Xh", calculated)
                                                   : UString(", valid"));

            // Add header tree item
            UModelIndex headerIndex = model->addItem(localOffset + storeOffset, Types::EvsaStore, 0, name,
                                                     UString(), info, header, body, UByteArray(), Fixed, index);

            // Add entries
            std::map<UINT16, EFI_GUID> guidMap;
            std::map<UINT16, UString> nameMap;
            UINT32 entryOffset = parsed.len_evsa_store_header();
            for (const auto & entry : *parsed.body()->entries()) {
                UINT8 subtype = 0;
                UINT32 entrySize = 0;

                // This is the terminating entry, needs special processing
                if (entry->_is_null_checksum()) {
                    // Add free space or padding after all variables, if needed
                    if (entryOffset < storeSize) {
                        UByteArray freeSpace = volumeBody.mid(storeOffset + entryOffset, storeSize - entryOffset);

                        // Check that remaining unparsed bytes are actually empty
                        if (isUniformByte(freeSpace, NVRAM_ERASED_BYTE)) { // Free space
                            // Add tree item
                            model->addItem(entryOffset, Types::FreeSpace, 0, UString("Free space"), UString(),
                                           UString(), UByteArray(), freeSpace, UByteArray(), Fixed, headerIndex);
                        }
                        else {
                            // Add tree item
                            addPadding(model, entryOffset, freeSpace, headerIndex);
                        }
                    }
                    break;
                }

                // The checksum covers Size bytes of the entry, but extended data entries don't need a sane Size
                EVSA_ENTRY_HEADER entryHeader;
                UString checksumInfo(", not verified, entry size is invalid");
                if (reader.read(storeOffset + entryOffset, entryHeader)
                    && entryHeader.Size >= sizeof(EVSA_ENTRY_HEADER)
                    && entryOffset <= storeSize
                    && entryHeader.Size <= storeSize - entryOffset) {
                    const UINT8* entryBytes =
                        reinterpret_cast<const UINT8*>(volumeBody.constData()) + storeOffset + entryOffset;
                    calculated = calculateChecksum8(entryBytes + 2, entryHeader.Size - 2);
                    checksumInfo = entry->checksum() != calculated
                        ? usprintf(", invalid, should be %02Xh", calculated)
                        : UString(", valid");
                }

                // GUID entry
                if (entry->entry_type() == NVRAM_EVSA_ENTRY_TYPE_GUID1
                    || entry->entry_type() == NVRAM_EVSA_ENTRY_TYPE_GUID2) {
                    const kaitai_phoenix_evsa_t::evsa_guid_t* guidEntry =
                        static_cast<const kaitai_phoenix_evsa_t::evsa_guid_t*>(entry->body());
                    header = volumeBody.mid(storeOffset + entryOffset, sizeof(EVSA_GUID_ENTRY));
                    body = volumeBody.mid(storeOffset + entryOffset + sizeof(EVSA_GUID_ENTRY),
                                          entry->len_evsa_entry() - header.size());
                    entrySize = (UINT32)(header.size() + body.size());
                    EFI_GUID guid = *reinterpret_cast<const EFI_GUID*>(guidEntry->guid().c_str());
                    name = guidToUString(guid);
                    info = UString("GUID: ")
                        + guidToUString(guid, false)
                        + usprintf("\nType: %02Xh\nChecksum: %02Xh", entry->entry_type(), entry->checksum())
                        + checksumInfo
                        + usprintf("\nGUID ID: %04Xh", guidEntry->guid_id());
                    subtype = Subtypes::GuidEvsaEntry;
                    guidMap.insert(std::pair<UINT16, EFI_GUID>(guidEntry->guid_id(), guid));
                }
                // Name entry
                else if (entry->entry_type() == NVRAM_EVSA_ENTRY_TYPE_NAME1
                         || entry->entry_type() == NVRAM_EVSA_ENTRY_TYPE_NAME2) {
                    const kaitai_phoenix_evsa_t::evsa_name_t* nameEntry =
                        static_cast<const kaitai_phoenix_evsa_t::evsa_name_t*>(entry->body());
                    header = volumeBody.mid(storeOffset + entryOffset, sizeof(EVSA_NAME_ENTRY));
                    body = volumeBody.mid(storeOffset + entryOffset + sizeof(EVSA_NAME_ENTRY),
                                          entry->len_evsa_entry() - header.size());
                    entrySize = (UINT32)(header.size() + body.size());
                    name = uFromUcs2(body.constData(), body.size());
                    info = UString("Name: ")
                        + name
                        + usprintf("\nType: %02Xh\nChecksum: %02Xh", entry->entry_type(), entry->checksum())
                        + checksumInfo
                        + usprintf("\nVariable ID: %04Xh", nameEntry->var_id());
                    subtype = Subtypes::NameEvsaEntry;
                    nameMap.insert(std::pair<UINT16, UString>(nameEntry->var_id(), name));
                }
                // Data entry
                else if (entry->entry_type() == NVRAM_EVSA_ENTRY_TYPE_DATA1
                         || entry->entry_type() == NVRAM_EVSA_ENTRY_TYPE_DATA2
                         || entry->entry_type() == NVRAM_EVSA_ENTRY_TYPE_DATA_INVALID) {
                    kaitai_phoenix_evsa_t::evsa_data_t* dataEntry =
                        static_cast<kaitai_phoenix_evsa_t::evsa_data_t*>(entry->body());
                    if (dataEntry->_is_null_len_data_ext()) {
                        header = volumeBody.mid(storeOffset + entryOffset, sizeof(EVSA_DATA_ENTRY));
                        body = volumeBody.mid(storeOffset + entryOffset + sizeof(EVSA_DATA_ENTRY),
                                              entry->len_evsa_entry() - header.size());
                    }
                    else {
                        header = volumeBody.mid(storeOffset + entryOffset, sizeof(EVSA_DATA_ENTRY_EXTENDED));
                        body = volumeBody.mid(storeOffset + entryOffset + sizeof(EVSA_DATA_ENTRY_EXTENDED),
                                              dataEntry->len_data_ext());
                    }
                    entrySize = (UINT32)(header.size() + body.size());
                    name = UString("Data");
                    subtype = Subtypes::DataEvsaEntry;

                    const UINT32 attributes = dataEntry->attributes()->non_volatile()
                        + (dataEntry->attributes()->boot_service() << 1)
                        + (dataEntry->attributes()->runtime() << 2)
                        + (dataEntry->attributes()->hw_error_record() << 3)
                        + (dataEntry->attributes()->auth_write() << 4)
                        + (dataEntry->attributes()->time_based_auth() << 5)
                        + (dataEntry->attributes()->append_write() << 6)
                        + (UINT32)(dataEntry->attributes()->reserved() << 7)
                        + (dataEntry->attributes()->extended_header() << 28)
                        + (UINT32)(dataEntry->attributes()->reserved1() << 29);

                    ItemInfo fields;
                    fields.hex("Variable ID", dataEntry->var_id(), 4);
                    fields.hex("GUID ID", dataEntry->guid_id(), 4);
                    fields.add(evsaAttributesInfo(attributes));
                    info = usprintf("Type: %02Xh\nChecksum: %02Xh", entry->entry_type(), entry->checksum())
                        + checksumInfo
                        + fields.below();
                }

                // Add tree item
                model->addItem(entryOffset, Types::EvsaEntry, subtype, name, text, info, header, body,
                               UByteArray(), Fixed, headerIndex);

                entryOffset += entrySize;
            }

            // Reparse all data variables to detect invalid ones and assign name and text to valid ones
            for (int i = 0; i < model->rowCount(headerIndex); i++) {
                UModelIndex current = headerIndex.model()->index(i, 0, headerIndex);

                if (model->subtype(current) == Subtypes::DataEvsaEntry) {
                    UByteArray header = model->header(current);
                    EVSA_DATA_ENTRY dataHeader;
                    if (!ByteReader(header).read(0, dataHeader))
                        continue;
                    // The maps take references, and fields of a packed structure can lie at odd addresses
                    const UINT16 guidId = dataHeader.GuidId;
                    const UINT16 nameId = dataHeader.VarId;
                    UString guid;
                    if (guidMap.count(guidId))
                        guid = guidToUString(guidMap[guidId], false);
                    UString name;
                    if (nameMap.count(nameId))
                        name = nameMap[nameId];

                    // Check for variable validity
                    if (guid.isEmpty() && name.isEmpty()) { // Both name and guid aren't found
                        model->setSubtype(current, Subtypes::InvalidEvsaEntry);
                        model->setName(current, UString("Invalid"));
                        model->setText(current, UString());
                        ffsParser->msgError(EvsaMessages::GuidAndNameInvalid,
                                            UString("Data variable with invalid GUID ID and invalid variable ID"),
                                            current);
                    }
                    else if (guid.isEmpty()) { // Guid not found
                        model->setSubtype(current, Subtypes::InvalidEvsaEntry);
                        model->setName(current, UString("Invalid"));
                        model->setText(current, UString());
                        ffsParser->msgError(EvsaMessages::GuidInvalid,
                                            UString("Data variable with invalid GUID ID"), current);
                    }
                    else if (name.isEmpty()) { // Name not found
                        model->setSubtype(current, Subtypes::InvalidEvsaEntry);
                        model->setName(current, UString("Invalid"));
                        model->setText(current, UString());
                        ffsParser->msgError(EvsaMessages::NameInvalid,
                                            UString("Data variable with invalid variable ID"), current);
                    }
                    else { // Variable is OK, rename it
                        if (dataHeader.Header.Type == NVRAM_EVSA_ENTRY_TYPE_DATA_INVALID) {
                            model->setSubtype(current, Subtypes::InvalidEvsaEntry);
                            model->setName(current, UString("Invalid"));
                            model->setText(current, UString());
                        }
                        else {
                            model->setName(current, guid);
                            model->setText(current, name);
                            model->addInfo(current, UString("GUID: ") + guid + UString("\nName: ") + name + "\n",
                                           false);
                            parsePhoenixFlashMapVariable(current);
                        }
                    }
                }
            }

            storeOffset += storeSize - 1;
            previousStoreEndOffset = storeOffset + 1;
            continue;
        }
        catch (...) {
            ffsParser->msgError(EvsaMessages::Unreadable,
                                usprintf("Phoenix EVSA store candidate at offset %Xh can't be parsed: %s",
                                         localOffset + storeOffset, exceptionReason().c_str()),
                                index);
        }
    not_evsa:
        // Phoenix CMDB store
        try {
            PHOENIX_CMDB_HEADER storeHeader;
            if (!reader.fits(storeOffset, NVRAM_PHOENIX_CMDB_SIZE) || !reader.read(storeOffset, storeHeader)) {
                // No need to parse further, the rest of the volume is too small
                goto not_cmdb;
            }
            // Perform initial sanity check
            if (storeHeader.Signature != NVRAM_PHOENIX_CMDB_HEADER_SIGNATURE) {
                // No need to parse further, not a Phoenix CMDB store
                goto not_cmdb;
            }
            UINT32 storeSize = NVRAM_PHOENIX_CMDB_SIZE;
            // TotalSize covers header and chunks, so it must fit into the fixed-size store
            if (storeHeader.TotalSize < sizeof(PHOENIX_CMDB_HEADER) || storeHeader.TotalSize > storeSize) {
                ffsParser->msgError(
                    CmdbMessages::SizeInvalid,
                    usprintf("Phoenix CMDB store candidate at offset %Xh has invalid TotalSize %Xh, skipped",
                             localOffset + storeOffset, storeHeader.TotalSize),
                    index);
                goto not_cmdb;
            }

            // CMDB store at current offset parsed correctly
            // Check if we need to add a padding before it
            flushOuterPadding(storeOffset);

            // Construct header and body
            header = volumeBody.mid(storeOffset, storeHeader.TotalSize);
            body = volumeBody.mid(storeOffset + header.size(), storeSize - header.size());

            // Add info
            name = UString("Phoenix CMDB store");

            // Add tree item
            model->addItem(localOffset + storeOffset, Types::CmdbStore, 0, name, UString(), UString(), header,
                           body, UByteArray(), Fixed, index);

            storeOffset += storeSize - 1;
            previousStoreEndOffset = storeOffset + 1;
            continue;
        }
        catch (...) {
            ffsParser->msgError(CmdbMessages::Unreadable,
                                usprintf("Phoenix CMDB store candidate at offset %Xh can't be parsed: %s",
                                         localOffset + storeOffset, exceptionReason().c_str()),
                                index);
        }
    not_cmdb:
        // SLIC PubKey
        try {
            OEM_ACTIVATION_PUBKEY storeHeader;
            if (!reader.read(storeOffset, storeHeader)) {
                // No need to parse further, the rest of the volume is too small
                goto not_pubkey;
            }
            // Perform initial sanity check
            if (storeHeader.Magic != OEM_ACTIVATION_PUBKEY_MAGIC
                || storeHeader.Type != OEM_ACTIVATION_PUBKEY_TYPE
                || storeHeader.Size != sizeof(OEM_ACTIVATION_PUBKEY)) {
                // No need to parse further, not a SLIC PubKey
                goto not_pubkey;
            }
            UINT32 storeSize = sizeof(OEM_ACTIVATION_PUBKEY);

            umemstream is(volumeBody.constData() + storeOffset, storeSize);
            kaitai::kstream ks(&is);
            kaitai_ms_slic_pubkey_t parsed(&ks);

            // SLIC PubKey at current offset parsed correctly
            // Check if we need to add a padding before it
            flushOuterPadding(storeOffset);

            // Construct header
            header = volumeBody.mid(storeOffset, storeSize);

            // Add info
            name = UString("SLIC pubkey");
            info = usprintf(
                "Type: 0h\nKey type: %02Xh\nVersion: %02Xh\nAlgorithm: %08Xh\nMagic: RSA1\nBit length: %08Xh\nExponent: %08Xh",
                parsed.key_type(), parsed.version(), parsed.algorithm(), parsed.bit_length(), parsed.exponent());

            // Add tree item
            model->addItem(localOffset + storeOffset, Types::SlicData, Subtypes::PubkeySlicData, name, UString(),
                           info, header, UByteArray(), UByteArray(), Fixed, index);

            storeOffset += storeSize - 1;
            previousStoreEndOffset = storeOffset + 1;
            continue;
        }
        catch (...) {
            ffsParser->msgError(SlicMessages::PubkeyUnreadable,
                                usprintf("SLIC pubkey candidate at offset %Xh can't be parsed: %s",
                                         localOffset + storeOffset, exceptionReason().c_str()),
                                index);
        }
    not_pubkey:
        // SLIC marker
        try {
            OEM_ACTIVATION_MARKER storeHeader;
            if (!reader.read(storeOffset, storeHeader)) {
                // No need to parse further, the rest of the volume is too small
                goto not_marker;
            }
            // Perform initial sanity check
            if (storeHeader.WindowsFlag != OEM_ACTIVATION_MARKER_WINDOWS_FLAG
                || storeHeader.Type != OEM_ACTIVATION_MARKER_TYPE
                || storeHeader.Size != sizeof(OEM_ACTIVATION_MARKER)) {
                // No need to parse further, not a SLIC marker
                goto not_marker;
            }
            // Check reserved bytes
            for (UINT8 i = 0; i < sizeof(storeHeader.Reserved); i++) {
                if (storeHeader.Reserved[i] != OEM_ACTIVATION_MARKER_RESERVED_BYTE) {
                    // No need to parse further, not a SLIC marker
                    goto not_marker;
                }
            }
            UINT32 storeSize = sizeof(OEM_ACTIVATION_MARKER);

            umemstream is(volumeBody.constData() + storeOffset, storeSize);
            kaitai::kstream ks(&is);
            kaitai_ms_slic_marker_t parsed(&ks);

            // SLIC marker at current offset parsed correctly
            // Check if we need to add a padding before it
            flushOuterPadding(storeOffset);

            // Construct header
            header = volumeBody.mid(storeOffset, storeSize);

            // Add info
            name = UString("SLIC marker");
            info = usprintf("Type: 1h\nVersion: %08Xh\nOEM ID: ", parsed.version())
                + uFromLatin1(parsed.oem_id().c_str(), parsed.oem_id().size())
                + UString("\nOEM table ID: ")
                + uFromLatin1(parsed.oem_table_id().c_str(), parsed.oem_table_id().size())
                + usprintf("\nWindows flag: WINDOWS \nSLIC version: %08Xh", parsed.slic_version());

            // Add tree item
            model->addItem(localOffset + storeOffset, Types::SlicData, Subtypes::MarkerSlicData, name, UString(),
                           info, header, UByteArray(), UByteArray(), Fixed, index);

            storeOffset += storeSize - 1;
            previousStoreEndOffset = storeOffset + 1;
            continue;
        }
        catch (...) {
            ffsParser->msgError(SlicMessages::MarkerUnreadable,
                                usprintf("SLIC marker candidate at offset %Xh can't be parsed: %s",
                                         localOffset + storeOffset, exceptionReason().c_str()),
                                index);
        }
    not_marker:
        // Intel uCode
        try {
            // Check data size
            INTEL_MICROCODE_HEADER ucodeHeader;
            if (!reader.read(storeOffset, ucodeHeader)) {
                goto not_ucode;
            }

            if (ucodeHeader.HeaderType != INTEL_MICROCODE_HEADER_VERSION_1) {
                goto not_ucode;
            }

            // Check microcode header candidate
            if (FALSE == ffsParser->intelMicrocodeHeaderValid(&ucodeHeader)) {
                goto not_ucode;
            }

            // Check candidate size
            if (ucodeHeader.TotalSize == 0) {
                goto not_ucode;
            }

            // We still have enough data left to fit the whole TotalSize
            UINT32 storeSize = ucodeHeader.TotalSize;
            if (!reader.fits(storeOffset, storeSize)) {
                goto not_ucode;
            }

            // All checks passed, microcode found
            // Check if we need to add a padding before it
            flushOuterPadding(storeOffset);

            // Parse microcode header
            UByteArray ucode = volumeBody.mid(storeOffset);
            UModelIndex ucodeIndex;
            if (U_SUCCESS
                != ffsParser->parseIntelMicrocodeHeader(ucode, localOffset + storeOffset, index, ucodeIndex)) {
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
    if (fdcStoreSizeOverride != 0 && model->rowCount(index) == 0) {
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
