/* intel_fsp_info.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of FSP info headers, called through the table of formats.
 */

#include "intel_fsp_info.h"

#include <algorithm>
#include <cstring>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// The info header with those behind it, whose signature is zero if they aren't there
struct FspInfo {
    INTEL_FSP_INFO_HEADER header;
    INTEL_FSP_EXTENDED_HEADER extended;
    INTEL_FSP_PATCH_TABLE patches;
    UINT32 size;
};

static bool readInfoHeader(const ByteReader & reader, const UINT64 offset, INTEL_FSP_INFO_HEADER & header)
{
    UINT32 signature = 0;
    UINT32 length = 0;
    std::vector<UINT8> bytes;
    if (!reader.read(offset, signature) || signature != INTEL_FSP_INFO_SIGNATURE)
        return false;
    if (!reader.read(offset + sizeof(signature), length)
        || length < INTEL_FSP_INFO_MIN_SIZE
        || length > INTEL_FSP_INFO_MAX_SIZE
        || !reader.readArray(offset, length, bytes))
        return false;
    // The fields behind the smallest size lie in groups of 4 bytes. One that the header ends in isn't there
    const size_t wholeSize = bytes.size() / sizeof(UINT32) * sizeof(UINT32);
    memset(&header, 0, sizeof(header));
    memcpy(&header, &bytes[0], std::min(wholeSize, sizeof(header)));
    return header.Reserved1[0] == 0 && header.Reserved1[1] == 0 && header.HeaderRevision != 0;
}

static bool readInfo(const ByteReader & reader, const UINT64 offset, FspInfo & info)
{
    memset(&info, 0, sizeof(info));
    if (!readInfoHeader(reader, offset, info.header))
        return false;
    info.size = info.header.HeaderLength;

    INTEL_FSP_EXTENDED_HEADER extended;
    if (reader.read(offset + info.size, extended)
        && extended.Signature == INTEL_FSP_EXTENDED_SIGNATURE
        && extended.Length >= sizeof(extended)
        && reader.fits(offset + info.size, extended.Length)) {
        info.extended = extended;
        info.size += extended.Length;
    }

    INTEL_FSP_PATCH_TABLE patches;
    if (reader.read(offset + info.size, patches)
        && patches.Signature == INTEL_FSP_PATCH_SIGNATURE
        && patches.HeaderLength >= sizeof(patches)) {
        const UINT64 length =
            std::max((UINT64)patches.HeaderLength, sizeof(patches) + (UINT64)patches.PatchCount * sizeof(UINT32));
        if (reader.fits(offset + info.size, length)) {
            info.patches = patches;
            info.size += (UINT32)length;
        }
    }
    return true;
}

UINT32 intelFspInfoSize(RawAreaSearch & search, const UINT32 offset)
{
    FspInfo info;
    return readInfo(search.reader, offset, info) ? info.size : 0;
}

static UINT8 subtypeOfComponent(const INTEL_FSP_INFO_HEADER & header)
{
    if (header.HeaderRevision < INTEL_FSP_INFO_COMPONENT_REVISION)
        return Subtypes::WholeFspInfoHeader;
    switch (header.ComponentAttributes >> INTEL_FSP_INFO_COMPONENT_SHIFT) {
        case 0:                          return Subtypes::WholeFspInfoHeader;
        case INTEL_FSP_INFO_COMPONENT_T: return Subtypes::FspTInfoHeader;
        case INTEL_FSP_INFO_COMPONENT_M: return Subtypes::FspMInfoHeader;
        case INTEL_FSP_INFO_COMPONENT_S: return Subtypes::FspSInfoHeader;
        case INTEL_FSP_INFO_COMPONENT_O: return Subtypes::FspOInfoHeader;
    }
    return Subtypes::UnknownFspInfoHeader;
}

static UString revisionText(const INTEL_FSP_INFO_HEADER & header)
{
    UINT32 revision = header.ImageRevision;
    UINT32 build = header.ImageBuild;
    if (header.HeaderRevision >= INTEL_FSP_INFO_LONG_REVISION) {
        revision |= (UINT32)header.ImageRevisionHigh << 8;
        build |= (UINT32)header.ImageBuildHigh << 8;
    }
    return usprintf("%u.%u.%u.%u", header.ImageMajor, header.ImageMinor, revision, build);
}

static void addAttributes(const INTEL_FSP_INFO_HEADER & header, ItemInfo & info)
{
    std::vector<const char*> names(1, "graphics");
    if (header.HeaderRevision >= INTEL_FSP_INFO_COMPONENT_REVISION) {
        names.push_back("dispatch mode");
        names.push_back("64-bit");
        names.push_back("variable services");
    }
    info.bits("Image attributes", header.ImageAttributes, names, 4);
    if (header.HeaderRevision < INTEL_FSP_INFO_COMPONENT_REVISION)
        return;
    const UINT16 component = header.ComponentAttributes;
    const char* build = (component & INTEL_FSP_INFO_COMPONENT_RELEASE) != 0 ? "release" : "debug";
    const char* release = (component & INTEL_FSP_INFO_COMPONENT_OFFICIAL) != 0 ? "official" : "test";
    info.names("Component attributes", component, { UString(build), UString(release) }, 4);
}

