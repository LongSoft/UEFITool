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
#include <set>
#include <string>

#include "bytereader.h"
#include "formats/amd/amd_microcode.h"
#include "formats/uefi/uefi_file.h"
#include "itemcopies.h"
#include "records.h"
#include "types.h"
#include "utef/limits.h"
#include "utef/places.h"
#include "utility.h"

static bool isFileWithGuid(const TreeModel & model, const UModelIndex & index, const EFI_GUID & guid)
{
    EFI_GUID own = { };
    return fileGuidOf(model, index, own) && memcmp(&own, &guid, sizeof(guid)) == 0;
}

static bool isSectionOf(const TreeModel & model, const UModelIndex & section, const EFI_GUID & guid)
{
    const UModelIndex file = model.findParentOfType(section, Types::File);
    if (isFileWithGuid(model, file, guid))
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

// Whether a microcode update is for a CPU ID, which can also be given in the long form for AMD's
static bool isMicrocodeFor(const TreeModel & model, const UModelIndex & index, const UINT64 cpuId)
{
    UINT32 own = 0;
    if (!microcodeCpuIdOf(model, index, own))
        return false;
    AMD_MICROCODE_HEADER amdHeader = { };
    const UByteArray update = model.body(index);
    const bool isAmd = model.type(index) == Types::AmdMicrocode && ByteReader(update).read(0, amdHeader);
    return own == cpuId || (isAmd && amdMicrocodeGetCpuId(&amdHeader) == cpuId);
}

static bool isMatch(const TreeModel & model, const UModelIndex & index, const ItemSpec & item)
{
    const UINT8 type = model.type(index);
    VOLUME_RECORD volumeRecord = { };
    switch (item.kind) {
        case ItemSpecKinds::File: return isFileWithGuid(model, index, item.guid);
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
    }
    return index;
}

static bool isRemoved(const TreeModel & model, const UModelIndex & index)
{
    for (UModelIndex item = index; item.isValid(); item = item.parent()) {
        if (model.action(item) == Actions::Remove)
            return true;
    }
    return false;
}

std::vector<UModelIndex> matchesOf(const TreeModel & model, const ItemSpec & item)
{
    std::vector<UModelIndex> matches;
    UModelIndex index;
    if (item.kind == ItemSpecKinds::Path)
        index = itemAt(model, item.rows);
    else if (item.kind == ItemSpecKinds::Place)
        index = itemAtPlace(model, item.pointer);
    else
        collectMatches(model, model.index(0, 0), item, matches);
    if (index.isValid() && !isRemoved(model, index))
        matches.push_back(index);
    return matches;
}

// Each item is compared with each other one, and nobody chooses among more by reading this
static const size_t MAX_COMPARED_ITEMS = 100;

// Which of several items hold the same, in the words of a list, such as "1/3 and 3/3 hold the same"
static UString sameOnes(const TreeModel & model, const std::vector<UModelIndex> & matches)
{
    UString text;
    if (matches.size() > MAX_COMPARED_ITEMS)
        return text;
    std::vector<bool> isTold(matches.size(), false);
    for (size_t i = 0; i < matches.size(); i++) {
        if (isTold[i])
            continue;
        std::vector<size_t> group(1, i);
        for (size_t k = i + 1; k < matches.size(); k++) {
            if (isTold[k] || !areCopies(model, matches[i], matches[k]))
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

// Each one is found by checks that go through the whole tree, and nobody reads more of them
const UINT32 maxMistakes = 100;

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
          files(lineFiles),
          patchWork(0)
    { }
    ResolvedList resolve();

private:
    const ParsedImage & image;
    const TreeModel & model;
    const ChangeList & list;
    const std::vector<UByteArray> & files;
    std::vector<PlannedChange> planned;
    std::map<const void*, size_t> patched; // The numbers of the planned changes of sections with patches
    UINT64 patchWork;                      // How many bytes all patches that look for something compare at most
    ResolvedList result;

    void addProblem(const UINT32 line, const UString & text,
                    const std::vector<UModelIndex> & matches = std::vector<UModelIndex>());
    void addNote(const UINT32 line, const UString & text);
    void addItems(const UINT32 line, const std::vector<UModelIndex> & items);
    std::vector<UModelIndex> chosenBy(const ChangeLine & line);
    void planChange(const ChangeLine & line, const UByteArray & file);
    void planPatches(const ChangeLine & line);
    bool isTooMuchWork(const BytePatch & patch, const UByteArray & body);
    void patchSection(const ChangeLine & line, const UModelIndex & section);
    void takeChanges();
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

void ListResolver::addItems(const UINT32 line, const std::vector<UModelIndex> & items)
{
    const ResolvedLine resolved = { line, items };
    if (!items.empty())
        result.lines.push_back(resolved);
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
        return std::vector<UModelIndex>(1, matches[(size_t)item.which - 1]);

    UString text = usprintf("%u items fit ", count) + name;
    if (count == 1)
        text = UString("Only one item fits ") + name;
    if (item.which > 0)
        text += UString(", and not ") + uFromUtf8(std::to_string(item.count)) + UString(" as the line says");
    else
        text += usprintf(", so the line has to say which one it means, such as 1/%u, or \"all\"", count);
    addProblem(line.line, text + sameOnes(model, matches), matches);
    return std::vector<UModelIndex>();
}

void ListResolver::planChange(const ChangeLine & line, const UByteArray & file)
{
    const std::vector<UModelIndex> items = chosenBy(line);
    addItems(line.line, items);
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

// A list for other programs can come from anywhere, so the format limits what its patches cost
bool ListResolver::isTooMuchWork(const BytePatch & patch, const UByteArray & body)
{
    if (!list.isUtef || !patch.isPattern)
        return false;
    patchWork += (UINT64)body.size() * (uToUtf8(patch.find).size() / 2);
    return patchWork > UtefLimits::PatchWork;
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
        if (isTooMuchWork(line.patches[i], body)) {
            addProblem(line.line, UString("The patches of the list have too much to look for in this image"));
            return;
        }
        UString problem;
        const UINT32 places = applyPatch(body, line.patches[i], problem);
        if (!problem.isEmpty())
            addProblem(line.line, UString("The patch ") + patch + UString(" of ") + name + UString(" ") + problem);
        else if (places == 0)
            addNote(line.line, UString("Nothing in ") + name + UString(" fits the patch ") + patch);
    }
}

// A line for all sections of a type in the files with a GUID can be for an image that has none. One that means a
// certain section has to find it
void ListResolver::planPatches(const ChangeLine & line)
{
    const bool isCertain = line.item.isAll || line.item.which > 0 || line.item.kind != ItemSpecKinds::Section;
    std::vector<UModelIndex> sections;
    if (isCertain)
        sections = chosenBy(line);
    else
        sections = matchesOf(model, line.item);
    if (isCertain && !sections.empty() && model.type(sections[0]) != Types::Section) {
        addProblem(line.line,
                   uFromUtf8(itemSpecToText(line.item))
                       + UString(" is no section, and only the bytes of one can be patched"));
        return;
    }
    if (sections.empty() && !isCertain)
        addNote(line.line, uFromUtf8(itemSpecToText(line.item)) + UString(" isn't in the image"));
    addItems(line.line, sections);
    for (size_t i = 0; i < sections.size(); i++)
        patchSection(line, sections[i]);
}

// Takes the changes that fit the image and each other
void ListResolver::takeChanges()
{
    std::vector<ImageChange> wanted;
    std::vector<UINT32> lines;
    for (size_t i = 0; i < planned.size(); i++) {
        const PlannedChange & plan = planned[i];
        if (plan.isPatched && plan.change.bytes == model.body(plan.change.index))
            continue;
        wanted.push_back(plan.change);
        lines.push_back(plan.line);
    }

    BuildSession session(&model);
    std::vector<UINT32> takenLines; // The numbers of the changes in the session begin at 1
    size_t next = 0;
    for (UINT32 mistakes = 0; mistakes < maxMistakes && next < wanted.size(); mistakes++) {
        const std::vector<ImageChange> rest(wanted.begin() + (std::ptrdiff_t)next, wanted.end());
        UString problem;
        UINT32 other = 0;
        const size_t end = next + session.addFitting(rest, problem, other);
        takenLines.insert(takenLines.end(), lines.begin() + (std::ptrdiff_t)next,
                          lines.begin() + (std::ptrdiff_t)end);
        next = end + 1;
        if (end == wanted.size())
            break;
        if (other != 0)
            problem += usprintf(" in line %u", takenLines[other - 1]);
        addProblem(lines[end], problem);
    }
    if (next < wanted.size())
        addProblem(lines[next], UString("The list has too many mistakes, so the rest of it isn't checked"));
    if (takenLines.empty() && result.problems.empty()) {
        result.changesNothing = true;
        addProblem(0, UString("The list changes nothing in this image"));
    }
    if (result.problems.empty())
        result.changes = session.changes();
}

ResolvedList ListResolver::resolve()
{
    // Whoever names the image wants no other one changed. Rows and addresses are others there, and so can be the
    // files that a GUID names
    if (!list.imageHash.isEmpty() && list.imageHash != hashOf(TCG_HASH_ALGORITHM_ID_SHA256, image.bytes)) {
        addProblem(list.imageLine, UString("The list is for another image, whose SHA-256 it names"));
        return result;
    }
    if (list.hasImageSize && list.imageSize != (UINT64)image.bytes.size()) {
        addProblem(list.imageLine, UString("The list names the SHA-256 of this image, but another size"));
        return result;
    }
    for (size_t i = 0; i < list.lines.size(); i++) {
        const ChangeLine & line = list.lines[i];
        UByteArray file;
        if (i < files.size())
            file = files[i];
        if (line.kind == 0)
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
    VOLUME_RECORD volumeRecord = { };
    UINT32 cpuId = 0;
    switch (model.type(index)) {
        case Types::File:
            if (fileGuidOf(model, index, item.guid))
                item.kind = ItemSpecKinds::File;
            break;
        case Types::Section:
            item.sectionType = model.subtype(index);
            if (fileGuidOf(model, model.findParentOfType(index, Types::File), item.guid))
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
        case Types::AmdMicrocode:
            if (microcodeCpuIdOf(model, index, cpuId))
                item.kind = ItemSpecKinds::Microcode;
            item.number = cpuId;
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

// Whether the changes from one on do the same to every item that its line can mean, so that one line says it all
static bool areAllOfName(const std::vector<ImageChange> & changes, const std::vector<ItemSpec> & items,
                         const size_t first)
{
    const UINT64 count = items[first].count;
    if (count < 2 || count > changes.size() - first)
        return false;
    std::set<UINT64> which;
    for (size_t i = first; i < first + count; i++) {
        const bool isSameChange = changes[i].kind == changes[first].kind
            && changes[i].source == changes[first].source
            && changes[i].bytes == changes[first].bytes;
        ItemSpec item = items[i];
        item.which = items[first].which;
        if (!isSameChange || itemSpecToText(item) != itemSpecToText(items[first]))
            return false;
        which.insert(items[i].which);
    }
    return which.size() == count;
}

ChangeList changeListOf(const ParsedImage & image, const std::vector<ImageChange> & changes)
{
    ChangeList list;
    std::vector<ItemSpec> items;
    for (size_t i = 0; i < changes.size(); i++)
        items.push_back(specOf(image.model, changes[i].index));
    size_t next = 0;
    for (size_t i = 0; i < changes.size(); i = next) {
        next = i + 1;
        ChangeLine line;
        line.line = (UINT32)list.lines.size() + 1;
        line.kind = changes[i].kind;
        line.item = items[i];
        if (areAllOfName(changes, items, i)) {
            next = i + (size_t)items[i].count;
            line.item.isAll = true;
            line.item.which = 0;
            line.item.count = 0;
        }
        line.file = changes[i].source;
        if (line.item.kind == ItemSpecKinds::Path)
            list.imageHash = hashOf(TCG_HASH_ALGORITHM_ID_SHA256, image.bytes);
        list.lines.push_back(line);
    }
    return list;
}
