/* startorder.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "startorder.h"

#include <algorithm>

#include "bytereader.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_section.h"
#include "types.h"
#include "utility.h"

extern const UByteArray EFI_CPU_ARCH_PROTOCOL_GUID // 26BACCB1-6F42-11D4-BCE7-0080C73C8881
    ("\xB1\xCC\xBA\x26\x42\x6F\xD4\x11\xBC\xE7\x00\x80\xC7\x3C\x88\x81", 16);
extern const UByteArray EFI_TIMER_ARCH_PROTOCOL_GUID // 26BACCB3-6F42-11D4-BCE7-0080C73C8881
    ("\xB3\xCC\xBA\x26\x42\x6F\xD4\x11\xBC\xE7\x00\x80\xC7\x3C\x88\x81", 16);
extern const UByteArray HARDWARE_INTERRUPT_PROTOCOL_GUID // 2890B3EA-053D-1643-AD0C-D64808DA3FF1
    ("\xEA\xB3\x90\x28\x3D\x05\x43\x16\xAD\x0C\xD6\x48\x08\xDA\x3F\xF1", 16);
extern const UByteArray HARDWARE_INTERRUPT_2_PROTOCOL_GUID // 32898322-2DA1-474A-BAAA-F3F7CF569470
    ("\x22\x83\x89\x32\xA1\x2D\x4A\x47\xBA\xAA\xF3\xF7\xCF\x56\x94\x70", 16);
extern const UByteArray EFI_LEGACY_8259_PROTOCOL_GUID // 38321DBA-4FE0-4E17-8AEC-413055EAEDC1
    ("\xBA\x1D\x32\x38\xE0\x4F\x17\x4E\x8A\xEC\x41\x30\x55\xEA\xED\xC1", 16);

bool isStartedType(const UINT8 type)
{
    switch (type) {
        case EFI_FV_FILETYPE_SECURITY_CORE:
        case EFI_FV_FILETYPE_PEI_CORE:
        case EFI_FV_FILETYPE_DXE_CORE:
        case EFI_FV_FILETYPE_PEIM:
        case EFI_FV_FILETYPE_DRIVER:
        case EFI_FV_FILETYPE_COMBINED_PEIM_DRIVER:
        case EFI_FV_FILETYPE_MM:
        case EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE:
        case EFI_FV_FILETYPE_COMBINED_MM_DXE:
        case EFI_FV_FILETYPE_MM_CORE:
        case EFI_FV_FILETYPE_MM_STANDALONE:
        case EFI_FV_FILETYPE_MM_CORE_STANDALONE:    return true;
    }
    return false;
}

bool isStartedFile(const TreeModel & model, const UModelIndex & file)
{
    return model.type(file) == Types::File && isStartedType(model.subtype(file));
}

static bool isAprioriGuid(const UByteArray & file)
{
    const UByteArray guid = file.left((int)sizeof(EFI_GUID));
    return guid == EFI_PEI_APRIORI_FILE_GUID || guid == EFI_DXE_APRIORI_FILE_GUID;
}

static bool isAprioriFile(const TreeModel & model, const UModelIndex & file)
{
    return model.type(file) == Types::File && isAprioriGuid(model.header(file));
}

// Reads the dependencies that the sections of a file state, false if they can't be read
static bool readDependencies(const UByteArray & file, UByteArray & dependencies)
{
    const ByteReader reader(file);
    UINT64 offset = sizeof(EFI_FFS_FILE_HEADER);
    while (offset < (UINT64)file.size()) {
        EFI_COMMON_SECTION_HEADER header = { };
        if (!reader.read(offset, header))
            return false;
        const UINT32 size = uint24ToUint32(header.Size);
        if (size < sizeof(header) || offset + size > (UINT64)file.size())
            return false;
        if (header.Type == EFI_SECTION_DXE_DEPEX || header.Type == EFI_SECTION_MM_DEPEX)
            dependencies += file.mid((int)offset, (int)size);
        offset += ALIGN4((UINT64)size);
    }
    return true;
}

// Whether a driver names a protocol of the CPU, the timer or interrupts and doesn't state that it needs it.
// Firmware starts one without dependencies behind all drivers that publish these
static bool hidesInterruptNeed(const UByteArray & file)
{
    const UByteArray* const protocols[] = { &EFI_CPU_ARCH_PROTOCOL_GUID, &EFI_TIMER_ARCH_PROTOCOL_GUID,
                                            &HARDWARE_INTERRUPT_PROTOCOL_GUID, &HARDWARE_INTERRUPT_2_PROTOCOL_GUID,
                                            &EFI_LEGACY_8259_PROTOCOL_GUID };
    UByteArray dependencies;
    const bool isReadable = readDependencies(file, dependencies);
    if (isReadable && dependencies.isEmpty())
        return false;
    for (size_t i = 0; i < sizeof(protocols) / sizeof(protocols[0]); i++) {
        const bool isStated = isReadable && dependencies.indexOf(*protocols[i]) >= 0;
        if (!isStated && file.indexOf(*protocols[i]) >= 0)
            return true;
    }
    return false;
}

bool isMovableDriver(const UByteArray & file)
{
    EFI_FFS_FILE_HEADER header = { };
    if (!ByteReader(file).read(0, header) || isAprioriGuid(file))
        return false;
    switch (header.Type) {
        case EFI_FV_FILETYPE_FREEFORM:
        case EFI_FV_FILETYPE_APPLICATION:     return true;
        case EFI_FV_FILETYPE_DRIVER:
        case EFI_FV_FILETYPE_MM:
        case EFI_FV_FILETYPE_COMBINED_MM_DXE:
        case EFI_FV_FILETYPE_MM_STANDALONE:   return !hidesInterruptNeed(file);
    }
    return false;
}

bool isMovableDriver(const TreeModel & model, const UModelIndex & file)
{
    return model.type(file) == Types::File && isMovableDriver(model.full(file));
}

bool holdsDriversOnly(const TreeModel & model, const UModelIndex & volume)
{
    bool hasDriver = false;
    for (int i = 0; i < model.rowCount(volume); i++) {
        const UModelIndex file = model.index(i, 0, volume);
        if (model.type(file) != Types::File)
            continue;
        switch (model.subtype(file)) {
            case EFI_FV_FILETYPE_SECURITY_CORE:
            case EFI_FV_FILETYPE_PEI_CORE:             return false;
            case EFI_FV_FILETYPE_DXE_CORE:
            case EFI_FV_FILETYPE_DRIVER:
            case EFI_FV_FILETYPE_COMBINED_PEIM_DRIVER:
            case EFI_FV_FILETYPE_MM:
            case EFI_FV_FILETYPE_COMBINED_MM_DXE:
            case EFI_FV_FILETYPE_MM_CORE:
            case EFI_FV_FILETYPE_MM_STANDALONE:
            case EFI_FV_FILETYPE_MM_CORE_STANDALONE:   hasDriver = true; break;
        }
    }
    return hasDriver;
}

std::set<std::string> aprioriGuids(const TreeModel & model, const UModelIndex & volume)
{
    std::set<std::string> guids;
    for (int i = 0; i < model.rowCount(volume); i++) {
        const UModelIndex file = model.index(i, 0, volume);
        if (!isAprioriFile(model, file))
            continue;
        for (int j = 0; j < model.rowCount(file); j++) {
            const UModelIndex section = model.index(j, 0, file);
            if (model.type(section) != Types::Section || model.subtype(section) != EFI_SECTION_RAW)
                continue;
            const UByteArray body = model.body(section);
            const int size = (int)sizeof(EFI_GUID);
            for (int start = 0; start <= body.size() - size; start += size)
                guids.insert(std::string(body.constData() + start, sizeof(EFI_GUID)));
        }
    }
    return guids;
}

size_t changedPlaces(const std::vector<size_t> & places)
{
    // The others are the longest run of rising numbers. For each length of such a run, the lowest number that
    // one can end with
    std::vector<size_t> ends;
    for (size_t i = 0; i < places.size(); i++) {
        const std::vector<size_t>::iterator end = std::lower_bound(ends.begin(), ends.end(), places[i]);
        if (end == ends.end())
            ends.push_back(places[i]);
        else
            *end = places[i];
    }
    return places.size() - ends.size();
}
