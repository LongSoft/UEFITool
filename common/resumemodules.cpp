/* resumemodules.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Finds PEI modules that drivers can run during the resume from S3.
 */

#include "resumemodules.h"

#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "formats/uefi/uefi_file.h"
#include "messages.h"
#include "parsercontext.h"
#include "treemodel.h"
#include "types.h"
#include "ubytearray.h"
#include "ustring.h"
#include "utility.h"

static const size_t MAX_LISTED_MODULES = 4; // Real volumes have up to three of them

// The executables of a volume, sorted by the phase that runs them
struct PhaseVolume {
    PhaseVolume() : hasDrivers(false), hasPeiCore(false) { }

    UModelIndex volume;
    std::vector<UModelIndex> modules; // Files with PEI modules
    bool hasDrivers;
    bool hasPeiCore;
};

// The bytes of GUIDs, and whether a driver has them
typedef std::map<std::string, bool> FoundGuids;

static bool runsInDxe(const UINT8 fileType)
{
    switch (fileType) {
        case EFI_FV_FILETYPE_DXE_CORE:
        case EFI_FV_FILETYPE_DRIVER:
        case EFI_FV_FILETYPE_MM:
        case EFI_FV_FILETYPE_COMBINED_MM_DXE:
        case EFI_FV_FILETYPE_MM_CORE:
        case EFI_FV_FILETYPE_MM_STANDALONE:
        case EFI_FV_FILETYPE_MM_CORE_STANDALONE: return true;
        default:                                 return false;
    }
}

static std::string fileGuid(const TreeModel* model, const UModelIndex & file)
{
    return byteString(model->header(file).left(sizeof(EFI_GUID)));
}

// The volumes that have PEI modules next to drivers. One with the PEI core is where the PEI phase runs from
static std::vector<PhaseVolume> mixedVolumes(const TreeModel* model, const std::vector<UModelIndex> & executables)
{
    std::vector<PhaseVolume> volumes;
    std::map<const void*, size_t> positions;
    for (size_t i = 0; i < executables.size(); i++) {
        const UModelIndex file = model->findParentOfType(executables[i], Types::File);
        const UModelIndex volume = model->parent(file);
        if (!file.isValid() || !volume.isValid() || model->type(volume) != Types::Volume)
            continue;
        const std::pair<std::map<const void*, size_t>::iterator, bool> position =
            positions.insert(std::make_pair(static_cast<const void*>(volume.internalPointer()), volumes.size()));
        if (position.second) {
            volumes.push_back(PhaseVolume());
            volumes.back().volume = volume;
        }
        PhaseVolume & found = volumes[position.first->second];
        const UINT8 fileType = model->subtype(file);
        if (fileType == EFI_FV_FILETYPE_PEIM)
            found.modules.push_back(file);
        else if (fileType == EFI_FV_FILETYPE_PEI_CORE || fileType == EFI_FV_FILETYPE_SECURITY_CORE)
            found.hasPeiCore = true;
        else if (runsInDxe(fileType))
            found.hasDrivers = true;
    }

    std::vector<PhaseVolume> mixed;
    for (size_t i = 0; i < volumes.size(); i++) {
        if (volumes[i].hasDrivers && !volumes[i].hasPeiCore && !volumes[i].modules.empty())
            mixed.push_back(volumes[i]);
    }
    return mixed;
}

// Marks the GUIDs that are in the data, at any offset
static void findGuids(const UByteArray & data, FoundGuids & guids)
{
    std::vector<bool> firstBytes((size_t)UINT16_MAX + 1, false);
    for (FoundGuids::const_iterator it = guids.begin(); it != guids.end(); ++it) {
        LE_UINT16 start = 0;
        if (it->second || it->first.size() != sizeof(EFI_GUID))
            continue;
        memcpy(&start, it->first.data(), sizeof(start));
        firstBytes[start] = true;
    }
    const char* const bytes = data.constData();
    const size_t size = (size_t)data.size();
    for (size_t offset = 0; offset + sizeof(EFI_GUID) <= size; offset++) {
        LE_UINT16 start = 0;
        memcpy(&start, bytes + offset, sizeof(start));
        if (!firstBytes[start])
            continue;
        const FoundGuids::iterator found = guids.find(std::string(bytes + offset, sizeof(EFI_GUID)));
        if (found != guids.end())
            found->second = true;
    }
}

static UString namesText(const TreeModel* model, const std::vector<UModelIndex> & files)
{
    UString names;
    for (size_t i = 0; i < files.size() && i < MAX_LISTED_MODULES; i++) {
        if (i > 0)
            names += UString(", ");
        const UString text = model->text(files[i]);
        names += text.isEmpty() ? model->name(files[i]) : text;
    }
    if (files.size() > MAX_LISTED_MODULES)
        names += usprintf(" and %u more", (UINT32)(files.size() - MAX_LISTED_MODULES));
    return names;
}

static void reportVolume(ParserContext & context, const PhaseVolume & volume, const FoundGuids & guids)
{
    const TreeModel* model = context.model;
    std::vector<UModelIndex> referenced;
    for (size_t i = 0; i < volume.modules.size(); i++) {
        const FoundGuids::const_iterator found = guids.find(fileGuid(model, volume.modules[i]));
        if (found != guids.end() && found->second)
            referenced.push_back(volume.modules[i]);
    }
    if (referenced.empty())
        return;
    UString subject("DXE volume has a PEI module that a driver refers to, so S3 resume may run it: ");
    if (referenced.size() > 1)
        subject = UString("DXE volume has PEI modules that a driver refers to, so S3 resume may run them: ");
    context.msgWarning(ImageMessages::ResumeModules, subject + namesText(model, referenced), volume.volume);
}

void reportResumeModules(ParserContext & context)
{
    const TreeModel* model = context.model;
    const std::vector<UModelIndex> & executables = context.itemsToVerify[ItemLists::EfiExecutables];
    const std::vector<PhaseVolume> volumes = mixedVolumes(model, executables);
    FoundGuids guids;
    for (size_t i = 0; i < volumes.size(); i++) {
        for (size_t j = 0; j < volumes[i].modules.size(); j++)
            guids.insert(std::make_pair(fileGuid(model, volumes[i].modules[j]), false));
    }
    if (guids.empty())
        return;
    for (size_t i = 0; i < executables.size(); i++) {
        const UModelIndex file = model->findParentOfType(executables[i], Types::File);
        if (!file.isValid() || !runsInDxe(model->subtype(file)))
            continue;
        const UByteArray body = model->body(executables[i]);
        if (!context.takeHashingBudget((UINT64)body.size()))
            break;
        findGuids(body, guids);
    }
    for (size_t i = 0; i < volumes.size(); i++)
        reportVolume(context, volumes[i], guids);
}
