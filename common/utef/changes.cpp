/* changes.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "changes.h"

#include <algorithm>

#include "../buildsession.h"
#include "../types.h"
#include "../utility.h"
#include "characters.h"
#include "fields.h"
#include "json.h"
#include "limits.h"
#include "names.h"
#include "values.h"

namespace {

// Reads one line after the other
class ChangesReader {
public:
    ChangesReader(ChangeList & list, std::vector<ListRemark> & problems, std::vector<ListRemark> & notes)
        : list(list),
          problems(problems),
          notes(notes),
          number(0),
          isEnded(false),
          isOther(false),
          patchCount(0),
          findSize(0)
    { }
    void read(const std::string & text);

private:
    ChangeList & list;
    std::vector<ListRemark> & problems;
    std::vector<ListRemark> & notes;
    UINT32 number;
    bool isEnded;
    bool isOther;        // Its first line is wrong, so nobody knows what the others mean
    std::string problem; // Of the line that is read
    size_t patchCount;
    size_t findSize; // Of all patches in bytes

    void addProblem(const UINT32 line, const std::string & text);
    void addNote(const UINT32 line, const std::string & text);
    void readBehindEnd(const std::string & text, const size_t start);
    void readLine(const JsonValue & value);
    void readStart(Fields & fields);
    void readImage(const JsonValue & value);
    void readProblem(Fields & fields);
    void readEnd(Fields & fields);
    void readChange(Fields & fields);
    void readKind(Fields & fields, const std::string & what, ChangeLine & line);
    void readData(Fields & fields, ChangeLine & line);
    void readPins(Fields & fields, ChangeLine & line);
    void readPatches(Fields & change, ChangeLine & line);
    void readPatch(Fields & fields, BytePatch & patch);
    void readItem(const JsonValue & value, ItemSpec & item);
    void readPointer(Fields & fields, ItemSpec & item);
    void readFile(Fields & fields, ItemSpec & item);
};

} // namespace

static ListRemark remarkOn(const UINT32 line, const std::string & text)
{
    const ListRemark remark = { line, uFromUtf8(text), std::vector<UModelIndex>() };
    return remark;
}

void ChangesReader::addProblem(const UINT32 line, const std::string & text)
{
    problems.push_back(remarkOn(line, text));
}

void ChangesReader::addNote(const UINT32 line, const std::string & text)
{
    notes.push_back(remarkOn(line, text));
}

// The image that the list is for
void ChangesReader::readImage(const JsonValue & value)
{
    Fields fields(value, problem);
    UByteArray hash;
    if (!readUtefHash(fields.text("sha256"), hash))
        fields.refuseForm("sha256");
    const UINT64 size = fields.number("size");
    if (size > UtefLimits::FileSize)
        fields.refuse("The image that the list names is too large");
    fields.refuseRest();
    if (!fields.isRight())
        return;
    list.imageHash = hash;
    list.imageLine = number;
    list.hasImageSize = true;
    list.imageSize = size;
}

void ChangesReader::readStart(Fields & fields)
{
    if (fields.text("format") != "utef")
        fields.refuse("The format of the list isn't \"utef\"");
    if (fields.number("version") != 1)
        fields.refuse("The list has a version of the format that isn't known");
    if (fields.text("content") != "changes")
        fields.refuse("The file has no changes in it, but something else");
    isOther = !fields.isRight();
    if (fields.has("program") != fields.has("program_version"))
        fields.refuse("The fields \"program\" and \"program_version\" stand only together");
    (void)fields.words("program", false);
    (void)fields.words("program_version", false);
    const JsonValue* const image = fields.take("image", JsonKinds::Object, false);
    if (image)
        readImage(*image);
}

// The program that wrote the list says why there isn't one
void ChangesReader::readProblem(Fields & fields)
{
    const std::string text = fields.words("text");
    if (number != 2)
        fields.refuse("A line of the kind \"problem\" stands only behind the first one");
    fields.refuseRest();
    fields.refuse("The program that wrote the list couldn't finish it: " + printable(text));
}

void ChangesReader::readEnd(Fields & fields)
{
    static const char* const results[] = {
        "wrong-arguments", "wrong-list",        "wrong-file", "refused",
        "open-questions",  "nothing-to-change", "no-memory",  "ended-otherwise"
    };
    const bool hasResult = fields.has("exit");
    const std::string result = fields.text("exit", false);
    (void)fields.number("exit_code", false);
    if (fields.has("exit_code") && !hasResult)
        fields.refuse("The field \"exit_code\" stands only beside \"exit\"");
    fields.refuseRest();
    if (!hasResult)
        return;
    for (const char* const known : results) {
        if (result == known)
            fields.refuse("The program that wrote the list didn't finish it, and ended with \"" + result + "\"");
    }
    fields.refuseForm("exit");
}

void ChangesReader::readKind(Fields & fields, const std::string & what, ChangeLine & line)
{
    if (what == "replace") {
        line.kind = ChangeKinds::Replace;
        if (fields.has("part") && fields.text("part") != "body")
            fields.refuseForm("part");
        if (fields.has("part"))
            line.kind = ChangeKinds::ReplaceBody;
    }
    else if (what == "insert") {
        const std::string position = fields.text("position");
        if (position == "before")
            line.kind = ChangeKinds::InsertBefore;
        else if (position == "after")
            line.kind = ChangeKinds::InsertBehind;
        else if (position == "into")
            line.kind = ChangeKinds::InsertInto;
        else
            fields.refuseForm("position");
    }
    else if (what == "remove")
        line.kind = ChangeKinds::Remove;
    else if (what == "keep")
        line.kind = ChangeKinds::Keep;
    else if (what != "patch")
        fields.refuseForm("do");
}

// The new data, which are in a file or in the line
void ChangesReader::readData(Fields & fields, ChangeLine & line)
{
    if (fields.has("file") == fields.has("bytes")) {
        fields.refuse("A change needs its data either in \"file\" or in \"bytes\"");
        return;
    }
    if (fields.has("file")) {
        const std::string name = fields.text("file");
        const std::string wrong = payloadNameProblem(name);
        if (!wrong.empty())
            fields.refuse("The name of the file " + printable(name) + " " + wrong);
        line.file = uFromUtf8(name);
        readPins(fields, line);
        return;
    }
    const std::string digits = fields.text("bytes");
    if (!isUtefBytes(digits))
        fields.refuseForm("bytes");
    line.bytes = utefBytes(digits);
}

// What the file has to hold
void ChangesReader::readPins(Fields & fields, ChangeLine & line)
{
    if (fields.has("sha256") && !readUtefHash(fields.text("sha256"), line.fileHash))
        fields.refuseForm("sha256");
    line.hasFileSize = fields.has("size");
    line.fileSize = fields.number("size", false);
    if (line.fileSize > UtefLimits::FileSize)
        fields.refuseForm("size");
}

void ChangesReader::readPatch(Fields & fields, BytePatch & patch)
{
    const std::string write = fields.text("write");
    if (!isUtefPattern(write))
        fields.refuseForm("write");
    patch.replace = uFromUtf8(write);
    patch.isPattern = fields.has("find");
    if (patch.isPattern == fields.has("offset"))
        fields.refuse("A patch needs either \"find\" or \"offset\"");
    patch.offset = fields.number("offset", false);
    const std::string find = fields.text("find", false);
    if (patch.isPattern && !isUtefPattern(find))
        fields.refuseForm("find");
    if (find.size() / 2 > UtefLimits::FindSize)
        fields.refuse("A patch looks for more than 4096 bytes");
    patch.find = uFromUtf8(find);
    findSize += find.size() / 2;
    fields.refuseRest();
}

void ChangesReader::readPatches(Fields & change, ChangeLine & line)
{
    const JsonValue* const patches = change.take("patches", JsonKinds::List);
    for (size_t i = 0; patches && i < patches->items.size(); i++) {
        const JsonValue & value = patches->items[i];
        Fields fields(value, problem);
        if (value.kind != JsonKinds::Object) {
            change.refuseForm("patches");
            return;
        }
        BytePatch patch = { };
        readPatch(fields, patch);
        line.patches.push_back(patch);
    }
    patchCount += line.patches.size();
    if (line.patches.size() > UtefLimits::PatchesOfChange)
        change.refuse("The change has more than 64 patches");
    if (patchCount > UtefLimits::PatchesOfStream)
        change.refuse("The list has more than 4096 patches");
    if (findSize > UtefLimits::FindSizeOfStream)
        change.refuse("The patches of the list look for more than 1048576 bytes in all");
}

// An item by its place, type and GUID. The path beside them is only a hint for people
void ChangesReader::readPointer(Fields & fields, ItemSpec & item)
{
    item.kind = ItemSpecKinds::Place;
    const JsonValue* const place = fields.take("place", JsonKinds::List);
    for (size_t i = 0; place && i < place->items.size(); i++) {
        Fields range(place->items[i], problem);
        if (place->items[i].kind != JsonKinds::Object || i == UtefLimits::Ranges) {
            fields.refuseForm("place");
            return;
        }
        const PlaceRange found = { range.number("at"), range.number("size") };
        range.refuseRest();
        item.pointer.place.push_back(found);
    }
    const std::string type = fields.text("type");
    item.pointer.type = utefTypeOfName(type);
    if (item.pointer.type == 0)
        fields.refuseForm("type");
    item.pointer.hasGuid = fields.has("guid");
    if (item.pointer.hasGuid && !readUtefGuid(fields.text("guid"), item.pointer.guid))
        fields.refuseForm("guid");
    if (fields.has("path") && !isUtefPath(fields.text("path")))
        fields.refuseForm("path");
    if (list.imageHash.isEmpty()) {
        fields.refuse("An item can be named by its place only in a list that names its image");
        return;
    }
    // No sum of two numbers up to 2^53 is too large for 64 bits
    if (!item.pointer.place.empty() && item.pointer.place[0].at + item.pointer.place[0].size > list.imageSize)
        fields.refuse("The place of the item reaches beyond the end of the image");
}

// A file by its GUID, or a section by its type and the GUID of the file it is in
void ChangesReader::readFile(Fields & fields, ItemSpec & item)
{
    item.kind = ItemSpecKinds::File;
    if (!readUtefGuid(fields.text("guid"), item.guid))
        fields.refuseForm("guid");
    if (!fields.has("number"))
        return;
    item.kind = ItemSpecKinds::Section;
    const UINT64 type = fields.number("number");
    if (type > UINT8_MAX)
        fields.refuseForm("number");
    item.sectionType = (UINT8)type;
}

void ChangesReader::readItem(const JsonValue & value, ItemSpec & item)
{
    Fields fields(value, problem);
    if (fields.has("place") || fields.has("type")) {
        readPointer(fields, item);
        fields.refuseRest();
        return;
    }
    if (fields.has("volume")) {
        item.kind = ItemSpecKinds::Volume;
        if (!readUtefGuid(fields.text("volume"), item.guid))
            fields.refuseForm("volume");
    }
    else if (fields.has("region")) {
        item.kind = ItemSpecKinds::Region;
        UINT8 subtype = 0;
        if (!utefSubtypeOfName(Types::Region, fields.text("region"), subtype))
            fields.refuseForm("region");
        item.name = regionTypeToUString(subtype);
    }
    else if (fields.has("microcode")) {
        item.kind = ItemSpecKinds::Microcode;
        UINT64 cpuId = 0;
        if (!readUtefHex(fields.text("microcode"), cpuId) || cpuId > UINT32_MAX)
            fields.refuseForm("microcode");
        item.number = (UINT32)cpuId;
    }
    else if (fields.has("guid"))
        readFile(fields, item);
    else if (fields.has("path"))
        fields.refuse("An item can't be named by its path alone, which another version may give to another one");
    else
        fields.refuse("There is nothing that names the item");
    const std::string which = fields.text("which", false);
    item.isAll = which == "all";
    if (!which.empty() && !item.isAll && !readUtefWhich(which, item.which, item.count))
        fields.refuseForm("which");
    fields.refuseRest();
}

void ChangesReader::readChange(Fields & fields)
{
    ChangeLine line;
    line.line = number;
    const std::string what = fields.text("do");
    readKind(fields, what, line);
    const JsonValue* const item = fields.take("item", JsonKinds::Object);
    if (item)
        readItem(*item, line.item);
    if (what == "patch") {
        readPatches(fields, line);
        const bool isSection = line.item.kind == ItemSpecKinds::Section
            || (line.item.kind == ItemSpecKinds::Place && line.item.pointer.type == Types::Section);
        if (!isSection)
            fields.refuse("Only the bytes of a section can be patched");
    }
    else if (what == "replace" || what == "insert")
        readData(fields, line);
    list.lines.push_back(line);
}

// What is wrong with a line before it is read as JSON, or nothing
static std::string framingProblem(const std::string & text)
{
    if (text.find('\r') != std::string::npos)
        return "The line has a carriage return in it. Only a line feed ends a line of such a list";
    if (text.size() < 2 || text[0] != '{' || text.back() != '}')
        return "The line doesn't begin with { and end with }";
    return std::string();
}

// The kind of a line, or nothing if it has none
static std::string kindOf(const JsonValue & line)
{
    const JsonValue* const kind = line.field("kind");
    return kind && kind->kind == JsonKinds::Text ? kind->text : std::string();
}

void ChangesReader::readLine(const JsonValue & value)
{
    Fields fields(value, problem);
    const std::string kind = fields.text("kind");
    if (number == 1 && kind != "start") {
        fields.refuse("The list doesn't begin with a line of the kind \"start\"");
        isOther = true;
    }
    else if (kind == "start")
        readStart(fields);
    else if (kind == "change")
        readChange(fields);
    else if (kind == "problem")
        readProblem(fields);
    else if (kind == "end")
        readEnd(fields);
    else
        fields.refuse("A list can't have a line of the kind \"" + printable(kind) + "\"");
    fields.refuseRest();
}

// A second list makes the file one that nothing can say anything about, as the lines of both have the same numbers
void ChangesReader::readBehindEnd(const std::string & text, const size_t start)
{
    size_t lineStart = start;
    while (lineStart < text.size()) {
        const size_t lineEnd = std::min(text.find('\n', lineStart), text.size());
        const std::string line = text.substr(lineStart, lineEnd - lineStart);
        JsonValue value;
        std::string ignored;
        if (framingProblem(line).empty() && readJson(line, value, ignored) && kindOf(value) == "start")
            list.startCount++;
        if (lineStart == start && list.startCount > 1) {
            addProblem(0, "The file has several lists in it, and only one can be applied at a time");
            return;
        }
        lineStart = lineEnd + 1;
    }
    if (start < text.size())
        addNote(0, "What stands behind the end of the list isn't read"); // It is no line of the list
}

void ChangesReader::read(const std::string & text)
{
    size_t start = 0;
    while (start < text.size() && !isEnded) {
        const size_t end = text.find('\n', start);
        number++;
        if (end == std::string::npos) {
            addProblem(number, "The line has no line feed at its end, so the list was cut off");
            return;
        }
        if (end - start > UtefLimits::LineSize) {
            addProblem(number, "The line has more than 1048576 bytes, and the rest of the list isn't read");
            return;
        }
        if (number > UtefLimits::Lines || end >= UtefLimits::StreamSize) {
            addProblem(number, "The list has more than 1000000 lines or 268435456 bytes, and the rest isn't read");
            return;
        }
        const std::string line = text.substr(start, end - start);
        start = end + 1;
        problem = framingProblem(line);
        if (!problem.empty()) {
            addProblem(number, problem);
            return;
        }
        JsonValue value;
        const bool isRead = readJson(line, value, problem);
        const std::string kind = kindOf(value);
        if (isRead && kind == "start")
            list.startCount++;
        if (isRead && kind == "start" && number > 1) {
            addProblem(number, "Another list begins in front of the end of this one");
            return;
        }
        isEnded = isRead && kind == "end";
        if (isOther)
            continue;
        if (isRead)
            readLine(value);
        else
            isOther = number == 1;
        if (!problem.empty())
            addProblem(number, problem);
    }
    if (!isEnded) {
        addProblem(number, "The list has no end, so a part of it can be missing");
        return;
    }
    list.streamSize = (UINT32)start;
    readBehindEnd(text, start);
}

bool isUtefStream(const UByteArray & text)
{
    return !text.isEmpty() && text.at(0) == '{';
}

bool readUtefChanges(const UByteArray & text, ChangeList & list, std::vector<ListRemark> & problems,
                     std::vector<ListRemark> & notes)
{
    list.isUtef = true;
    ChangesReader(list, problems, notes).read(std::string(text.constData(), (size_t)text.size()));
    return problems.empty();
}
