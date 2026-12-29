/* buildoutcome.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "buildoutcome.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <string>

#include "builderfields.h"
#include "bytereader.h"
#include "compression/lz4.h"
#include "formats/controllers/microchip_manifest.h"
#include "formats/coreboot/coreboot_cbfs.h"
#include "formats/coreboot/coreboot_vboot.h"
#include "formats/intel/intel_acm.h"
#include "formats/intel/intel_bios_guard.h"
#include "formats/intel/intel_boot_guard.h"
#include "formats/intel/intel_flash_descriptor.h"
#include "formats/intel/intel_fsp.h"
#include "formats/intel/intel_microcode.h"
#include "formats/intel/intel_pfr.h"
#include "formats/intel/intel_platform_boot_policy.h"
#include "formats/intel/intel_ppam.h"
#include "formats/lenovo/lenovo_tcpa_block.h"
#include "formats/microsoft/microsoft_slic.h"
#include "formats/misc/fasr_manifest.h"
#include "formats/phoenix/phoenix_volume.h"
#include "formats/qualcomm/qualcomm_image.h"
#include "formats/uefi/uefi_capsule.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_pe.h"
#include "formats/uefi/uefi_section.h"
#include "formats/uefi/uefi_volume.h"
#include "itemplaces.h"
#include "packedstream.h"
#include "protectedranges.h"
#include "records.h"
#include "renewedhashes.h"
#include "treecomparison.h"
#include "types.h"
#include "utef/places.h"
#include "utility.h"
#include "volumeversion.h"

static const char* const REPORT_IT = "Please report this with the log, as it is a fault of the program";
static const char* const OPEN_FLASH_IMAGE = "Open the flash image itself, and change that";
static const char* const FOR_ROOM = ", as there was too little room";

UString riskName(const UINT8 risk)
{
    switch (risk) {
        case RiskKinds::BrokenHash:     return UString("broken-hash");
        case RiskKinds::UnverifiedHash: return UString("unverified-hash");
        case RiskKinds::Recovery:       return UString("recovery");
        case RiskKinds::MovedTarget:    return UString("moved-target");
        case RiskKinds::WrongChecksum:  return UString("wrong-checksum");
        case RiskKinds::OwnFile:        return UString("own-file");
        case RiskKinds::StartOrder:     return UString("start-order");
        case RiskKinds::VolumeVersion:  return UString("volume-version");
        case RiskKinds::LargerWindow:   return UString("larger-window");
    }
    return UString();
}

static UString riskText(const UINT8 risk)
{
    switch (risk) {
        case RiskKinds::BrokenHash:
            return UString("Hashes or signatures that are right won't be any more. Firmware that checks them can "
                           "refuse to start or to take the image");
        case RiskKinds::UnverifiedHash:
            return UString("Hashes or signatures that can't be checked here may break");
        case RiskKinds::Recovery:
            return UString("Something changes that the machine needs to start or to recover from a bad image");
        case RiskKinds::MovedTarget: return UString("Addresses in the image lead to something else than before");
        case RiskKinds::WrongChecksum:
            return UString("Checksums don't fit their data any more, and aren't corrected here. What checks them "
                           "can refuse the data");
        case RiskKinds::StartOrder:
            return UString(
                "Drivers start in another order than before. Most firmware doesn't count on that order, "
                "but nothing here can tell");
        case RiskKinds::VolumeVersion:
            return UString(
                "A volume changes from FFSv2 to FFSv3, as something in it gets larger than 16 MB. Only a "
                "start shows whether all of the firmware can read it");
        case RiskKinds::LargerWindow:
            return UString(
                "Data is packed with a larger LZMA window than before, as nothing else made enough room. "
                "Firmware may not be able to unpack it, and nothing here can tell");
    }
    return UString("There are warnings or errors about the new data");
}

static bool isIn(const TreeModel & model, const UModelIndex & index, const UModelIndex & holder)
{
    UModelIndex item = index;
    while (item.isValid() && item != holder)
        item = model.parent(item);
    return item.isValid();
}

UString nameOf(const TreeModel & model, const UModelIndex & index)
{
    if (!index.isValid())
        return UString("The item");
    UString name = model.name(index);
    if (model.type(index) == Types::File && !model.text(index).isEmpty())
        name = model.text(index);
    if (model.type(index) == Types::CbfsFile && !model.text(index).isEmpty())
        name += UString(" ") + model.text(index);
    const UModelIndex file = model.findParentOfType(index, Types::File);
    if (model.type(index) == Types::Section && file.isValid())
        name += UString(" of ") + nameOf(model, file);
    return name;
}

bool isBesideUpdate(const TreeModel & model, const ItemInsertion & insertion)
{
    return insertion.place != InsertPlaces::Into && model.type(insertion.index) == Types::IntelMicrocode;
}

UString faultOfUpdate(const UByteArray & bytes)
{
    if (!isIntelMicrocodeUpdate(bytes))
        return UString("The new data isn't a single microcode update of the size its header states");
    if (!hasRightMicrocodeChecksum(bytes))
        return UString("The checksum of the new microcode update is wrong");
    return UString();
}

UString positionOf(const TreeModel & model, const UModelIndex & index)
{
    if (!model.inImage(index))
        return pathOf(index) + UString(" in packed data");
    return pathOf(index) + usprintf(" at %Xh", model.base(index));
}

static OutcomeLine lineOf(const UModelIndex & index, const UString & text)
{
    const OutcomeLine line = { index, text };
    return line;
}

static BuildRefusal refusalOfKind(const UINT8 kind, const OutcomeLine & tried, const OutcomeLine & inTheWay,
                                  const UString & waysOut)
{
    const BuildRefusal refusal = { kind, ReplaceErrors::None, 0, tried, inTheWay, waysOut };
    return refusal;
}

// The items that get other bytes or neighbors. One that is only kept in place isn't changed
static std::vector<UModelIndex> changedItems(const ItemChanges & changes)
{
    std::vector<UModelIndex> items;
    for (size_t i = 0; i < changes.replacements.size(); i++)
        items.push_back(changes.replacements[i].index);
    for (size_t i = 0; i < changes.insertions.size(); i++)
        items.push_back(changes.insertions[i].index);
    items.insert(items.end(), changes.removals.begin(), changes.removals.end());
    return items;
}

// Whether an item is a file that loads others, of which there is one for each phase of the start
static bool isCore(const TreeModel & model, const UModelIndex & index)
{
    if (model.type(index) != Types::File)
        return false;
    switch (model.subtype(index)) {
        case EFI_FV_FILETYPE_SECURITY_CORE:
        case EFI_FV_FILETYPE_PEI_CORE:
        case EFI_FV_FILETYPE_DXE_CORE:
        case EFI_FV_FILETYPE_MM_CORE:
        case EFI_FV_FILETYPE_MM_CORE_STANDALONE: return true;
        default:                                 return false;
    }
}

static void collectCores(const TreeModel & model, const UModelIndex & index, std::vector<UModelIndex> & cores)
{
    if (isCore(model, index))
        cores.push_back(index);
    for (int i = 0; i < model.rowCount(index); i++)
        collectCores(model, model.index(i, 0, index), cores);
}

// The processor that an executable image is for, or 0 if it can't be told
static UINT16 machineOf(const UByteArray & image)
{
    const ByteReader reader(image);
    EFI_IMAGE_TE_HEADER teHeader = { };
    EFI_IMAGE_DOS_HEADER dosHeader = { };
    EFI_IMAGE_PE_HEADER peHeader = { };
    EFI_IMAGE_FILE_HEADER fileHeader = { };
    UINT16 machine = 0;
    if (reader.read(0, teHeader) && teHeader.Signature == EFI_IMAGE_TE_SIGNATURE) {
        machine = teHeader.Machine;
    }
    else if (reader.read(0, dosHeader) && dosHeader.e_magic == EFI_IMAGE_DOS_SIGNATURE) {
        const bool isPe =
            reader.read(dosHeader.e_lfanew, peHeader) && peHeader.Signature == EFI_IMAGE_PE_SIGNATURE;
        if (isPe && reader.read((UINT64)dosHeader.e_lfanew + sizeof(peHeader), fileHeader))
            machine = fileHeader.Machine;
    }
    // These are names for one kind of processor
    const bool isArm = machine == EFI_IMAGE_FILE_MACHINE_THUMB || machine == EFI_IMAGE_FILE_MACHINE_ARMNT;
    return isArm ? (UINT16)EFI_IMAGE_FILE_MACHINE_ARM : machine;
}

// The processors that the code of a file is for, without the files in it
static void collectMachines(const TreeModel & model, const UModelIndex & index, std::set<UINT16> & machines)
{
    const UINT8 subtype = model.subtype(index);
    const bool isCode = subtype == EFI_SECTION_PE32 || subtype == EFI_SECTION_TE;
    if (isCode && model.type(index) == Types::Section)
        machines.insert(machineOf(model.body(index)));
    for (int i = 0; i < model.rowCount(index); i++) {
        const UModelIndex child = model.index(i, 0, index);
        if (model.type(child) != Types::File)
            collectMachines(model, child, machines);
    }
}

// Whether none of the new code is for a processor that the old code was for. Any processor runs byte code
static bool isForOthers(const std::set<UINT16> & newMachines, const std::set<UINT16> & oldMachines)
{
    for (std::set<UINT16>::const_iterator i = newMachines.begin(); i != newMachines.end(); ++i) {
        if (*i == 0 || *i == EFI_IMAGE_FILE_MACHINE_EBC || oldMachines.count(*i) > 0)
            return false;
    }
    return !newMachines.empty() && oldMachines.count(0) == 0 && oldMachines.count(EFI_IMAGE_FILE_MACHINE_EBC) == 0;
}

static UString machineNames(const std::set<UINT16> & machines)
{
    UString names;
    for (std::set<UINT16>::const_iterator i = machines.begin(); i != machines.end(); ++i) {
        if (i != machines.begin())
            names += UString(" and ");
        names += machineTypeToUString(*i);
    }
    return names;
}

// The volumes that hold the reset vector, in the order of the tree
static void collectResetVolumes(const TreeModel & model, const UModelIndex & index,
                                std::vector<UModelIndex> & volumes)
{
    const std::vector<ItemRecord> records = model.records(index, RecordKinds::RecoveryPath);
    for (size_t i = 0; i < records.size(); i++) {
        RECOVERY_PATH_RECORD pathRecord = { };
        if (ByteReader(records[i].data).read(0, pathRecord)
            && pathRecord.reason == RecoveryPathReasons::ResetVectorVolume)
            volumes.push_back(index);
    }
    for (int i = 0; i < model.rowCount(index); i++)
        collectResetVolumes(model, model.index(i, 0, index), volumes);
}

// Whether the image can be what a flash chip holds. A chip lies at a multiple of 64 KB in the address space, while
// the headers around a flash image in a file or capsule move it to another place
static bool canBeFlashImage(const TreeModel & model)
{
    static const UINT64 FLASH_ALIGNMENT = 0x10000;
    ADDRESS_MAPPING_RECORD mappingRecord = { };
    return model.record(model.index(0, 0), mappingRecord) && mappingRecord.addressDiff % FLASH_ALIGNMENT == 0;
}

// Whether data can take the place of a microcode update: another one, or one that empty bytes fill up to the old
// size, or only those
static bool canReplaceUpdate(const UByteArray & bytes, const UINT32 oldSize)
{
    if (isIntelMicrocodeUpdate(bytes))
        return true;
    if ((UINT32)bytes.size() != oldSize)
        return false;
    INTEL_MICROCODE_HEADER header = { };
    const UINT32 size = readIntelMicrocodeHeader(ByteReader(bytes), 0, header);
    return size < oldSize && isEmptyPlace(bytes.mid((int)size));
}

// Firmware takes one update from the place that an entry of the FIT leads to, and goes from one to the next by the
// sizes that they state. Nobody would find what is behind the first one in the new data
static void refuseOtherData(const TreeModel & model, const ItemChanges & changes,
                            std::vector<BuildRefusal> & refusals)
{
    for (size_t i = 0; i < changes.replacements.size(); i++) {
        const ItemReplacement & change = changes.replacements[i];
        UByteArray bytes = change.bytes;
        if (change.isBody)
            bytes = model.header(change.index) + bytes + model.tail(change.index);
        const UINT32 size = model.fullSize(change.index);
        if (model.type(change.index) != Types::IntelMicrocode || canReplaceUpdate(bytes, size))
            continue;
        BuildRefusal refusal = refusalOfKind(
            RefusalKinds::Build,
            lineOf(change.index,
                   UString("The new data isn't a single microcode update of the size its header states")),
            lineOf(change.index,
                   UString("Firmware takes only one update from each place, by the size in its header")),
            usprintf("Use one update with its header. Empty bytes behind it can fill it up to the old size of "
                     "%Xh bytes",
                     size));
        refusal.error = ReplaceErrors::OtherSize;
        refusals.push_back(refusal);
    }
}

// The same for data that is to become one more update
static void refuseOtherUpdates(const TreeModel & model, const ItemChanges & changes,
                               std::vector<BuildRefusal> & refusals)
{
    for (size_t i = 0; i < changes.insertions.size(); i++) {
        const ItemInsertion & insertion = changes.insertions[i];
        const UString fault = faultOfUpdate(insertion.bytes);
        if (!isBesideUpdate(model, insertion) || fault.isEmpty())
            continue;
        UString reason("A CPU doesn't take such an update");
        UString waysOut("Use one that is whole");
        if (!isIntelMicrocodeUpdate(insertion.bytes)) {
            reason = UString("Firmware takes only one update from each place, by the size in its header");
            waysOut = UString("Use one update with its header");
        }
        BuildRefusal refusal = refusalOfKind(RefusalKinds::Build, lineOf(insertion.index, fault),
                                             lineOf(insertion.index, reason), waysOut);
        refusal.error = ReplaceErrors::NotPlaceable;
        refusals.push_back(refusal);
    }
}

// Collects the updates in an item that are still there after some changes, or have a new one next to them
static void collectUpdatesLeft(const TreeModel & model, const ItemChanges & changes, const UModelIndex & index,
                               std::vector<UModelIndex> & updates)
{
    bool isLeft = std::find(changes.removals.begin(), changes.removals.end(), index) == changes.removals.end();
    for (size_t i = 0; i < changes.insertions.size() && !isLeft; i++)
        isLeft = changes.insertions[i].index == index;
    if (isLeft && model.type(index) == Types::IntelMicrocode)
        updates.push_back(index);
    for (int i = 0; i < model.rowCount(index); i++)
        collectUpdatesLeft(model, changes, model.index(i, 0, index), updates);
}

static UString cantBeRemoved(const TreeModel & model, const UModelIndex & update)
{
    UINT32 cpuId = 0;
    (void)microcodeCpuIdOf(model, update, cpuId);
    return usprintf("The microcode update for CPU %X can't be removed", cpuId);
}

// Nothing tells whether a machine starts when its FIT has no update at all
static void refuseLastUpdates(const TreeModel & model, const ItemChanges & changes,
                              std::vector<BuildRefusal> & refusals)
{
    std::vector<UModelIndex> removed;
    for (size_t i = 0; i < changes.removals.size(); i++) {
        if (model.type(changes.removals[i]) == Types::IntelMicrocode)
            removed.push_back(changes.removals[i]);
    }
    if (removed.empty())
        return;
    ItemPlaces places(&model);
    std::vector<UModelIndex> left;
    collectUpdatesLeft(model, changes, model.index(0, 0), left);
    std::set<const void*> fits; // Those that still lead to an update
    for (size_t i = 0; i < left.size(); i++) {
        const std::vector<UModelIndex> entries = places.entriesLeadingTo(left[i]);
        for (size_t k = 0; k < entries.size(); k++)
            fits.insert(model.parent(entries[k]).internalPointer());
    }
    for (size_t i = 0; i < removed.size(); i++) {
        const std::vector<UModelIndex> entries = places.entriesLeadingTo(removed[i]);
        size_t number = 0;
        while (number < entries.size() && fits.count(model.parent(entries[number]).internalPointer()) > 0)
            number++;
        if (number == entries.size())
            continue;
        BuildRefusal refusal = refusalOfKind(
            RefusalKinds::Build, lineOf(removed[i], cantBeRemoved(model, removed[i])),
            lineOf(entries[number],
                   UString("It is the last one that the FIT leads to, and some machines don't start without one")),
            UString("Insert another one beside it in the same go"));
        refusal.error = ReplaceErrors::HasToStay;
        refusals.push_back(refusal);
    }
}

std::vector<BuildRefusal> refusalsBefore(const TreeModel & model, const ItemChanges & changes)
{
    std::vector<BuildRefusal> refusals;
    refuseOtherData(model, changes, refusals);
    refuseOtherUpdates(model, changes, refusals);
    refuseLastUpdates(model, changes, refusals);
    const std::vector<UModelIndex> items = changedItems(changes);
    const bool isFlashImage = canBeFlashImage(model);
    // A flash image can hold a capsule itself, for the next update or a recovery
    const char* const besideCapsule =
        isFlashImage ? "Change the flash image around the capsule" : OPEN_FLASH_IMAGE;
    for (size_t i = 0; i < items.size(); i++) {
        UModelIndex block = items[i];
        while (
            block.isValid()
            && (model.type(block) != Types::PfrBlock || model.subtype(block) != Subtypes::UpdateCapsulePfrBlock))
            block = model.parent(block);
        if (!block.isValid())
            continue;
        refusals.push_back(refusalOfKind(
            RefusalKinds::PfrCapsule,
            lineOf(items[i], nameOf(model, items[i]) + UString(" lies in an update capsule")),
            lineOf(block, UString("The capsule is signed as a whole, and only its vendor can sign it again")),
            UString(besideCapsule)));
    }
    // Some flash images have the volume with the reset vector in a file themselves
    std::vector<UModelIndex> volumes;
    if (!items.empty() && !isFlashImage)
        collectResetVolumes(model, model.index(0, 0), volumes);
    for (size_t i = 0; i < volumes.size(); i++) {
        const UModelIndex file = model.findParentOfType(volumes[i], Types::File);
        if (!file.isValid())
            continue;
        refusals.push_back(refusalOfKind(
            RefusalKinds::Container,
            lineOf(items[0], UString("The image isn't what a flash chip holds, but only holds such an image")),
            lineOf(file, nameOf(model, file) + UString(" holds the flash image")), UString(OPEN_FLASH_IMAGE)));
        break;
    }
    return refusals;
}

// What the log says about an item with a result, empty if it says nothing
static UString logTextOf(const std::vector<BuildLogEntry> & log, const UModelIndex & index, const UINT8 result)
{
    for (size_t i = 0; i < log.size(); i++) {
        if (log[i].index == index && log[i].result == result)
            return log[i].text;
    }
    return UString();
}

// A text of the log that begins with a word, as the rest of a sentence about an item
static UString sentenceOn(const UString & name, const UString & text, const char* const begin,
                          const char* const word)
{
    if (!text.startsWith(UString(begin)))
        return name + UString(" ") + UString(word);
    return name + UString(" ") + UString(word) + text.mid((int)strlen(begin));
}

// The change that another one gets lost in
static UModelIndex changeAround(const TreeModel & model, const ItemChanges & changes, const UModelIndex & index)
{
    const std::vector<UModelIndex> items = changedItems(changes);
    for (size_t i = 0; i < items.size(); i++) {
        if (items[i] != index && isIn(model, index, items[i]))
            return items[i];
    }
    return index;
}

static bool holdsKeptItem(const TreeModel & model, const ItemChanges & changes, const UModelIndex & index)
{
    for (size_t i = 0; i < changes.kept.size(); i++) {
        if (index.isValid() && isIn(model, changes.kept[i], index))
            return true;
    }
    return false;
}

// Whether an item holds a microcode update that gets larger, or one more
static bool holdsLargerMicrocode(const TreeModel & model, const ItemChanges & changes, const UModelIndex & index)
{
    for (size_t i = 0; i < changes.replacements.size(); i++) {
        const ItemReplacement & change = changes.replacements[i];
        if (model.type(change.index) == Types::IntelMicrocode
            && !change.isBody
            && (UINT32)change.bytes.size() > model.fullSize(change.index)
            && isIn(model, change.index, index))
            return true;
    }
    for (size_t i = 0; i < changes.insertions.size(); i++) {
        if (isBesideUpdate(model, changes.insertions[i]) && isIn(model, changes.insertions[i].index, index))
            return true;
    }
    return false;
}

// Whether updates come or go next to an item, or it is one that goes
static bool hasOtherUpdatesAt(const TreeModel & model, const ItemChanges & changes, const UModelIndex & index)
{
    for (size_t i = 0; i < changes.insertions.size(); i++) {
        if (isBesideUpdate(model, changes.insertions[i]) && changes.insertions[i].index == index)
            return true;
    }
    return model.type(index) == Types::IntelMicrocode
        && std::find(changes.removals.begin(), changes.removals.end(), index) != changes.removals.end();
}

// Which update to use instead of one that is too large, in a sentence that has this verb
static UString smallerUpdate(const char* const verb, const ReplaceResult & result)
{
    if (result.largest == 0)
        return UString(verb) + UString(" a smaller update");
    return UString(verb) + usprintf(" a smaller update, of %Xh bytes at most", result.largest);
}

// What says that something points at an item, by the source of the reference
static OutcomeLine linePointingAt(const TreeModel & model, const UModelIndex & source)
{
    if (isMicrocodeEntry(&model, source))
        return lineOf(source, UString("An entry of the FIT leads into the middle of it"));
    if (model.type(source) == Types::IntelFitEntry)
        return lineOf(source, UString("An entry of the FIT leads to it: ") + nameOf(model, source));
    return lineOf(source, nameOf(model, source) + UString(" points at it"));
}

// A CBFS keeps its size, so a larger file needs an empty one, behind it or anywhere if it can move
static void explainNoCbfsRoom(const TreeModel & model, const ItemChanges & changes, const ReplaceResult & result,
                              const std::vector<BuildLogEntry> & log, BuildRefusal & refusal)
{
    const UString name = nameOf(model, result.index);
    const UString stays = logTextOf(log, result.index, BuildResults::Stays);
    refusal.tried.text = name + usprintf(" lacks %Xh bytes", result.missing);
    if (!stays.isEmpty())
        refusal.inTheWay = lineOf(result.index, sentenceOn(name, stays, "Stays", "stays"));
    else if (result.blockedBy.isValid())
        refusal.inTheWay = lineOf(result.blockedBy,
                                  nameOf(model, result.blockedBy)
                                      + UString(" is behind it, and no empty file has room for all of it"));
    else
        refusal.inTheWay = lineOf(result.index, UString("The CBFS ends behind it, and has no empty file for it"));
    const bool isKept = holdsKeptItem(model, changes, result.index);
    UString text("Use");
    if (isKept)
        text = UString("Let go of the item that is kept in place, or use");
    text += usprintf(" new data that needs %Xh bytes less", result.missing);
    if (isPackedCbfsFile(model.full(result.index)))
        text += UString(" when it is packed");
    refusal.waysOut = text;
}

// A FIT stays where it is, so new entries need room right behind it
static void explainFullFit(const TreeModel & model, const ReplaceResult & result, BuildRefusal & refusal)
{
    const UString hasNoUnused(", and the FIT has no unused entry");
    refusal.tried.text = nameOf(model, result.index) + usprintf(" lacks %Xh bytes", result.missing);
    refusal.inTheWay = lineOf(result.index, UString("Nothing is behind it that could give it room") + hasNoUnused);
    if (result.blockedBy.isValid())
        refusal.inTheWay =
            lineOf(result.blockedBy, nameOf(model, result.blockedBy) + UString(" is behind it") + hasNoUnused);
    refusal.waysOut = UString("Replace an update that the FIT leads to instead");
}

static void explainNoRoom(const TreeModel & model, const ItemChanges & changes, const ReplaceResult & result,
                          const std::vector<BuildLogEntry> & log, BuildRefusal & refusal)
{
    refusal.tried.text = nameOf(model, result.index) + usprintf(" lacks %Xh bytes", result.missing);
    if (result.hasOtherOrders)
        refusal.tried.text += UString(", also with its files in another order");
    refusal.waysOut = UString("Remove a file from it, or use a smaller one");
    const bool isForMicrocode = holdsLargerMicrocode(model, changes, result.index);
    if (isForMicrocode)
        refusal.waysOut = smallerUpdate("Use", result);
    if (model.type(result.blockedBy) == Types::IntelFitEntry) {
        refusal.inTheWay = lineOf(result.blockedBy, UString("An entry of the FIT leads to the empty place there"));
        return;
    }
    if (!result.blockedBy.isValid()) {
        refusal.inTheWay = lineOf(result.index, UString("It can't grow, as the image keeps its size"));
        return;
    }
    const UString stays = logTextOf(log, result.blockedBy, BuildResults::Stays);
    refusal.inTheWay =
        lineOf(result.blockedBy, sentenceOn(nameOf(model, result.blockedBy), stays, "Stays", "stays"));
    if (holdsKeptItem(model, changes, result.blockedBy))
        refusal.waysOut = UString("Let go of the item that is kept in place, remove a file, or use a smaller one");
    if (isForMicrocode && holdsKeptItem(model, changes, result.blockedBy))
        refusal.waysOut = UString("Let go of the item that is kept in place, or ") + smallerUpdate("use", result);
}

// An update in the way of a larger one can only move when the entries of a FIT that lead to it can follow
static void explainMicrocodeStays(const TreeModel & model, const ItemChanges & changes,
                                  const ReplaceResult & result, BuildRefusal & refusal)
{
    UINT32 cpuId = 0;
    (void)microcodeCpuIdOf(model, result.index, cpuId);
    refusal.tried.text = usprintf("The update for CPU %X would move", cpuId);
    refusal.waysOut = smallerUpdate("Use", result);
    if (holdsKeptItem(model, changes, result.index)) {
        refusal.inTheWay = lineOf(result.index, UString("It is to be kept in place"));
        refusal.waysOut =
            UString("Let go of the update that is kept in place, or ") + smallerUpdate("use", result);
    }
    else if (result.blockedBy.isValid())
        refusal.inTheWay = linePointingAt(model, result.blockedBy);
    else
        refusal.inTheWay = lineOf(result.index, UString("Nothing in the image says how firmware finds it"));
}

// An update that is to go or to get a neighbour, and can't
static void explainNoOtherUpdates(const TreeModel & model, const ItemChanges & changes,
                                  const ReplaceResult & result, BuildRefusal & refusal)
{
    const bool isRemoved =
        std::find(changes.removals.begin(), changes.removals.end(), result.index) != changes.removals.end();
    refusal.tried.text = UString("No update can be inserted at ") + nameOf(model, result.index);
    if (isRemoved)
        refusal.tried.text = cantBeRemoved(model, result.index);
    if (isMicrocodeEntry(&model, result.blockedBy)) {
        refusal.inTheWay =
            lineOf(result.blockedBy, UString("The FIT that leads to it gets other data in the same go"));
        refusal.waysOut = UString("Take one of the changes back");
        return;
    }
    refusal.inTheWay = lineOf(result.index, UString("Nothing in the image says how firmware finds it"));
    if (result.blockedBy.isValid())
        refusal.inTheWay = linePointingAt(model, result.blockedBy);
    refusal.waysOut = UString("Replace it with another one instead");
}

static void explainHasToStay(const TreeModel & model, const ItemChanges & changes, const ReplaceResult & result,
                             const std::vector<BuildLogEntry> & log, BuildRefusal & refusal)
{
    const UString failed = logTextOf(log, result.index, BuildResults::Failed);
    refusal.tried.text = sentenceOn(nameOf(model, result.index), failed, "Would move", "would move");
    refusal.inTheWay = lineOf(result.index, UString("It has to stay in its place"));
    if (result.blockedBy.isValid())
        refusal.inTheWay = linePointingAt(model, result.blockedBy);
    refusal.waysOut = UString("Use changes that keep the sizes of the items in front of it");
    if (holdsKeptItem(model, changes, result.index))
        refusal.waysOut = UString("Let go of the item that is kept in place, or keep the sizes in front of it");
}

static void explainOtherSize(const TreeModel & model, const ItemChanges & changes, const ReplaceResult & result,
                             const UString & failed, BuildRefusal & refusal)
{
    const UModelIndex around = model.parent(result.index);
    refusal.tried.text = nameOf(model, result.index) + UString(" can't have another size");
    refusal.inTheWay = lineOf(around, nameOf(model, around) + UString(" can't move what follows it"));
    refusal.waysOut = usprintf("Use data of the same size, which is %Xh bytes", model.fullSize(result.index));
    if (isPhoenixFile(&model, result.index))
        refusal.waysOut = usprintf("Use new data of the size of the old, so that the file keeps its %Xh bytes",
                                   model.fullSize(result.index));
    const UINT8 type = model.type(result.index);
    if (hasOtherUpdatesAt(model, changes, result.index)) {
        refusal.tried.text = UString("No update can come or go at ") + nameOf(model, result.index);
        refusal.waysOut = UString("Give the other data in ") + nameOf(model, around) + UString(" its old size");
    }
    else if (type == Types::IntelMicrocode || type == Types::AmdMicrocode)
        refusal.waysOut = UString("The updates in ")
            + nameOf(model, around)
            + UString(" can't move, so use one of the same size");
    bool isReplaced = false;
    for (size_t i = 0; i < changes.replacements.size(); i++)
        isReplaced =
            isReplaced || (changes.replacements[i].isBody && changes.replacements[i].index == result.index);
    if (isReplaced && holdsCbfsSegments(&model, result.index)) {
        refusal.inTheWay = lineOf(result.index, failed);
        refusal.waysOut = UString("Replace its segments instead, as the list of them follows then");
    }
}

// How much data an item can unpack to. The memory for that of a coreboot file can be larger than what it had
static UString sizeOfUnpackedData(const TreeModel & model, const UModelIndex & index)
{
    const bool isPacked = !model.hasEmptyUncompressedData(index);
    UINT32 size = model.bodySize(index);
    if (isPacked)
        size = (UINT32)model.uncompressedData(index).size();
    const UINT8 type = model.type(index);
    const bool isStated =
        type == Types::CbfsPayloadSegment || (type == Types::CbfsFile && model.subtype(index) != CBFS_FILE_FSP);
    UString text("Use one that has ");
    if (isPacked)
        text = UString("Use one that unpacks to ");
    if (!isStated)
        return text + usprintf("%Xh bytes", size);
    const CbfsStream old = cbfsStreamLike(&model, index, UByteArray());
    UINT32 most = old.memorySize;
    if (old.isStage && old.algorithm == COMPRESSION_ALGORITHM_LZ4)
        most -= std::min(most, (UINT32)LZ4_LEAST_SPARE_IN_PLACE);
    return text + usprintf("%Xh bytes at most", most);
}

// An item that gets too large for a volume of version 2, which can't become one of version 3
static BuildRefusal refusalOfVersion3(const UModelIndex & index, const UString & name, const OutcomeLine & problem)
{
    const UString text = name + UString(" gets larger than 16 MB, and FFSv2 can't hold that");
    BuildRefusal refusal =
        refusalOfKind(RefusalKinds::Build, lineOf(index, text), problem, UString("Use a smaller one"));
    refusal.error = ReplaceErrors::NeedsVersion3;
    return refusal;
}

// The name of the item that is too large. Next to a new one, the item of a result is only where that goes, and a
// volume is what the new data came into
static UString nameOfTooLarge(const TreeModel & model, const ItemChanges & changes, const ReplaceResult & result)
{
    if (model.type(result.index) == Types::Volume)
        return UString("A section in the new data");
    for (size_t i = 0; i < changes.insertions.size(); i++) {
        const ItemInsertion & insertion = changes.insertions[i];
        if (insertion.index == result.index && needsLongSectionHeader((UINT64)insertion.bytes.size()))
            return UString("The new item");
    }
    return nameOf(model, result.index);
}

// Whether the user brings a whole new item, whose own header says how much memory it has
static bool isReplacedAsWhole(const ItemChanges & changes, const UModelIndex & index)
{
    for (size_t i = 0; i < changes.replacements.size(); i++) {
        if (changes.replacements[i].index == index && !changes.replacements[i].isBody)
            return true;
    }
    return false;
}

BuildRefusal refusalOf(const TreeModel & model, const ItemChanges & changes, const ReplaceResult & result,
                       const std::vector<BuildLogEntry> & log)
{
    const UString name = nameOf(model, result.index);
    const UString failed = logTextOf(log, result.index, BuildResults::Failed);
    BuildRefusal refusal = refusalOfKind(RefusalKinds::Build, lineOf(result.index, UString()),
                                         lineOf(result.blockedBy, failed), UString(REPORT_IT));
    refusal.error = result.error;
    refusal.missing = result.missing;
    switch (result.error) {
        case ReplaceErrors::NoSuchItem:
            refusal.tried.text = UString("The item of a change isn't in the image");
            refusal.waysOut = UString("Take the change back");
            break;
        case ReplaceErrors::OtherSize: explainOtherSize(model, changes, result, failed, refusal); break;
        case ReplaceErrors::OtherUnpackedSize:
            refusal.tried.text = name + UString(" can't hold data of another size");
            refusal.inTheWay = lineOf(result.index, failed);
            refusal.waysOut = sizeOfUnpackedData(model, result.index);
            if (model.type(result.index) == Types::CbfsFile && isReplacedAsWhole(changes, result.index))
                refusal.waysOut = UString("Give it more memory in its header, or use less code");
            break;
        case ReplaceErrors::OverwritesItself:
            refusal.tried.text = name + UString(" can't be unpacked in the memory it has");
            refusal.inTheWay = lineOf(result.index, failed);
            refusal.waysOut = UString("Use new data that is smaller by at least as much");
            break;
        case ReplaceErrors::UnusableStream:
            refusal.tried.text = name + UString(" can't hold data that are packed like the new ones");
            refusal.inTheWay = lineOf(result.index, failed);
            refusal.waysOut = UString("Pack the new data with settings that coreboot supports");
            break;
        case ReplaceErrors::Overlapping:
            refusal.tried.text = name + UString(" is changed twice, and one of the changes would be lost");
            refusal.inTheWay.index = changeAround(model, changes, result.index);
            refusal.inTheWay.text = nameOf(model, refusal.inTheWay.index) + UString(" is changed as well");
            refusal.waysOut = UString("Take one of the changes back");
            break;
        case ReplaceErrors::NotPackable:
            refusal.tried.text = UString("The data in ") + name + UString(" can't be packed again");
            refusal.waysOut = UString();
            break;
        case ReplaceErrors::NoRoom:
            if (model.type(result.index) == Types::CbfsFile)
                explainNoCbfsRoom(model, changes, result, log, refusal);
            else if (model.type(result.index) == Types::IntelFit)
                explainFullFit(model, result, refusal);
            else
                explainNoRoom(model, changes, result, log, refusal);
            break;
        case ReplaceErrors::SizeTooLarge:
            refusal.tried.text = name + UString(" gets too large for the size in its header");
            refusal.inTheWay = lineOf(result.index, failed);
            refusal.waysOut = UString("Use a smaller one");
            break;
        case ReplaceErrors::NeedsVersion3:
            return refusalOfVersion3(result.index, nameOfTooLarge(model, changes, result), refusal.inTheWay);
        case ReplaceErrors::NotPlaceable:
            refusal.tried.text = UString("Nothing can be inserted or removed at ") + name;
            refusal.waysOut = UString("Insert and remove whole files in volumes, and whole sections in files");
            break;
        case ReplaceErrors::HasToStay:
            if (model.type(result.index) == Types::IntelMicrocode && result.missing > 0)
                explainMicrocodeStays(model, changes, result, refusal);
            else if (hasOtherUpdatesAt(model, changes, result.index))
                explainNoOtherUpdates(model, changes, result, refusal);
            else
                explainHasToStay(model, changes, result, log, refusal);
            break;
        case ReplaceErrors::OtherBootBlock:
            refusal.tried.text = name + usprintf(" lacks %Xh bytes for its updates", result.missing);
            refusal.inTheWay =
                lineOf(result.index,
                       UString("A block begins there that a top swap exchanges, and no update can get into it"));
            refusal.waysOut = smallerUpdate("Use", result);
            break;
        case ReplaceErrors::LinkedTwoWays:
            refusal.tried.text = UString("New code next to ") + name + UString(" can't be linked for its place");
            refusal.inTheWay.text = nameOf(model, result.blockedBy)
                + UString(" is linked in another way than most code of the volume");
            refusal.waysOut =
                UString("Replace a module that is linked in the right way instead of inserting a new one");
            break;
        default: refusal.tried.text = name + UString(" can't be built from the items in it");
    }
    return refusal;
}

namespace {

// Sorts what a build did
class BuildJudge {
public:
    BuildJudge(const ParsedImage & imageBefore, const ParsedImage & imageAfter, const ItemChanges & itemChanges,
               const std::vector<BuildLogEntry> & buildLog)
        : before(imageBefore),
          after(imageAfter),
          changes(itemChanges),
          log(buildLog),
          comparison(imageBefore.model, imageAfter.model, itemChanges, changesIn(imageBefore.model, buildLog)),
          places(&imageBefore.model),
          questions(RiskKinds::Last + 1)
    { }
    BuildOutcome judge();
    std::vector<UModelIndex> volumesOfLargeData();

private:
    const ParsedImage & before;
    const ParsedImage & after;
    const ItemChanges & changes;
    const std::vector<BuildLogEntry> & log;
    TreeComparison comparison;
    ItemPlaces places;                               // Of the image as it was
    std::vector<std::vector<OutcomeLine>> questions; // By risk
    std::set<const void*> hashHolders;               // Items with hashes that a question names
    BuildOutcome outcome;

    void judgeItems();
    void judgeStartOrders();
    void judgeVersions();
    void judgeWindows();
    void judgeEffects(const std::vector<BuildEffect> & effects);
    void judgeCopies();
    void judgeCopiedRanges();
    void judgeBootBlockCopies();
    void judgeCores();
    std::vector<ItemPair> changedFiles() const;
    void addFilesAround(const UModelIndex & index, const std::set<const void*> & around,
                        std::set<const void*> & found, std::vector<ItemPair> & files) const;
    void judgeCode();
    bool hasGapInFront(const UModelIndex & update, int updatesInFront) const;
    void judgeMicrocodeGap(const UModelIndex & update, std::set<const void*> & behindGaps);
    void judgeOtherUpdates(std::set<const void*> & behindGaps);
    void judgeMicrocode();
    bool isNamedHash(const BuildEffect & effect, const UModelIndex & item) const;
    void addToHashQuestion(const OutcomeLine & line);
    std::vector<ItemPair> newItems() const;
    std::vector<ItemPair> changedPairs() const;
    bool isNewData(const UModelIndex & index) const;
    UString wayOutOf(const BuildEffect & effect, const UModelIndex & item) const;
    void judgeMessage(const BuildEffect & effect);
    void judgeLog();
    void addNote(const UINT8 result, const UINT8 kind);
    std::vector<const BuildLogEntry*> logged(const UINT8 result) const;
    void addBinaryNotes();
    void addPassedNote();
    void addHashNote();
    void addTableNote();
};

} // namespace

// A changed item that the parser can find others by, such as a flash descriptor. Volumes, files and sections only
// lead to what is in them
static UModelIndex changedGuide(const TreeModel & model, const ItemChanges & changes)
{
    for (size_t i = 0; i < changes.replacements.size(); i++) {
        const UModelIndex & index = changes.replacements[i].index;
        const UINT8 type = model.type(index);
        if (type != Types::Volume && type != Types::File && type != Types::Section)
            return index;
    }
    return UModelIndex();
}

// Volumes whose files came in another order without one for firmware are only noted
void BuildJudge::judgeStartOrders()
{
    const std::vector<StartOrderChange> orders = comparison.startOrderChanges();
    std::set<const void*> withQuestion;
    for (size_t i = 0; i < orders.size(); i++) {
        const char* const words = orders[i].changed == 1 ? "changes places" : "change places";
        const UString text = usprintf(": %u of %u drivers %s", orders[i].changed, orders[i].drivers, words);
        const UModelIndex & volume = orders[i].volume;
        questions[RiskKinds::StartOrder].push_back(lineOf(volume, nameOf(before.model, volume) + text));
        withQuestion.insert(volume.internalPointer());
    }
    const std::vector<OtherOrder> reordered = changesIn(before.model, log).otherOrders;
    for (size_t i = 0; i < reordered.size(); i++) {
        const UModelIndex & volume = reordered[i].volume;
        if (!reordered[i].hasNewStartOrder || withQuestion.count(volume.internalPointer()) > 0)
            continue;
        outcome.notes.push_back(lineOf(volume,
                                       UString("Files got another order")
                                           + UString(FOR_ROOM)
                                           + UString(". What firmware starts keeps its own")));
    }
}

// Collects the volumes in an item
static void collectVolumes(const TreeModel & model, const UModelIndex & index, std::vector<UModelIndex> & volumes)
{
    if (model.type(index) == Types::Volume)
        volumes.push_back(index);
    for (int i = 0; i < model.rowCount(index); i++)
        collectVolumes(model, model.index(i, 0, index), volumes);
}

// The builder asked the cores that stay as they are, and the changes can bring others, which are in the new image.
// Nothing tells whether all other code can read such a volume, so that is a question
void BuildJudge::judgeVersions()
{
    const std::vector<const BuildLogEntry*> volumes = logged(BuildResults::NewVersion);
    std::vector<UModelIndex> newVolumes;
    if (!volumes.empty())
        collectVolumes(after.model, after.model.index(0, 0), newVolumes);
    for (size_t i = 0; i < volumes.size(); i++) {
        const UModelIndex & volume = volumes[i]->index;
        UModelIndex needing;
        UString reason("a new item");
        if (!volumes[i]->causes.empty()) {
            needing = volumes[i]->causes[0];
            reason = nameOf(before.model, needing);
        }
        VersionProblem problem = { UModelIndex(), UString() };
        for (size_t k = 0; k < newVolumes.size(); k++) {
            if (comparison.itemBefore(newVolumes[k]) == volume)
                problem = problemOfCores(after.model, newVolumes[k]);
        }
        if (!problem.text.isEmpty()) {
            const UString name = needing.isValid() ? reason : UString("The new item");
            outcome.refusals.push_back(
                refusalOfVersion3(needing, name, lineOf(comparison.itemBefore(problem.item), problem.text)));
            continue;
        }
        questions[RiskKinds::VolumeVersion].push_back(
            lineOf(volume, nameOf(before.model, volume) + UString(", for ") + reason));
    }
}

// EDK2's unpacker needs no more memory for a larger window, but nothing tells whether an image has that one
void BuildJudge::judgeWindows()
{
    const std::vector<const BuildLogEntry*> widened = logged(BuildResults::Widened);
    for (size_t i = 0; i < widened.size(); i++) {
        const UModelIndex & section = widened[i]->index;
        questions[RiskKinds::LargerWindow].push_back(
            lineOf(section, nameOf(before.model, section) + UString(": ") + widened[i]->text));
    }
}

void BuildJudge::judgeItems()
{
    const std::vector<TreeDifference> differences = comparison.find();
    if (differences.empty())
        return;
    const TreeDifference & first = differences[0];
    UModelIndex index = first.before;
    if (!index.isValid())
        index = comparison.itemBefore(first.after);
    for (size_t i = 0; i < changes.replacements.size(); i++) {
        if (changes.replacements[i].index != index)
            continue;
        outcome.refusals.push_back(refusalOfKind(
            RefusalKinds::OtherTree, lineOf(index, nameOf(before.model, index) + UString(" ") + first.text),
            lineOf(index, UString("The new data doesn't read as such an item")),
            UString("Use an item of the same kind with its header, or replace only the body")));
        return;
    }
    const OutcomeLine difference = lineOf(index, nameOf(before.model, index) + UString(" ") + first.text);
    const UModelIndex guide = changedGuide(before.model, changes);
    if (guide.isValid()) {
        const UString reason =
            UString("The new data of ") + nameOf(before.model, guide) + UString(" can be the reason");
        outcome.refusals.push_back(
            refusalOfKind(RefusalKinds::OtherTree, difference, lineOf(guide, reason),
                          UString("Use data that fits the rest of the image. If it does, please report this with "
                                  "the log")));
        return;
    }
    outcome.refusals.push_back(refusalOfKind(RefusalKinds::OtherTree, difference,
                                             lineOf(index, UString("No change explains this")),
                                             UString(REPORT_IT)));
}

void BuildJudge::judgeEffects(const std::vector<BuildEffect> & effects)
{
    for (size_t i = 0; i < effects.size(); i++) {
        const BuildEffect & effect = effects[i];
        OutcomeLine line = lineOf(effect.index, effect.text);
        // Its item is one of the new tree, which nobody has once the outcome is there
        if (effect.kind == BuildEffectKinds::WrongChecksum)
            line.index = comparison.itemBefore(effect.index);
        switch (effect.kind) {
            case BuildEffectKinds::BreaksHash:    questions[RiskKinds::BrokenHash].push_back(line); break;
            case BuildEffectKinds::MayBreakHash:  questions[RiskKinds::UnverifiedHash].push_back(line); break;
            case BuildEffectKinds::RecoveryPath:  questions[RiskKinds::Recovery].push_back(line); break;
            case BuildEffectKinds::OtherTarget:   questions[RiskKinds::MovedTarget].push_back(line); break;
            case BuildEffectKinds::WrongChecksum: questions[RiskKinds::WrongChecksum].push_back(line); break;
        }
        if (effect.kind == BuildEffectKinds::BreaksHash || effect.kind == BuildEffectKinds::MayBreakHash)
            hashHolders.insert(effect.index.internalPointer());
    }
}

// The machine starts from a copy of the volume with the reset vector when its chipset swaps both
void BuildJudge::judgeCopies()
{
    std::vector<UModelIndex> volumes;
    collectResetVolumes(before.model, before.model.index(0, 0), volumes);
    for (size_t i = 0; i < volumes.size(); i++) {
        const int size = (int)before.model.fullSize(volumes[i]);
        const std::vector<ItemRecord> copies = before.model.records(volumes[i], RecordKinds::VolumeCopy);
        for (size_t k = 0; k < copies.size(); k++) {
            VOLUME_COPY_RECORD copyRecord = { };
            if (!ByteReader(copies[k].data).read(0, copyRecord)
                || before.bytes.mid((int)copyRecord.base, size) == after.bytes.mid((int)copyRecord.base, size))
                continue;
            UModelIndex copy = before.model.findByBase(copyRecord.base);
            while (copy.isValid() && before.model.type(copy) != Types::Volume)
                copy = before.model.parent(copy);
            questions[RiskKinds::Recovery].push_back(lineOf(
                copy, usprintf("Copy at %Xh of the volume with the reset vector changed", copyRecord.base)));
        }
    }
}

namespace {

struct CopiedRanges {
    COPIED_RANGES_RECORD ranges;
    UModelIndex index; // Of the item that tells of them
};

} // namespace

// Collects each pair of ranges once, with an item that is certain if there is one
static void collectCopiedRanges(const TreeModel & model, const UModelIndex & index,
                                std::vector<CopiedRanges> & found)
{
    CopiedRanges copied = { COPIED_RANGES_RECORD(), index };
    if (model.record(index, copied.ranges)) {
        size_t same = 0;
        while (same < found.size()
               && (found[same].ranges.first != copied.ranges.first
                   || found[same].ranges.second != copied.ranges.second
                   || found[same].ranges.size != copied.ranges.size))
            same++;
        if (same == found.size())
            found.push_back(copied);
        else if (copied.ranges.certain && !found[same].ranges.certain)
            found[same] = copied;
    }
    for (int i = 0; i < model.rowCount(index); i++)
        collectCopiedRanges(model, model.index(i, 0, index), found);
}

// Whether two ranges differ in a place where they were the same before
static bool differInMorePlaces(const UByteArray & before, const UByteArray & after,
                               const COPIED_RANGES_RECORD & ranges)
{
    const UINT64 end = (UINT64)ranges.second + ranges.size;
    if (ranges.first > ranges.second || end > (UINT64)before.size() || end > (UINT64)after.size())
        return false;
    const char* const first = after.constData() + ranges.first;
    const char* const second = after.constData() + ranges.second;
    if (std::memcmp(first, second, ranges.size) == 0)
        return false;
    const char* const oldFirst = before.constData() + ranges.first;
    const char* const oldSecond = before.constData() + ranges.second;
    for (UINT32 i = 0; i < ranges.size; i++) {
        if (first[i] != second[i] && oldFirst[i] == oldSecond[i])
            return true;
    }
    return false;
}

// The machine starts from either of the two, so this is no question
void BuildJudge::judgeCopiedRanges()
{
    std::vector<CopiedRanges> pairs;
    collectCopiedRanges(before.model, before.model.index(0, 0), pairs);
    for (size_t i = 0; i < pairs.size(); i++) {
        const COPIED_RANGES_RECORD & ranges = pairs[i].ranges;
        if (!differInMorePlaces(before.bytes, after.bytes, ranges))
            continue;
        const char* const copies = ranges.certain ? "copies" : "may copy";
        outcome.notes.push_back(lineOf(
            pairs[i].index,
            usprintf("After an update, the firmware %s the boot block at %Xh over its backup at %Xh, or back. "
                     "They differ in more places now, so that can undo a change",
                     copies, ranges.second, ranges.first)));
    }
}

// An item that tells of a boot block that firmware writes anew
struct BootBlockCopy {
    BOOT_BLOCK_COPY_RECORD bootBlock;
    UModelIndex index;
};

static void collectBootBlockCopies(const TreeModel & model, const UModelIndex & index,
                                   std::vector<BootBlockCopy> & found)
{
    BootBlockCopy copy = { BOOT_BLOCK_COPY_RECORD(), index };
    if (model.record(index, copy.bootBlock))
        found.push_back(copy);
    for (int i = 0; i < model.rowCount(index); i++)
        collectBootBlockCopies(model, model.index(i, 0, index), found);
}

static bool hasBootBlockCopy(const std::vector<BootBlockCopy> & copies, const BOOT_BLOCK_COPY_RECORD & bootBlock)
{
    for (size_t i = 0; i < copies.size(); i++) {
        if (copies[i].bootBlock.offset == bootBlock.offset && copies[i].bootBlock.size == bootBlock.size)
            return true;
    }
    return false;
}

// The changed boot block works until then, and a copy that the changes break isn't used, so this is no question
void BuildJudge::judgeBootBlockCopies()
{
    std::vector<BootBlockCopy> copies;
    std::vector<BootBlockCopy> copiesAfter;
    collectBootBlockCopies(before.model, before.model.index(0, 0), copies);
    collectBootBlockCopies(after.model, after.model.index(0, 0), copiesAfter);
    for (size_t i = 0; i < copies.size(); i++) {
        const BOOT_BLOCK_COPY_RECORD & bootBlock = copies[i].bootBlock;
        const UByteArray bytes = after.bytes.mid((int)bootBlock.offset, (int)bootBlock.size);
        if (!hasBootBlockCopy(copiesAfter, bootBlock)
            || bytes == before.bytes.mid((int)bootBlock.offset, (int)bootBlock.size))
            continue;
        outcome.notes.push_back(lineOf(
            copies[i].index,
            usprintf("At the next start, the firmware writes the boot block at %Xh anew from its signed copy, "
                     "which undoes the changes there",
                     (UINT32)bootBlock.offset)));
    }
}

// Nothing in the image has to point at a core, so only its type tells that the machine can't start without it
void BuildJudge::judgeCores()
{
    std::vector<UModelIndex> lost;
    for (size_t i = 0; i < changes.removals.size(); i++)
        collectCores(before.model, changes.removals[i], lost);
    for (size_t i = 0; i < changes.replacements.size(); i++) {
        std::vector<UModelIndex> oldCores;
        std::vector<UModelIndex> newCores;
        collectCores(before.model, changes.replacements[i].index, oldCores);
        const std::vector<UModelIndex> newItems = comparison.replacedItems(i);
        for (size_t k = 0; k < newItems.size(); k++)
            collectCores(after.model, newItems[k], newCores);
        for (size_t k = 0; k < oldCores.size(); k++) {
            size_t match = 0;
            while (match < newCores.size()
                   && after.model.subtype(newCores[match]) != before.model.subtype(oldCores[k]))
                match++;
            if (match < newCores.size())
                newCores.erase(newCores.begin() + (std::ptrdiff_t)match);
            else
                lost.push_back(oldCores[k]);
        }
    }
    for (size_t i = 0; i < lost.size(); i++)
        questions[RiskKinds::Recovery].push_back(lineOf(
            lost[i], nameOf(before.model, lost[i]) + UString(", a core of the firmware, isn't there any more")));
}

// The files that changes put something into or took something from, each with what became of it. Of the files that
// changes take away or put anywhere, only those that replace a single one
std::vector<ItemPair> BuildJudge::changedFiles() const
{
    std::vector<ItemPair> files;
    std::set<const void*> found;
    for (size_t i = 0; i < changes.replacements.size(); i++) {
        const std::vector<UModelIndex> newItems = comparison.replacedItems(i);
        const UModelIndex & oldItem = changes.replacements[i].index;
        const bool isFile = before.model.type(oldItem) == Types::File;
        if (isFile && newItems.size() == 1 && after.model.type(newItems[0]) == Types::File) {
            const ItemPair file = { oldItem, newItems[0] };
            files.push_back(file);
        }
        if (isFile)
            found.insert(oldItem.internalPointer());
    }
    std::set<const void*> around;
    const std::vector<UModelIndex> items = changedItems(changes);
    for (size_t i = 0; i < items.size(); i++) {
        UModelIndex file = items[i];
        while (file.isValid() && before.model.type(file) != Types::File)
            file = before.model.parent(file);
        if (file.isValid() && file != items[i])
            around.insert(file.internalPointer());
    }
    if (!around.empty())
        addFilesAround(after.model.index(0, 0), around, found, files);
    return files;
}

// Adds the files of the new tree that were one of those given, the outermost first
void BuildJudge::addFilesAround(const UModelIndex & index, const std::set<const void*> & around,
                                std::set<const void*> & found, std::vector<ItemPair> & files) const
{
    if (after.model.type(index) == Types::File) {
        const ItemPair file = { comparison.itemBefore(index), index };
        const void* const oldFile = file.before.internalPointer();
        if (around.count(oldFile) > 0 && found.insert(oldFile).second)
            files.push_back(file);
    }
    for (int i = 0; i < after.model.rowCount(index); i++)
        addFilesAround(after.model.index(i, 0, index), around, found, files);
}

// The code of a changed file can be for another processor than before, which is easily overlooked, and nothing
// else tells when the code of a core is gone
void BuildJudge::judgeCode()
{
    const std::vector<ItemPair> files = changedFiles();
    for (size_t i = 0; i < files.size(); i++) {
        std::set<UINT16> oldMachines;
        std::set<UINT16> newMachines;
        collectMachines(before.model, files[i].before, oldMachines);
        collectMachines(after.model, files[i].after, newMachines);
        const bool isOfCore = isCore(before.model, files[i].before);
        UString text = nameOf(before.model, files[i].before);
        if (isOfCore)
            text += UString(", a core of the firmware,");
        if (isOfCore && !oldMachines.empty() && newMachines.empty())
            text += UString(" has no code any more");
        else if (isForOthers(newMachines, oldMachines) && !oldMachines.empty())
            text += UString(" has code for ")
                + machineNames(newMachines)
                + UString(" now, and had it for ")
                + machineNames(oldMachines);
        else
            continue;
        const UINT8 kind = isOfCore ? RiskKinds::Recovery : RiskKinds::OwnFile;
        questions[kind].push_back(lineOf(files[i].before, text));
    }
}

// Whether anything but updates is among the items in front of an update that no FIT leads to, up to a number of
// updates. Such an update is where it was, as nothing says how to find it elsewhere
bool BuildJudge::hasGapInFront(const UModelIndex & update, int updatesInFront) const
{
    UModelIndex now = after.model.findByBase(before.model.base(update));
    while (now.isValid() && after.model.type(now) != Types::IntelMicrocode)
        now = after.model.parent(now);
    if (!now.isValid())
        return false;
    for (int row = now.row() - 1; row >= 0 && updatesInFront > 0; row--) {
        if (after.model.type(after.model.index(row, 0, after.model.parent(now))) != Types::IntelMicrocode)
            return true;
        updatesInFront--;
    }
    return false;
}

// Whether an image has FITs, but the entries of none of them are followed, as the image doesn't tell its address
static bool hasOnlyUnfollowedFits(const TreeModel & model)
{
    bool hasFit = false;
    std::vector<UModelIndex> items(1, model.index(0, 0));
    while (!items.empty()) {
        const UModelIndex item = items.back();
        items.pop_back();
        if (model.type(item) == Types::IntelFitEntry && !model.records(item, RecordKinds::Reference).empty())
            return false;
        hasFit = hasFit || model.type(item) == Types::IntelFit;
        for (int i = 0; i < model.rowCount(item); i++)
            items.push_back(model.index(i, 0, item));
    }
    return hasFit;
}

// Firmware that has no FIT for its updates goes from one to the next, and ends where none follows. So it is the
// first update without an entry that matters, also when others lie between it and the one with new data
void BuildJudge::judgeMicrocodeGap(const UModelIndex & update, std::set<const void*> & behindGaps)
{
    const UModelIndex parent = before.model.parent(update);
    for (int row = update.row() + 1; row < before.model.rowCount(parent); row++) {
        const UModelIndex next = before.model.index(row, 0, parent);
        if (before.model.type(next) != Types::IntelMicrocode)
            return;
        if (places.isNamedByEntry(next))
            continue;
        UINT32 cpuId = 0;
        const bool isNew = hasGapInFront(next, row - update.row())
            && microcodeCpuIdOf(before.model, next, cpuId)
            && behindGaps.insert(next.internalPointer()).second;
        if (!isNew)
            return;
        UString text = usprintf("There is a gap in front of the update for CPU %X now, and ", cpuId);
        if (hasOnlyUnfollowedFits(before.model))
            text += UString("nothing tells whether the FIT leads to it");
        else
            text += UString("no FIT leads to it");
        text += UString(". Firmware that goes from one update to the next may not find it");
        outcome.notes.push_back(lineOf(next, text));
        return;
    }
}

// Whether an image has an update for a CPU, apart from one
static bool hasUpdateFor(const TreeModel & model, const UModelIndex & index, const UINT32 cpuId,
                         const UModelIndex & other)
{
    UINT32 found = 0;
    if (index != other
        && model.type(index) == Types::IntelMicrocode
        && microcodeCpuIdOf(model, index, found)
        && found == cpuId)
        return true;
    for (int i = 0; i < model.rowCount(index); i++) {
        if (hasUpdateFor(model, model.index(i, 0, index), cpuId, other))
            return true;
    }
    return false;
}

// The question is about the FIT. Which CPUs have an update now is only noted
void BuildJudge::judgeOtherUpdates(std::set<const void*> & behindGaps)
{
    const UModelIndex root = after.model.index(0, 0);
    ItemPlaces newPlaces(&after.model);
    const bool isFitUnfollowed = hasOnlyUnfollowedFits(after.model);
    for (size_t i = 0; i < changes.insertions.size(); i++) {
        const UModelIndex update = comparison.inserted(i);
        const UModelIndex & index = changes.insertions[i].index;
        UINT32 cpuId = 0;
        if (!isBesideUpdate(before.model, changes.insertions[i]) || !microcodeCpuIdOf(after.model, update, cpuId))
            continue;
        UString text = usprintf("New microcode update for CPU %X", cpuId);
        if (hasUpdateFor(after.model, root, cpuId, update))
            text += UString(", which the image has another one for");
        outcome.notes.push_back(lineOf(index, text));
        if (newPlaces.isNamedByEntry(update))
            continue;
        if (isFitUnfollowed)
            text = usprintf("Nothing tells whether the FIT leads to the new microcode update for CPU %X, as the "
                            "address of the image isn't known. Firmware may not find it",
                            cpuId);
        else
            text = usprintf("No FIT leads to the new microcode update for CPU %X, as none leads to the one beside "
                            "it. Firmware may not find it",
                            cpuId);
        outcome.notes.push_back(lineOf(index, text));
    }
    for (size_t i = 0; i < changes.removals.size(); i++) {
        const UModelIndex & index = changes.removals[i];
        UINT32 cpuId = 0;
        if (before.model.type(index) != Types::IntelMicrocode || !microcodeCpuIdOf(before.model, index, cpuId))
            continue;
        judgeMicrocodeGap(index, behindGaps);
        UString text = usprintf("The microcode update for CPU %X is gone", cpuId);
        if (hasUpdateFor(after.model, root, cpuId, UModelIndex()))
            text += UString(", and the image has another one for it");
        else
            text += UString(". That CPU gets none from the image");
        outcome.notes.push_back(lineOf(index, text));
    }
    const std::vector<const BuildLogEntry*> changed = logged(BuildResults::Changed);
    for (size_t i = 0; i < changed.size(); i++) {
        if (before.model.type(changed[i]->index) == Types::IntelFit
            && changed[i]->text.startsWith(UString("Number")))
            outcome.notes.push_back(lineOf(
                changed[i]->index, nameOf(before.model, changed[i]->index) + UString(": ") + changed[i]->text));
    }
}

// A CPU that finds no update for itself runs without one, which can be what the user wants
void BuildJudge::judgeMicrocode()
{
    std::set<const void*> behindGaps; // The updates with a note
    for (size_t i = 0; i < changes.replacements.size(); i++) {
        UINT32 oldCpu = 0;
        UINT32 newCpu = 0;
        const UModelIndex & index = changes.replacements[i].index;
        if (before.model.type(index) == Types::IntelMicrocode)
            judgeMicrocodeGap(index, behindGaps);
        const bool isOther = microcodeCpuIdOf(before.model, index, oldCpu)
            && microcodeCpuIdOf(after.model, comparison.replaced(i), newCpu)
            && oldCpu != newCpu;
        if (isOther)
            outcome.notes.push_back(
                lineOf(index, usprintf("The microcode update for CPU %X is one for CPU %X now", oldCpu, newCpu)));
    }
    judgeOtherUpdates(behindGaps);
}

// Whether a message at an item with a hash is about that hash
static bool isAboutOwnHash(const UINT32 message)
{
    switch (message) {
        case CbfsMessages::FileHashInvalid:
        case CbfsMessages::HeadersHashInvalid:
        case CbfsMessages::FlashMapHashInvalid:
        case VbootMessages::PreambleSignatureInvalid:
        case VbootMessages::FilesSignatureInvalid:
        case VbootMessages::KeyBlockSignatureInvalid:
        case QualcommMessages::SegmentHashInvalid:
        case QualcommMessages::SignatureInvalid:
        case VolumeMessages::SignatureInvalid:
        case SectionMessages::SignatureInvalid:
        case AcmMessages::SignatureInvalid:
        case AcmMessages::XmssSignatureInvalid:
        case BiosGuardMessages::SignatureInvalid:
        case BootGuardMessages::ManifestSignatureInvalid:
        case BootGuardMessages::BootPolicyKeyHashDiffers:
        case FspMessages::ManifestSignatureInvalid:
        case PlatformBootPolicyMessages::KeyHashDiffers:
        case PpamMessages::SignatureInvalid:
        case PfrMessages::ContentHashInvalid:
        case PfrMessages::ContentHashMissing:
        case PfrMessages::SigningKeySignatureInvalid:
        case PfrMessages::HeaderSignatureInvalid:
        case PfrMessages::RootKeyNotTrusted:
        case PfrMessages::RangeHashInvalid:
        case PfrMessages::RangesNotVerified:
        case IntelImageMessages::HashInvalid:
        case MeMessages::ManifestSignatureInvalid:
        case MeMessages::ManifestXmssSignatureInvalid:
        case PspMessages::FileSignatureInvalid:
        case PspMessages::KeySignatureInvalid:
        case PspMessages::BiosSignatureInvalid:
        case AmiMessages::HashedAreaChanged:
        case AmiMessages::UncheckedAreaChanged:
        case TcpaMessages::SignatureInvalid:
        case DellMessages::SignatureInvalid:
        case DellMessages::MeRangeHashInvalid:
        case DellMessages::RangeHashInvalid:
        case DellMessages::VolumeHashesMatchNothing:
        case FasrMessages::PcrValueDiffers:
        case FasrMessages::MeasuredVolumeMissing:
        case SlicMessages::MarkerSignatureInvalid:
        case HpMessages::RangeTableSignatureInvalid:
        case HpMessages::RangeSignatureInvalid:
        case HpMessages::SignaturePageHashUnknown:
        case HpMessages::SignaturePageSecondInvalid:
        case HpMessages::BootBlockSignatureInvalid:
        case HpMessages::HashTableHashInvalid:
        case HpMessages::HashTableHssSignatureInvalid:
        case HpMessages::HashTableRsaSignatureInvalid:
        case HpMessages::VolumeSignatureInvalid:
        case HpMessages::BootCopySignatureInvalid:
        case HpMessages::VolumeBlockSignatureInvalid:
        case ControllerMessages::EneSignatureInvalid:
        case ControllerMessages::HpSignatureInvalid:
        case ControllerMessages::SmscSignatureInvalid:
        case ControllerMessages::MicrochipHeaderHashInvalid:
        case ControllerMessages::MicrochipCodeHashInvalid:
        case ControllerMessages::MicrochipHeaderSignatureInvalid:
        case ControllerMessages::MicrochipCodeSignatureInvalid:
        case ControllerMessages::TiConfigurationHashInvalid:
        case ControllerMessages::TiHeaderHashInvalid:
        case ControllerMessages::TiConfigurationBlockHashInvalid:
        case ControllerMessages::AsusHashInvalid:
        case ControllerMessages::AsusSignatureInvalid:
        case ControllerMessages::HuaweiAreaHashInvalid:
        case ControllerMessages::HuaweiSignatureInvalid:
        case ControllerMessages::HuaweiHashInvalid:
        case ControllerMessages::HpHssKeysSignatureInvalid:
        case ControllerMessages::HpHssCodeSignatureInvalid:
        case ControllerMessages::ThunderboltSignatureInvalid:
        case MicrochipMessages::RangeSignatureInvalid:            return true;
    }
    return false;
}

// Whether a message is about hashes, though the item it is at doesn't tell: those about protected ranges, about
// what the hashes of the image cover, those at the item that a hash in another one covers, and those about the
// signature of a capsule, which is the root of the tree with everything else in it
static bool isAboutHashes(const UINT32 message)
{
    switch (message) {
        case ImageMessages::VolumeNotCovered:
        case ImageMessages::UncoveredRoomForFile:
        case ImageMessages::OtherVolumesNotCovered:
        case ImageMessages::HashesNotSigned:
        case CpdMessages::ModuleHashInvalid:
        case CpdMessages::MetadataHashInvalid:
        case CpdMessages::StoredModuleHashInvalid:
        case CpdMessages::BootPolicyHashInvalid:
        case CpdMessages::DefaultFilesHashInvalid:
        case MeCodeMessages::PartitionHashInvalid:
        case MeCodeMessages::ModuleHashInvalid:
        case MeCodeMessages::UpdatePartitionHashInvalid:
        case PpamMessages::ModuleHashInvalid:
        case FspMessages::ComponentHashInvalid:
        case InsydeMessages::MeRecoveryHashInvalid:
        case CapsuleMessages::FmpSignatureInvalid:
        case CapsuleMessages::AptioSignatureInvalid:
        case CapsuleMessages::AptioRootSignatureInvalid:
        case CapsuleMessages::AptioSignatureNotVerified: return true;
    }
    return message / MESSAGES_PER_FORMAT * MESSAGES_PER_FORMAT == MessageFormats::ProtectedRange;
}

// Whether a message is about a hash that a question names already
bool BuildJudge::isNamedHash(const BuildEffect & effect, const UModelIndex & item) const
{
    if (hashHolders.empty())
        return false;
    if (isAboutHashes(effect.message))
        return true;
    for (UModelIndex holder = item; isAboutOwnHash(effect.message) && holder.isValid();
         holder = before.model.parent(holder)) {
        if (hashHolders.count(holder.internalPointer()) > 0)
            return true;
    }
    return false;
}

// The items of the new tree that changes put there. Those that aren't there as items of their own are left out
std::vector<ItemPair> BuildJudge::newItems() const
{
    std::vector<ItemPair> items;
    for (size_t i = 0; i < changes.replacements.size(); i++) {
        const std::vector<UModelIndex> found = comparison.replacedItems(i);
        for (size_t k = 0; k < found.size(); k++) {
            const ItemPair item = { changes.replacements[i].index, found[k] };
            items.push_back(item);
        }
    }
    for (size_t i = 0; i < changes.insertions.size(); i++) {
        const ItemPair item = { UModelIndex(), comparison.inserted(i) };
        if (item.after.isValid())
            items.push_back(item);
    }
    return items;
}

// The same with the files of a CBFS that empty ones replace, which are room and no items
std::vector<ItemPair> BuildJudge::changedPairs() const
{
    std::vector<ItemPair> items = newItems();
    for (size_t i = 0; i < changes.replacements.size(); i++) {
        const ItemReplacement & change = changes.replacements[i];
        const ItemPair item = { change.index, UModelIndex() };
        const bool isFile = before.model.type(change.index) == Types::CbfsFile && !change.isBody;
        if (isFile && isEmptyCbfsFile(change.bytes))
            items.push_back(item);
    }
    return items;
}

// Whether an item of the new tree is one that a change put there, or lies in it
bool BuildJudge::isNewData(const UModelIndex & index) const
{
    const std::vector<ItemPair> items = newItems();
    for (size_t i = 0; i < items.size(); i++) {
        if (isIn(after.model, index, items[i].after))
            return true;
    }
    return false;
}

// Adds what the parser says about a hash to the question that names it, unless that has a line on the item
void BuildJudge::addToHashQuestion(const OutcomeLine & line)
{
    if (hashHolders.count(line.index.internalPointer()) > 0)
        return;
    UINT8 risk = RiskKinds::BrokenHash;
    if (questions[risk].empty())
        risk = RiskKinds::UnverifiedHash;
    questions[risk].push_back(line);
}

// What to do about a new message. The platform recovers from the backup copy of a flash descriptor, so nobody else
// makes a change in it: the user can have a reason to keep the old one, and gets to know that it's there
UString BuildJudge::wayOutOf(const BuildEffect & effect, const UModelIndex & item) const
{
    if (effect.message != IntelImageMessages::BackupCopyDiffers)
        return UString("Take the change back that it comes from, or use other data");
    const UINT32 base = before.model.base(item);
    const bool isInDescriptor =
        before.bytes.mid((int)base, FLASH_DESCRIPTOR_SIZE) != after.bytes.mid((int)base, FLASH_DESCRIPTOR_SIZE);
    if (isInDescriptor)
        return usprintf("Make the same change in the backup copy at %Xh", base + FLASH_DESCRIPTOR_SIZE);
    return usprintf("Make the same change in the descriptor at %Xh", base);
}

// The item of a message is one of the new tree, which nobody has once the outcome is there
void BuildJudge::judgeMessage(const BuildEffect & effect)
{
    const UModelIndex item = comparison.itemBefore(effect.index);
    const OutcomeLine line = lineOf(item, effect.text);
    // The volume itself had no hash or no signature before either. What covers its copy counted for it, as both
    // had the same bytes
    const bool isAboutCopies =
        effect.message == ImageMessages::VolumeNotCovered || effect.message == ImageMessages::HashesNotSigned;
    const bool isOtherCopy = isAboutCopies && !before.model.records(item, RecordKinds::VolumeCopy).empty();
    if (effect.message == FileMessages::DuplicateGuid || isNewData(effect.index))
        questions[RiskKinds::OwnFile].push_back(line);
    else if (isNamedHash(effect, item))
        addToHashQuestion(line);
    else if (isOtherCopy)
        outcome.notes.push_back(lineOf(item, effect.text + UString(", as it differs from its copy now")));
    else
        outcome.refusals.push_back(refusalOfKind(
            RefusalKinds::NewMessage, line,
            lineOf(item, UString("The image doesn't have this without the changes")), wayOutOf(effect, item)));
}

// What the lines are about that one note counts
namespace NoteKinds {
enum : UINT8 { Any = 0, Microcode = 1, Cbfs = 2, Last = Cbfs };
}

// An update that moved is about microcode, and so is a file or section that grew for its updates. Else only
// volumes grow, and compressed BIOS binaries and FITs, which have notes of their own
static UINT8 noteKindOf(const TreeModel & model, const BuildLogEntry & entry)
{
    const UINT8 type = model.type(entry.index);
    if (type == Types::CbfsFile || type == Types::CbfsPayloadSegment)
        return NoteKinds::Cbfs;
    const bool isMovedUpdate = entry.result == BuildResults::Moved && type == Types::IntelMicrocode;
    if (isMovedUpdate || (entry.result == BuildResults::Grown && type != Types::Volume))
        return NoteKinds::Microcode;
    return NoteKinds::Any;
}

// The changes that follow from those in the list are one note for each kind, with the first one of them
void BuildJudge::addNote(const UINT8 result, const UINT8 kind)
{
    UINT32 count = 0;
    const BuildLogEntry* first = NULL;
    for (size_t i = 0; i < log.size(); i++) {
        if (log[i].result != result || noteKindOf(before.model, log[i]) != kind)
            continue;
        const UINT8 type = before.model.type(log[i].index);
        if (type == Types::IntelFit || isCompressedBios(&before.model, log[i].index))
            continue;
        // It belongs to the updates in its file and is always at the end of it, so it says nothing new
        if (type == Types::AmiMicrocodeTable)
            continue;
        if (count == 0)
            first = &log[i];
        count++;
    }
    if (count == 0)
        return;
    const char* one = NULL;
    const char* many = NULL;
    const char* begin = ""; // Of the text in the log, which the note says already
    switch (result) {
        case BuildResults::Moved:
            one = "file moved";
            many = "files moved";
            begin = "Moved";
            break;
        case BuildResults::Grown:
            one = "volume grew";
            many = "volumes grew";
            begin = "Body grown";
            break;
        case BuildResults::Packed:
            one = "section packed again";
            many = "sections packed again";
            begin = "Packed again";
            break;
        case BuildResults::Linked:
            one = "executable linked for its new place";
            many = "executables linked for their new places";
            break;
        default:
            one = "new executable asks for more alignment than its place has";
            many = "new executables ask for more alignment than their places have";
    }
    if (kind == NoteKinds::Microcode && result == BuildResults::Moved) {
        one = "microcode update moved";
        many = "microcode updates moved";
    }
    else if (kind == NoteKinds::Microcode) {
        one = "file with microcode grew";
        many = "files with microcode grew";
    }
    else if (kind == NoteKinds::Cbfs && result == BuildResults::Moved) {
        one = "CBFS file moved";
        many = "CBFS files moved";
    }
    else if (kind == NoteKinds::Cbfs && result == BuildResults::Packed) {
        one = "CBFS file packed again";
        many = "CBFS files packed again";
    }
    const char* const words = count == 1 ? one : many;
    UString text = usprintf("%u %s", count, words);
    const UString details = first->text.mid((int)strlen(begin));
    if (count > 1 && !details.isEmpty())
        text += UString(", the first one");
    if (begin[0] == '\0')
        text += UString(": ");
    outcome.notes.push_back(lineOf(first->index, text + details));
}

std::vector<const BuildLogEntry*> BuildJudge::logged(const UINT8 result) const
{
    std::vector<const BuildLogEntry*> entries;
    for (size_t i = 0; i < log.size(); i++) {
        if (log[i].result == result)
            entries.push_back(&log[i]);
    }
    return entries;
}

// What became of the size of a compressed BIOS binary is told with it. A new one is in the list of changes, so
// only its size is worth a note
void BuildJudge::addBinaryNotes()
{
    static const char* const GROWN = "Grown";
    static const char* const LEAVES = "Leaves";
    for (size_t i = 0; i < log.size(); i++) {
        const UModelIndex & index = log[i].index;
        const bool isPacked = log[i].result == BuildResults::Packed;
        const bool isTold = isPacked || log[i].result == BuildResults::Replaced;
        if (!isTold || !isCompressedBios(&before.model, index))
            continue;
        const UString grown = logTextOf(log, index, BuildResults::Grown);
        const UString leaves = logTextOf(log, index, BuildResults::Shrunk);
        if (!isPacked && grown.isEmpty() && leaves.isEmpty())
            continue;
        UString text("New compressed BIOS");
        UString andGrown(" grown");
        UString andLeaves(" leaves");
        if (isPacked) {
            text = UString("Compressed BIOS packed again");
            andGrown = UString(" and grown");
            andLeaves = UString(", leaves");
        }
        if (!grown.isEmpty())
            text += andGrown + grown.mid((int)strlen(GROWN));
        else if (!leaves.isEmpty())
            text += andLeaves + leaves.mid((int)strlen(LEAVES));
        outcome.notes.push_back(lineOf(index, text));
    }
}

// A line of the log about a file that passed has the one that it passed as its cause
void BuildJudge::addPassedNote()
{
    const std::vector<const BuildLogEntry*> passed = logged(BuildResults::Passed);
    if (passed.empty() || passed[0]->causes.empty())
        return;
    const UModelIndex & file = passed[0]->index;
    const UModelIndex & staying = passed[0]->causes[0];
    // A new file has no old place, and the volume stands for it
    const bool isNew = before.model.type(file) == Types::Volume;
    UString place("in front of ");
    if (isNew)
        place = UString("past ");
    else if (before.model.offset(file) < before.model.offset(staying))
        place = UString("behind ");
    place += nameOf(before.model, staying);
    UString text("Moved ");
    if (isNew)
        text = UString("New file placed ");
    text += place + UString(", which has to stay");
    if (passed.size() > 1)
        text = usprintf("%u files moved past others that have to stay, the first one ", (UINT32)passed.size())
            + place;
    outcome.notes.push_back(lineOf(file, text + UString(FOR_ROOM)));
}

// Whether a line of the log is about a hash
static bool isAboutHash(const TreeModel & model, const BuildLogEntry & entry, const RenewableHash & hash)
{
    const ByteRanges places = placesOf(&model, hash.holder, hash.offset, 1);
    return hash.holder == entry.index
        && !places.empty()
        && !entry.written.empty()
        && places[0].first == entry.written[0].first;
}

// The hashes that follow a change are one note as well, which says what the first of them goes over
void BuildJudge::addHashNote()
{
    UINT32 count = 0;
    const BuildLogEntry* first = NULL;
    for (size_t i = 0; i < log.size(); i++) {
        if (log[i].result != BuildResults::Renewed)
            continue;
        if (count == 0)
            first = &log[i];
        count++;
    }
    if (count == 0)
        return;
    UString text("1 hash calculated anew: ");
    if (count > 1)
        text = usprintf("%u hashes calculated anew, the first one: ", count);
    const std::vector<RenewableHash> hashes = renewableHashes(&before.model);
    bool isNamed = false;
    for (size_t i = 0; i < hashes.size() && !isNamed; i++) {
        isNamed = isAboutHash(before.model, *first, hashes[i]);
        if (!isNamed)
            continue;
        const ByteRanges & covered = hashes[i].covered[0];
        text += integrityMechanismToUString(hashes[i].mechanism)
            + usprintf(" over %llXh to %llXh", (unsigned long long)covered[0].first,
                       (unsigned long long)covered[0].second);
        const UINT64 newEnd = coveredIn(hashes[i], after.bytes)[0][0].second;
        if (hashes[i].endsBehindFiles && newEnd != covered[0].second)
            text += usprintf(", now to %llXh", (unsigned long long)newEnd);
        const UINT32 others = (UINT32)covered.size() - 1;
        if (others == 1)
            text += UString(" and 1 more range");
        else if (others > 1)
            text += usprintf(" and %u more ranges", others);
    }
    // That of a file of a CBFS follows its data under a signature too, and its line begins with its name
    if (!isNamed) {
        const std::string line = uToUtf8(first->text);
        text += UString(line.substr(0, line.find(':')).c_str());
    }
    outcome.notes.push_back(lineOf(first->index, text));
}

// The checksums of tables in new data, which were corrected for it. Those of files and volumes always follow, and
// aren't worth a note
void BuildJudge::addTableNote()
{
    UINT32 count = 0;
    UModelIndex first;
    for (size_t i = 0; i < log.size(); i++) {
        const UINT8 type = before.model.type(log[i].index);
        const bool isTable = type == Types::AcpiTable || type == Types::VideoBiosTable;
        if (log[i].result != BuildResults::Changed || !isTable)
            continue;
        if (count == 0)
            first = log[i].index;
        count++;
    }
    if (count == 0)
        return;
    UString text("1 checksum corrected: ");
    if (count > 1)
        text = usprintf("%u checksums corrected, the first one: ", count);
    text += before.model.name(first) + UString(" ") + before.model.text(first);
    outcome.notes.push_back(lineOf(first, text));
}

void BuildJudge::judgeLog()
{
    for (size_t i = 0; i < log.size(); i++) {
        if (log[i].result == BuildResults::NotLinked)
            outcome.refusals.push_back(refusalOfKind(
                RefusalKinds::NotLinked, lineOf(log[i].index, log[i].text),
                lineOf(log[i].index,
                       UString("Nothing in it lists its addresses, and it is linked for another place")),
                UString("Use a module with relocations, or one that is linked for this place")));
    }
    const UINT8 results[] = { BuildResults::Moved, BuildResults::Grown, BuildResults::Packed, BuildResults::Linked,
                              BuildResults::Unaligned };
    for (size_t i = 0; i < sizeof(results) / sizeof(results[0]); i++) {
        for (UINT8 kind = 0; kind <= NoteKinds::Last; kind++)
            addNote(results[i], kind);
    }
    addBinaryNotes();
    addPassedNote();
    addHashNote();
    addTableNote();
}

// An image can hold the same list of hashes twice, and several hashes can cover one change. Lines that say the
// same about one item become one with their number, and those about several items say where each of them is
static std::vector<OutcomeLine> withoutRepeats(const TreeModel & model, const std::vector<OutcomeLine> & lines)
{
    typedef std::pair<const void*, std::string> LineKey;
    std::map<LineKey, UINT32> counts;
    std::map<std::string, UINT32> itemsWithText;
    std::vector<OutcomeLine> single;
    for (size_t i = 0; i < lines.size(); i++) {
        const std::string text = uToUtf8(lines[i].text);
        UINT32 & count = counts[LineKey(lines[i].index.internalPointer(), text)];
        count++;
        if (count > 1)
            continue;
        single.push_back(lines[i]);
        itemsWithText[text]++;
    }
    for (size_t i = 0; i < single.size(); i++) {
        const std::string text = uToUtf8(single[i].text);
        const UINT32 count = counts[LineKey(single[i].index.internalPointer(), text)];
        if (itemsWithText[text] > 1 && single[i].index.isValid())
            single[i].text += UString(" (") + positionOf(model, single[i].index) + UString(")");
        if (count > 1)
            single[i].text += usprintf(" (%u times)", count);
    }
    return single;
}

BuildOutcome BuildJudge::judge()
{
    outcome.image = after.bytes;
    outcome.isChanged = after.bytes != before.bytes;
    outcome.log = log;
    judgeItems();
    judgeStartOrders();
    judgeVersions();
    judgeWindows();
    const std::vector<BuildEffect> effects = effectsOf(before, after, changedPairs());
    judgeEffects(effects);
    judgeCopies();
    judgeCopiedRanges();
    judgeBootBlockCopies();
    judgeCores();
    judgeCode();
    judgeMicrocode();
    for (size_t i = 0; i < effects.size(); i++) {
        if (effects[i].kind == BuildEffectKinds::NewMessage)
            judgeMessage(effects[i]);
    }
    judgeLog();
    for (UINT8 risk = RiskKinds::BrokenHash; risk <= RiskKinds::Last; risk++) {
        const BuildQuestion question = { risk, riskText(risk), withoutRepeats(before.model, questions[risk]) };
        if (!question.items.empty())
            outcome.questions.push_back(question);
    }
    return outcome;
}

// Collects the sections in volumes of version 2 that have the longer header of version 3, and all of the data that
// it states behind it
static void collectLargeSections(const TreeModel & model, const UModelIndex & index, const UINT8 ffsVersion,
                                 std::vector<UModelIndex> & sections)
{
    UINT8 version = ffsVersion;
    VOLUME_RECORD volumeRecord = { };
    if (model.type(index) == Types::Volume) {
        (void)model.record(index, volumeRecord);
        version = volumeRecord.ffsVersion;
    }
    const int count = model.rowCount(index);
    for (int i = 0; i < count; i++) {
        const UModelIndex child = model.index(i, 0, index);
        collectLargeSections(model, child, version, sections);
        if (version != FFS_VERSION_2 || model.type(child) != Types::Section)
            continue;
        const UByteArray headerBytes = model.header(child);
        EFI_COMMON_SECTION_HEADER shortHeader = { };
        const bool isRead = ByteReader(headerBytes).read(0, shortHeader);
        if (!isRead || uint24ToUint32(shortHeader.Size) != EFI_SECTION2_IS_USED)
            continue;
        const UByteArray start = headerBytes + model.body(child).left((int)sizeof(UINT32));
        EFI_COMMON_SECTION_HEADER2 header = { };
        if (!ByteReader(start).read(0, header))
            continue;
        const UModelIndex last = model.index(count - 1, 0, index);
        const UINT64 rest = (UINT64)model.offset(last) + model.fullSize(last) - model.offset(child);
        if (header.ExtendedSize > EFI_SECTION2_IS_USED && header.ExtendedSize <= rest)
            sections.push_back(child);
    }
}

std::vector<UModelIndex> BuildJudge::volumesOfLargeData()
{
    std::vector<UModelIndex> volumes;
    std::vector<UModelIndex> sections;
    collectLargeSections(after.model, after.model.index(0, 0), 0, sections);
    if (!sections.empty())
        (void)comparison.find();
    for (size_t i = 0; i < sections.size(); i++) {
        const UModelIndex newVolume = after.model.findParentOfType(sections[i], Types::Volume);
        if (!isNewData(sections[i]) || isNewData(newVolume))
            continue;
        const UModelIndex volume = comparison.itemBefore(newVolume);
        const bool isKnown = std::find(volumes.begin(), volumes.end(), volume) != volumes.end();
        if (!isKnown && before.model.type(volume) == Types::Volume)
            volumes.push_back(volume);
    }
    return volumes;
}

std::vector<UModelIndex> volumesOfLargeData(const ParsedImage & before, const ParsedImage & after,
                                            const ItemChanges & changes, const std::vector<BuildLogEntry> & log)
{
    return BuildJudge(before, after, changes, log).volumesOfLargeData();
}

BuildOutcome judgeBuild(const ParsedImage & before, const ParsedImage & after, const ItemChanges & changes,
                        const std::vector<BuildLogEntry> & log)
{
    return BuildJudge(before, after, changes, log).judge();
}
