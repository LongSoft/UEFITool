/* listresolver.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "listresolver.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <string>

#include "bytereader.h"
#include "formats/amd/amd_microcode.h"
#include "formats/intel/intel_microcode.h"
#include "formats/uefi/uefi_file.h"
#include "itemcopies.h"
#include "records.h"
#include "types.h"
#include "utility.h"

static bool isGuid(const UByteArray & bytes, const EFI_GUID & guid)
{
    return bytes.size() >= (int)sizeof(guid) && memcmp(bytes.constData(), &guid, sizeof(guid)) == 0;
}

static bool isSectionOf(const TreeModel & model, const UModelIndex & section, const EFI_GUID & guid)
{
    const UModelIndex file = model.findParentOfType(section, Types::File);
    if (file.isValid() && isGuid(model.header(file), guid))
        return true;
    FREEFORM_GUIDED_SECTION_RECORD guidRecord = { };
    return model.record(section, guidRecord) && memcmp(&guidRecord.guid, &guid, sizeof(guid)) == 0;
}

static std::string inUpperCase(const UString & text)
{
    std::string letters = uToUtf8(text);
    for (size_t i = 0; i < letters.size(); i++) {
        if (letters[i] >= 'a' && letters[i] <= 'z')
            letters[i] = (char)(letters[i] - 'a' + 'A');
    }
    return letters;
}

// Whether a microcode update is for a CPU ID. The header with it is the beginning of the item's body. AMD's
// headers have a short form of it, which the tree shows
static bool isMicrocodeFor(const TreeModel & model, const UModelIndex & index, const UINT32 cpuId)
{
    const UByteArray update = model.body(index);
    INTEL_MICROCODE_HEADER intelHeader = { };
    if (model.type(index) == Types::IntelMicrocode)
        return ByteReader(update).read(0, intelHeader) && intelHeader.ProcessorSignature == cpuId;
    AMD_MICROCODE_HEADER amdHeader = { };
    return model.type(index) == Types::AmdMicrocode
        && ByteReader(update).read(0, amdHeader)
        && (amdHeader.ProcessorSignature == cpuId || amdMicrocodeGetCpuId(&amdHeader) == cpuId);
}

static bool isMatch(const TreeModel & model, const UModelIndex & index, const ItemSpec & item)
{
    const UINT8 type = model.type(index);
    VOLUME_RECORD volumeRecord = { };
    switch (item.kind) {
        case ItemSpecKinds::File: return type == Types::File && isGuid(model.header(index), item.guid);
        case ItemSpecKinds::Section:
            return type == Types::Section
                && model.subtype(index) == item.sectionType
                && isSectionOf(model, index, item.guid);
        case ItemSpecKinds::Volume:
            return type == Types::Volume
                && model.record(index, volumeRecord)
                && volumeRecord.hasExtendedHeader
                && memcmp(&volumeRecord.extendedHeaderGuid, &item.guid, sizeof(item.guid)) == 0;
        case ItemSpecKinds::Region:
            return type == Types::Region
                && inUpperCase(regionTypeToUString(model.subtype(index))) == inUpperCase(item.name);
        case ItemSpecKinds::Microcode: return isMicrocodeFor(model, index, item.number);
        case ItemSpecKinds::Address:   return model.inImage(index) && model.base(index) == item.number;
    }
    return false;
}

static void collectMatches(const TreeModel & model, const UModelIndex & index, const ItemSpec & item,
                           std::vector<UModelIndex> & matches)
{
    if (model.action(index) == Actions::Remove)
        return;
    if (isMatch(model, index, item))
        matches.push_back(index);
    for (int i = 0; i < model.rowCount(index); i++)
        collectMatches(model, model.index(i, 0, index), item, matches);
}

static UModelIndex itemAt(const TreeModel & model, const std::vector<UINT32> & rows)
{
    UModelIndex index;
    for (size_t i = 0; i < rows.size(); i++) {
        if (rows[i] >= (UINT32)model.rowCount(index))
            return UModelIndex();
        index = model.index((int)rows[i], 0, index);
        if (model.action(index) == Actions::Remove)
            return UModelIndex();
    }
    return index;
}

std::vector<UModelIndex> matchesOf(const TreeModel & model, const ItemSpec & item)
{
    std::vector<UModelIndex> matches;
    if (item.kind != ItemSpecKinds::Path) {
        collectMatches(model, model.index(0, 0), item, matches);
        return matches;
    }
    const UModelIndex index = itemAt(model, item.rows);
    if (index.isValid())
        matches.push_back(index);
    return matches;
}

// Which of several items hold the same, in the words of a list, such as "1/3 and 3/3 hold the same"
static UString sameOnes(const TreeModel & model, const std::vector<UModelIndex> & matches)
{
    UString text;
    std::vector<bool> isTold(matches.size(), false);
    for (size_t i = 0; i < matches.size(); i++) {
        if (isTold[i])
            continue;
        const std::vector<UModelIndex> same = copiesOf(model, matches[i]).same;
        std::vector<size_t> group(1, i);
        for (size_t k = i + 1; k < matches.size(); k++) {
            if (std::find(same.begin(), same.end(), matches[k]) == same.end())
                continue;
            group.push_back(k);
            isTold[k] = true;
        }
        if (group.size() < 2)
            continue;
        text += UString(". ");
        for (size_t k = 0; k < group.size(); k++) {
            if (k > 0 && k + 1 == group.size())
                text += UString(" and ");
            else if (k > 0)
                text += UString(", ");
            text += usprintf("%u/%u", (UINT32)group[k] + 1, (UINT32)matches.size());
        }
        text += UString(" hold the same");
    }
    return text;
}

namespace {

// A change, and the line it comes from. A section that is patched can come from several, and this is the first one
struct PlannedChange {
    ImageChange change;
    UINT32 line;
    bool isPatched;
};

// Finds what the lines of a list mean, one after the other
class ListResolver {
public:
    ListResolver(const ParsedImage & parsedImage, const ChangeList & changeList,
                 const std::vector<UByteArray> & lineFiles)
        : image(parsedImage),
          model(parsedImage.model),
          list(changeList),
          files(lineFiles)
    { }
    ResolvedList resolve();

private:
    const ParsedImage & image;
    const TreeModel & model;
    const ChangeList & list;
    const std::vector<UByteArray> & files;
    std::vector<PlannedChange> planned;
    std::map<const void*, size_t> patched; // The numbers of the planned changes of sections with patches
    ResolvedList result;

    void addProblem(const UINT32 line, const UString & text,
                    const std::vector<UModelIndex> & matches = std::vector<UModelIndex>());
    void addNote(const UINT32 line, const UString & text);
    std::vector<UModelIndex> chosenBy(const ChangeLine & line);
    void planChange(const ChangeLine & line, const UByteArray & file);
    void planPatches(const ChangeLine & line);
    void patchSection(const ChangeLine & line, const UModelIndex & section);
    void takeChanges();
    UINT32 lineAgainst(const PlannedChange & change, const std::vector<PlannedChange> & taken) const;
};

} // namespace

void ListResolver::addProblem(const UINT32 line, const UString & text, const std::vector<UModelIndex> & matches)
{
    const ListRemark remark = { line, text, matches };
    result.problems.push_back(remark);
}

void ListResolver::addNote(const UINT32 line, const UString & text)
{
    const ListRemark remark = { line, text, std::vector<UModelIndex>() };
    result.notes.push_back(remark);
}

// The items a line means, none with a problem
std::vector<UModelIndex> ListResolver::chosenBy(const ChangeLine & line)
{
    const ItemSpec & item = line.item;
    const std::vector<UModelIndex> matches = matchesOf(model, item);
    ItemSpec anyOne = item;
    anyOne.isAll = false;
    anyOne.which = 0;
    const UString name = uFromUtf8(itemSpecToText(anyOne));
    const UINT32 count = (UINT32)matches.size();
    if (count == 0) {
        addProblem(line.line, name + UString(" isn't in the image"));
        return matches;
    }
    if (item.isAll || (item.which == 0 && count == 1))
        return matches;
    if (item.which > 0 && item.count == count)
        return std::vector<UModelIndex>(1, matches[item.which - 1]);

    UString text = usprintf("%u items fit ", count) + name;
    if (count == 1)
        text = UString("Only one item fits ") + name;
    if (item.which > 0)
        text += usprintf(", and not %u as the line says", item.count);
    else
        text += usprintf(", so the line has to say which one it means, such as 1/%u, or \"all\"", count);
    addProblem(line.line, text + sameOnes(model, matches), matches);
    return std::vector<UModelIndex>();
}

void ListResolver::planChange(const ChangeLine & line, const UByteArray & file)
{
    const std::vector<UModelIndex> items = chosenBy(line);
    for (size_t i = 0; i < items.size(); i++) {
        PlannedChange plan = { };
        plan.change.kind = line.kind;
        plan.change.index = items[i];
        plan.change.bytes = file;
        plan.change.source = line.file;
        plan.line = line.line;
        planned.push_back(plan);
    }
}

// Applies the patches of a line to a section as the lines before left it
void ListResolver::patchSection(const ChangeLine & line, const UModelIndex & section)
{
    const void* const item = section.internalPointer();
    if (patched.count(item) == 0) {
        PlannedChange plan = { };
        plan.change.kind = ChangeKinds::ReplaceBody;
        plan.change.index = section;
        plan.change.bytes = model.body(section);
        plan.line = line.line;
        plan.isPatched = true;
        patched[item] = planned.size();
        planned.push_back(plan);
    }
    UByteArray & body = planned[patched[item]].change.bytes;
    const UString name = nameOf(model, section);
    for (size_t i = 0; i < line.patches.size(); i++) {
        const UString patch = uFromUtf8(patchToText(line.patches[i]));
        UString problem;
        const UINT32 places = applyPatch(body, line.patches[i], problem);
        if (!problem.isEmpty())
            addProblem(line.line, UString("The patch ") + patch + UString(" of ") + name + UString(" ") + problem);
        else if (places == 0)
            addNote(line.line, UString("Nothing in ") + name + UString(" fits the patch ") + patch);
    }
}

void ListResolver::planPatches(const ChangeLine & line)
{
    const std::vector<UModelIndex> sections = matchesOf(model, line.item);
    if (sections.empty())
        addNote(line.line, uFromUtf8(itemSpecToText(line.item)) + UString(" isn't in the image"));
    for (size_t i = 0; i < sections.size(); i++)
        patchSection(line, sections[i]);
}

// The line of the change that another one can't be together with, or 0 if it can't be by itself
UINT32 ListResolver::lineAgainst(const PlannedChange & change, const std::vector<PlannedChange> & taken) const
{
    UString problem;
    if (BuildSession(&model).add(change.change, problem) == 0)
        return 0;
    for (size_t i = 0; i < taken.size(); i++) {
        BuildSession session(&model);
        (void)session.add(taken[i].change, problem);
        if (session.add(change.change, problem) == 0)
            return taken[i].line;
    }
    return 0;
}

// Takes the changes that fit the image and each other
void ListResolver::takeChanges()
{
    BuildSession session(&model);
    std::vector<PlannedChange> taken;
    for (size_t i = 0; i < planned.size(); i++) {
        const PlannedChange & plan = planned[i];
        if (plan.isPatched && plan.change.bytes == model.body(plan.change.index))
            continue;
        UString problem;
        if (session.add(plan.change, problem) != 0) {
            taken.push_back(plan);
            continue;
        }
        const UINT32 other = lineAgainst(plan, taken);
        if (other != 0)
            problem += usprintf(" in line %u", other);
        addProblem(plan.line, problem);
    }
    if (taken.empty() && result.problems.empty()) {
        result.changesNothing = true;
        addProblem(0, UString("The list changes nothing in this image"));
    }
    if (result.problems.empty())
        result.changes = session.changes();
}

ResolvedList ListResolver::resolve()
{
    // Rows and addresses are others in another image
    const bool isForImage = list.imageHash == hashOf(TCG_HASH_ALGORITHM_ID_SHA256, image.bytes);
    for (size_t i = 0; i < list.lines.size(); i++) {
        const ChangeLine & line = list.lines[i];
        const bool isPlace = line.item.kind == ItemSpecKinds::Address || line.item.kind == ItemSpecKinds::Path;
        UByteArray file;
        if (i < files.size())
            file = files[i];
        if (isPlace && !isForImage)
            addProblem(line.line,
                       UString("The list is for another image, where other items are at the same places"));
        else if (line.kind == 0)
            planPatches(line);
        else
            planChange(line, file);
    }
    takeChanges();
    return result;
}

ResolvedList resolveChangeList(const ParsedImage & image, const ChangeList & list,
                               const std::vector<UByteArray> & files)
{
    return ListResolver(image, list, files).resolve();
}

// What an item can be named by in any image, with the kind 0 if there is nothing
static ItemSpec specByContents(const TreeModel & model, const UModelIndex & index)
{
    ItemSpec item;
    const UByteArray header = model.header(index);
    const UByteArray body = model.body(index);
    const UByteArray fileHeader = model.header(model.findParentOfType(index, Types::File));
    VOLUME_RECORD volumeRecord = { };
    INTEL_MICROCODE_HEADER intelHeader = { };
    AMD_MICROCODE_HEADER amdHeader = { };
    switch (model.type(index)) {
        case Types::File:
            if (ByteReader(header).read(0, item.guid))
                item.kind = ItemSpecKinds::File;
            break;
        case Types::Section:
            item.sectionType = model.subtype(index);
            if (ByteReader(fileHeader).read(0, item.guid))
                item.kind = ItemSpecKinds::Section;
            break;
        case Types::Volume:
            if (model.record(index, volumeRecord) && volumeRecord.hasExtendedHeader)
                item.kind = ItemSpecKinds::Volume;
            item.guid = volumeRecord.extendedHeaderGuid;
            break;
        case Types::Region:
            item.name = regionTypeToUString(model.subtype(index));
            if (!item.name.contains(UString(" "))) // One of an unknown type has one, and a line can't
                item.kind = ItemSpecKinds::Region;
            break;
        case Types::IntelMicrocode:
            if (ByteReader(body).read(0, intelHeader))
                item.kind = ItemSpecKinds::Microcode;
            item.number = intelHeader.ProcessorSignature;
            break;
        case Types::AmdMicrocode:
            if (ByteReader(body).read(0, amdHeader))
                item.kind = ItemSpecKinds::Microcode;
            item.number = amdHeader.ProcessorSignature;
            break;
    }
    return item;
}

static ItemSpec specByPlace(const TreeModel & model, const UModelIndex & index)
{
    ItemSpec item;
    item.kind = ItemSpecKinds::Path;
    for (UModelIndex current = index; current.isValid(); current = model.parent(current))
        item.rows.insert(item.rows.begin(), (UINT32)current.row());
    return item;
}

static ItemSpec specOf(const TreeModel & model, const UModelIndex & index)
{
    ItemSpec item = specByContents(model, index);
    const std::vector<UModelIndex> matches = matchesOf(model, item);
    const std::vector<UModelIndex>::const_iterator found = std::find(matches.begin(), matches.end(), index);
    if (item.kind == 0 || found == matches.end())
        return specByPlace(model, index);
    if (matches.size() > 1) {
        item.which = (UINT32)(found - matches.begin()) + 1;
        item.count = (UINT32)matches.size();
    }
    return item;
}

ChangeList changeListOf(const ParsedImage & image, const std::vector<ImageChange> & changes)
{
    ChangeList list;
    for (size_t i = 0; i < changes.size(); i++) {
        ChangeLine line;
        line.line = (UINT32)i + 1;
        line.kind = changes[i].kind;
        line.item = specOf(image.model, changes[i].index);
        line.file = changes[i].source;
        if (line.item.kind == ItemSpecKinds::Path)
            list.imageHash = hashOf(TCG_HASH_ALGORITHM_ID_SHA256, image.bytes);
        list.lines.push_back(line);
    }
    return list;
}
