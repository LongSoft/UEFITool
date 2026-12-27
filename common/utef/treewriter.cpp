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

#include "../types.h"
#include "../utility.h"
#include "lines.h"
#include "names.h"
#include "places.h"

static const char* const programName = "UEFIExtract";

void writeUtefProblem(std::ostream & out, const std::string & version, const UByteArray* image,
                      const std::string & problem, const std::string & exit, const UINT64 exitCode)
{
    JsonObject start = utefStart("tree", programName, version);
    if (image)
        start.object("image", utefFile(*image));
    out << start.str() << "\n" << utefProblem(problem).str() << "\n" << utefEnd(exit, exitCode).str() << "\n";
}

UtefTreeWriter::UtefTreeWriter(const ParsedImage & image, const std::string & version)
    : image(image),
      version(version),
      dataSize((UINT64)image.bytes.size())
{
    findHolders(UModelIndex());
    for (size_t i = 0; i < image.messages.size(); i++)
        messagesOf[image.messages[i].index.internalPointer()].push_back(i);
}

void UtefTreeWriter::findHolders(const UModelIndex & parent)
{
    const TreeModel & model = image.model;
    for (int row = 0; row < model.rowCount(parent); row++) {
        const UModelIndex index = model.index(row, 0, parent);
        if (!model.hasEmptyUncompressedData(index)) {
            holders.push_back(index);
            starts[index.internalPointer()] = dataSize;
            dataSize += (UINT64)model.uncompressedData(index).size();
        }
        findHolders(index);
    }
}

UByteArray UtefTreeWriter::data() const
{
    if (dataSize > INT32_MAX)
        return UByteArray();
    UByteArray data = image.bytes;
    for (const UModelIndex & holder : holders)
        data += image.model.uncompressedData(holder);
    return data;
}

void UtefTreeWriter::write(std::ostream & out, const UByteArray* data, const bool hasInfo) const
{
    JsonObject start = utefStart("tree", programName, version);
    start.object("image", utefFile(image.bytes));
    if (data)
        start.object("data", utefFile(*data));
    out << start.str() << "\n";
    for (int row = 0; row < image.model.rowCount(UModelIndex()); row++)
        writeItems(out, { image.model.index(row, 0), std::to_string(row), 0, true }, hasInfo);
    const std::map<const void*, std::vector<size_t>>::const_iterator others = messagesOf.find(NULL);
    if (others != messagesOf.end()) {
        for (const size_t number : others->second)
            writeMessage(out, image.messages[number], "");
    }
    out << utefEnd("done", 0).str() << "\n";
}

void UtefTreeWriter::writeItems(std::ostream & out, const Item & item, const bool hasInfo) const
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
    line.text("text", uToUtf8(model.text(index)));
    addData(line, item);
    addCoverage(line, index);
    line.list("place", utefRanges(placeOf(model, index)));
    if (hasInfo)
        line.text("info", uToUtf8(model.info(index)));
    out << line.str() << "\n";

    const std::map<const void*, std::vector<size_t>>::const_iterator messages =
        messagesOf.find(index.internalPointer());
    if (messages != messagesOf.end()) {
        for (const size_t number : messages->second)
            writeMessage(out, image.messages[number], item.path);
    }

    // Offsets count from the start of the item, whose header isn't in the data that it has of its own
    const std::map<const void*, UINT64>::const_iterator own = starts.find(index.internalPointer());
    Item below = item;
    below.start = own == starts.end() ? item.start + model.offset(index) : own->second - model.headerSize(index);
    below.isInImage = item.isInImage && !model.holdsUnpackedData(index);
    for (int row = 0; row < model.rowCount(index); row++) {
        below.index = model.index(row, 0, index);
        below.path = item.path + "." + std::to_string(row);
        writeItems(out, below, hasInfo);
    }
}

void UtefTreeWriter::addData(JsonObject & line, const Item & item) const
{
    const TreeModel & model = image.model;
    const UINT64 at = item.start + model.offset(item.index);
    line.number("at", at);
    line.number("header", model.headerSize(item.index)).number("body", model.bodySize(item.index));
    if (model.tailSize(item.index) != 0)
        line.number("tail", model.tailSize(item.index));
    const char* const packing = utefPackingName(model.packing(item.index));
    if (packing)
        line.text("packing", packing);
    const std::map<const void*, UINT64>::const_iterator own = starts.find(item.index.internalPointer());
    if (own != starts.end())
        line.object("inner", utefRange(own->second, (UINT64)model.uncompressedData(item.index).size()));
    // Behind the image lie only joined data that are in the image too, or unpacked ones that aren't
    if (item.isInImage && at >= (UINT64)image.bytes.size()) {
        std::vector<JsonObject> ranges;
        for (const std::pair<UINT32, UINT32> & range : model.imageRanges(item.index))
            ranges.push_back(utefRange(range.first, range.second));
        line.list("image_ranges", ranges);
    }
    if (model.address(item.index) != NO_ITEM_ADDRESS)
        line.text("address", utefHex(model.address(item.index)));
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

void UtefTreeWriter::writeMessage(std::ostream & out, const Message & message, const std::string & path) const
{
    JsonObject line;
    line.text("kind", "message").text("level", uToUtf8(messageLevelToUString(message.level)));
    line.text("code", uToUtf8(messageNumberToUString(message.number))).text("text", uToUtf8(message.text));
    if (!path.empty()) {
        line.object("item", utefPointer(pointerTo(image.model, message.index), path));
    }
    out << line.str() << "\n";
}