// The functions that a component doesn't have are at offset 0
static void addFunctions(const INTEL_FSP_INFO_HEADER & header, ItemInfo & info)
{
    const struct {
        const char* label;
        UINT32 offset;
    } functions[] = {
        { "TempRamInit offset", header.TempRamInitOffset },
        { "FspInit offset", header.FspInitOffset },
        { "NotifyPhase offset", header.NotifyPhaseOffset },
        { "FspMemoryInit offset", header.MemoryInitOffset },
        { "TempRamExit offset", header.TempRamExitOffset },
        { "FspSiliconInit offset", header.SiliconInitOffset },
        { "FspMultiPhaseSiInit offset", header.MultiPhaseSiliconInitOffset },
        { "FspMultiPhaseMemInit offset", header.MultiPhaseMemoryInitOffset },
        { "FspSmmInit offset", header.SmmInitOffset },
    };
    for (size_t i = 0; i < sizeof(functions) / sizeof(functions[0]); i++) {
        if (functions[i].offset != 0)
            info.hex(functions[i].label, functions[i].offset);
    }
}

// Firmware finds the configuration data and the functions of a component by these offsets, so what they lead to
// can't move on its own
static void addReferences(ParserContext & context, const INTEL_FSP_INFO_HEADER & header, const UModelIndex & index)
{
    const struct {
        size_t field;
        UINT32 offset;
    } places[] = {
        { offsetof(INTEL_FSP_INFO_HEADER, ConfigurationOffset), header.ConfigurationOffset },
        { offsetof(INTEL_FSP_INFO_HEADER, TempRamInitOffset), header.TempRamInitOffset },
        { offsetof(INTEL_FSP_INFO_HEADER, FspInitOffset), header.FspInitOffset },
        { offsetof(INTEL_FSP_INFO_HEADER, NotifyPhaseOffset), header.NotifyPhaseOffset },
        { offsetof(INTEL_FSP_INFO_HEADER, MemoryInitOffset), header.MemoryInitOffset },
        { offsetof(INTEL_FSP_INFO_HEADER, TempRamExitOffset), header.TempRamExitOffset },
        { offsetof(INTEL_FSP_INFO_HEADER, SiliconInitOffset), header.SiliconInitOffset },
        { offsetof(INTEL_FSP_INFO_HEADER, MultiPhaseSiliconInitOffset), header.MultiPhaseSiliconInitOffset },
        { offsetof(INTEL_FSP_INFO_HEADER, MultiPhaseMemoryInitOffset), header.MultiPhaseMemoryInitOffset },
        { offsetof(INTEL_FSP_INFO_HEADER, SmmInitOffset), header.SmmInitOffset },
    };
    if (!context.model->findParentOfType(index, Types::Volume).isValid())
        return;
    for (size_t i = 0; i < sizeof(places) / sizeof(places[0]); i++) {
        if (places[i].offset != 0)
            context.deferReference(index, (UINT32)places[i].field, sizeof(UINT32), places[i].offset,
                                   ReferenceEncodings::VolumeOffset);
    }
}

USTATUS parseIntelFspInfo(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                          const UModelIndex & parent)
{
    const ByteReader reader(data);
    FspInfo fsp;
    if (!readInfo(reader, 0, fsp))
        return U_INVALID_STORE;

    const INTEL_FSP_INFO_HEADER & header = fsp.header;
    const UString imageId = fieldText(header.ImageId, sizeof(header.ImageId));
    ItemInfo info;
    if (header.SpecVersion != 0)
        info.text("Spec version",
                  usprintf("%X.%X", header.SpecVersion >> 4, header.SpecVersion & INTEL_FSP_INFO_SPEC_MINOR_MASK));
    info.number("Header revision", header.HeaderRevision);
    info.text("Image ID", imageId);
    info.text("Image revision", revisionText(header));
    info.size("Image size", header.ImageSize);
    info.hex("Image base", header.ImageBase, 8);
    addAttributes(header, info);
    info.hex("Configuration offset", header.ConfigurationOffset);
    info.size("Configuration size", header.ConfigurationSize);
    addFunctions(header, info);
    if (fsp.extended.Signature != 0) {
        info.text("Producer ID", fieldText(fsp.extended.ProducerId, sizeof(fsp.extended.ProducerId)));
        info.hex("Producer revision", fsp.extended.ProducerRevision);
        info.size("Producer data size", fsp.extended.ProducerDataSize);
    }
    if (fsp.patches.Signature != 0)
        info.number("Patches", fsp.patches.PatchCount);

    const UINT8 subtype = subtypeOfComponent(header);
    const UModelIndex index =
        context.model->addItem(localOffset, Types::FspInfoHeader, subtype, UString("FSP info header"), imageId,
                               info.lines(), data, UByteArray(), UByteArray(), parent);
    addReferences(context, header, index);
    if (subtype == Subtypes::FspMInfoHeader || subtype == Subtypes::FspSInfoHeader)
        context.verifyLater(ItemLists::IntelFspInfoHeaders, index);
    return U_SUCCESS;
}

UINT32 intelFspComponentSize(const TreeModel* model, const UModelIndex & infoHeader)
{
    INTEL_FSP_INFO_HEADER header;
    const UByteArray bytes = model->header(infoHeader);
    return readInfoHeader(ByteReader(bytes), 0, header) ? (UINT32)header.ImageSize : 0;
}
