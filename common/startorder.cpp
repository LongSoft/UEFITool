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

bool isMovableDriver(const UByteArray & file)
{
    EFI_FFS_FILE_HEADER header = { };
    if (!ByteReader(file).read(0, header) || isAprioriGuid(file))
        return false;
    switch (header.Type) {
        case EFI_FV_FILETYPE_FREEFORM:
        case EFI_FV_FILETYPE_DRIVER:
        case EFI_FV_FILETYPE_APPLICATION:
        case EFI_FV_FILETYPE_MM:
        case EFI_FV_FILETYPE_COMBINED_MM_DXE:
        case EFI_FV_FILETYPE_MM_STANDALONE:   return true;
    }
    return false;
}

bool isMovableDriver(const TreeModel & model, const UModelIndex & file)
{
    return model.type(file) == Types::File && isMovableDriver(model.header(file));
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
