/* treewriter.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "treewriter.h"

#include <algorithm>

#include "../records.h"
#include "../types.h"
#include "../utility.h"
#include "limits.h"
#include "lines.h"
#include "names.h"
#include "places.h"

UtefTreeWriter::UtefTreeWriter(const ParsedImage & image, const std::string & program, const std::string & version,
                               const bool hasInfo)
    : image(image),
      program(program),
      version(version),
      hasInfo(hasInfo)
{
    for (size_t i = 0; i < image.messages.size(); i++)
        messagesOf[image.messages[i].index.internalPointer()].push_back(i);
    findSplitItems();
    walk = walkTo(UModelIndex());
    // Neither of two items that go together is there without the other one
    for (UModelIndex end = itemWithoutOther(walk); end.isValid(); end = itemWithoutOther(walk))
        walk = walkTo(end);
}

void UtefTreeWriter::findSplitItems()
{
    const TreeModel & model = image.model;
    std::map<UINT32, UModelIndex> starts; // By their base
    std::map<UINT32, UModelIndex> rests;  // By the base of the item they belong to
    std::vector<UModelIndex> left(1, UModelIndex());
    while (!left.empty()) {
        const UModelIndex parent = left.back();
        left.pop_back();
        for (int row = 0; row < model.rowCount(parent); row++) {
            const UModelIndex index = model.index(row, 0, parent);
            SPLIT_ITEM_REST_RECORD rest = { };
            left.push_back(index);
            if (model.type(index) != Types::CpdPartition || isInOwnData(model, index))
                continue;
            if (hasJoinedData(model, index))
                starts[model.base(index)] = index;
            if (model.record(index, rest))
                rests[rest.itemBase] = index;
        }
    }
    for (const std::pair<const UINT32, UModelIndex> & rest : rests) {
        const std::map<UINT32, UModelIndex>::const_iterator start = starts.find(rest.first);
        if (start != starts.end())
            splitItems[rest.second.internalPointer()] = { start->second, rest.second };
    }
}

// The written part of a split item whose other part is left out, if there is one
UModelIndex UtefTreeWriter::itemWithoutOther(const Walk & walked) const
{
    for (const std::pair<const void* const, SplitItem> & split : splitItems) {
        const bool hasStart = walked.written.count(split.second.start.internalPointer()) != 0;
        const bool hasRest = walked.written.count(split.second.rest.internalPointer()) != 0;
        if (hasStart && !hasRest)
            return split.second.start;
        if (hasRest && !hasStart)
            return split.second.rest;
    }
    return UModelIndex();
}

UByteArray UtefTreeWriter::data() const
{
    if (walk.dataSize > INT32_MAX)
        return UByteArray();
    UByteArray data = image.bytes;
    for (const UModelIndex & holder : walk.holders)
        data += image.model.uncompressedData(holder);
    return data;
}

void UtefTreeWriter::write(std::ostream & out, const UByteArray* data) const
{
    JsonObject start = utefStart("tree", program, version);
    start.object("image", utefFile(image.bytes));
    if (data)
        start.object("data", utefFile(*data));
    out << start.str() << "\n" << walk.lines.str() << utefEnd("done", 0).str() << "\n";
}

// The format has this one code for whatever a stream lacks, so that a program can look for it
static JsonObject leftOut(const std::string & text)
{
    JsonObject line;
    line.text("kind", "message").text("level", "warning").text("code", "items-left-out").text("text", text);
    return line;
}

UtefTreeWriter::Walk UtefTreeWriter::walkTo(const UModelIndex & end) const
{
    Walk walked = {
        end,   UtefLines(),  (UINT64)image.bytes.size(), std::vector<UModelIndex>(), std::set<const void*>(),
        false, UModelIndex()
    };
    (void)writeItemsBelow(walked, { UModelIndex(), std::string(), 0, false }, 0);
    if (!walked.isCut)
        (void)writeMessages(walked, UModelIndex(), std::string());
    if (!walked.isCut)
        return walked;
    JsonObject line = leftOut("The tree goes beyond the limits of the format. What would follow is left out");
    if (walked.cutBelow.isValid())
        line.object("item", utefPointer(image.model, walked.cutBelow));
    (void)walked.lines.add(line, true);
    return walked;
}

// Returns false as soon as nothing more can be written, like all that call it
bool UtefTreeWriter::writeItem(Walk & walked, const Item & item) const
{
    const TreeModel & model = image.model;
    const UModelIndex & index = item.index;
    const ItemPlace place = placeOf(model, index);
    const size_t rows = (size_t)std::count(item.path.begin(), item.path.end(), '.') + 1;
    const bool hasOwnData = holdsOwnData(model, index);
    UINT64 ownSize = 0;
    if (hasOwnData)
        ownSize = (UINT64)model.uncompressedData(index).size();
    const bool fits = index != walked.end
        && place.size() <= UtefLimits::Ranges
        && rows <= UtefLimits::Rows
        && walked.dataSize + ownSize <= UtefLimits::FileSize;
    if (!fits || !walked.lines.add(lineOf(walked, item, place))) {
        walked.isCut = true;
        walked.cutBelow = index.parent();
        return false;
    }
    walked.written.insert(index.internalPointer());
    // Offsets count from the start of the item, whose header isn't in the data that it has of its own
    UINT64 start = item.start + model.offset(index);
    if (hasOwnData) {
        start = walked.dataSize - model.headerSize(index);
        walked.holders.push_back(index);
        walked.dataSize += ownSize;
    }
    return writeMessages(walked, index, item.path) && writeItemsBelow(walked, item, start);
}

bool UtefTreeWriter::writeItemsBelow(Walk & walked, const Item & item, const UINT64 start) const
{
    const TreeModel & model = image.model;
    const UModelIndex & parent = item.index;
    const bool hasOwnData = holdsOwnData(model, parent);
    // The data of such an item goes on elsewhere, and the format has no place for what lies there
    const bool isCutOff = !hasOwnData && !model.hasEmptyUncompressedData(parent);
    Item below = item;
    below.start = start;
    if (hasOwnData)
        below.isInJoinedData = hasJoinedData(model, parent);
    std::string front;
    if (parent.isValid())
        front = item.path + ".";
    for (int row = 0; row < model.rowCount(parent); row++) {
        below.index = model.index(row, 0, parent);
        if (fillsSameType(model, below.index)) {
            // What is said about it and what lies in it goes to the one around it, which has the same bytes
            below.path = item.path;
            return writeMessages(walked, below.index, item.path) && writeItemsBelow(walked, below, start);
        }
        below.path = front + std::to_string(row);
        if (isCutOff && (UINT64)model.offset(below.index) + model.fullSize(below.index) > model.fullSize(parent)) {
            JsonObject line = leftOut("Only the items in the first part of the data are here");
            return walked.lines.add(line.object("item", utefPointer(model, parent)), true);
        }
        if (!writeItem(walked, below))
            return false;
    }
    return true;
}

bool UtefTreeWriter::writeMessages(Walk & walked, const UModelIndex & index, const std::string & path) const
{
    const std::map<const void*, std::vector<size_t>>::const_iterator found =
        messagesOf.find(index.internalPointer());
    for (size_t i = 0; found != messagesOf.end() && i < found->second.size(); i++) {
        if (walked.lines.add(lineOf(image.messages[found->second[i]], path)))
            continue;
        walked.isCut = true;
        walked.cutBelow = index;
        return false;
    }
    return true;
}

JsonObject UtefTreeWriter::lineOf(const Walk & walked, const Item & item, const ItemPlace & place) const
{
    const TreeModel & model = image.model;
    const UModelIndex & index = item.index;
    const UINT8 type = model.type(index);
    const char* const subtypeName = utefSubtypeName(type, model.subtype(index));
    JsonObject line;
    line.text("kind", "item").text("path", item.path).text("type", utefTypeText(type));
    if (subtypeName)
        line.text("subtype", subtypeName);
    if (type == Types::File || type == Types::Section)
        line.number("number", model.subtype(index));
    EFI_GUID guid = { };
    if (guidOfItem(model, index, guid))
        line.text("guid", uToUtf8(guidToUString(guid, false)));
    else
        line.text("name", uToUtf8(model.name(index)));
    line.text("text", uToUtf8(model.text(index))).number("at", item.start + model.offset(index));
    line.number("header", model.headerSize(index)).number("body", model.bodySize(index));
    if (model.tailSize(index) != 0)
        line.number("tail", model.tailSize(index));
    if (!model.hasEmptyAlignmentBytes(index))
        line.number("alignment", (UINT64)model.alignmentBytes(index).size());
    const char* const packing = utefPackingName(model.packing(index));
    if (packing)
        line.text("packing", packing);
    if (holdsOwnData(model, index))
        line.object("inner", utefRange(walked.dataSize, (UINT64)model.uncompressedData(index).size()));
    if (item.isInJoinedData)
        addImageRanges(line, index);
    const std::map<const void*, SplitItem>::const_iterator split = splitItems.find(index.internalPointer());
    if (split != splitItems.end())
        line.object("continues", utefPointer(model, split->second.start));
    if (model.address(index) != NO_ITEM_ADDRESS)
        line.text("address", utefHex(model.address(index)));
    UINT32 cpuId = 0;
    if (microcodeCpuIdOf(model, index, cpuId))
        line.text("microcode", utefHex(cpuId));
    addCoverage(line, index);
    line.list("place", utefRanges(place));
    if (hasInfo)
        line.text("info", uToUtf8(model.info(index)));
    return line;
}

// The places in the image of data that is joined from two of them, in the order of the image
void UtefTreeWriter::addImageRanges(JsonObject & line, const UModelIndex & index) const
{
    std::vector<std::pair<UINT32, UINT32>> places = image.model.imageRanges(index);
    std::sort(places.begin(), places.end());
    std::vector<JsonObject> ranges;
    for (const std::pair<UINT32, UINT32> & place : places)
        ranges.push_back(utefRange(place.first, place.second));
    line.list("image_ranges", ranges);
}

void UtefTreeWriter::addCoverage(JsonObject & line, const UModelIndex & index) const
{
    const UINT8 amount = image.model.coverage(index);
    if (amount == ItemCoverage::None)
        return;
    const UINT8 result = image.model.coverageResult(index);
    std::string amountName = "partial";
    if (amount == ItemCoverage::Full)
        amountName = "full";
    std::string way = "hash";
    if (image.model.coverageKind(index) == CoverageKinds::Signature)
        way = "signature";
    std::string resultName = "not-verified";
    if (result == IntegrityResults::Valid)
        resultName = "valid";
    else if (result == IntegrityResults::Invalid)
        resultName = "invalid";
    JsonObject coverage;
    coverage.text("amount", amountName).text("by", way).text("result", resultName);
    line.object("coverage", coverage);
}

JsonObject UtefTreeWriter::lineOf(const Message & message, const std::string & path) const
{
    JsonObject line;
    line.text("kind", "message").text("level", uToUtf8(messageLevelToUString(message.level)));
    line.text("code", uToUtf8(messageNumberToUString(message.number))).text("text", uToUtf8(message.text));
    if (!path.empty())
        line.object("item", utefPointer(pointerTo(image.model, message.index), path));
    return line;
}
