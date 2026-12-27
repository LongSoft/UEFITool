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
#include <set>

#include "../buildsession.h"
#include "../types.h"
#include "../utility.h"
#include "json.h"
#include "names.h"
#include "places.h"

static const UINT32 mostLines = 0x10000; // As in a text list
static const UINT32 decimal = 10;
static const UINT32 hex = 16;
static const char* const guidForm = "00000000-0000-0000-0000-000000000000";

// The value of a hex digit as UTEF writes them, or hex for another letter
static UINT32 digitOf(const char letter)
{
    if (letter >= '0' && letter <= '9')
        return (UINT32)(letter - '0');
    if (letter >= 'a' && letter <= 'f')
        return (UINT32)(letter - 'a') + decimal;
    return hex;
}

static bool isDigits(const std::string & text, const bool takesDots)
{
    for (const char letter : text) {
        if (digitOf(letter) == hex && !(takesDots && letter == '.'))
            return false;
    }
    return !text.empty() && text.size() % 2 == 0;
}

static std::string textOf(const UByteArray & bytes)
{
    return std::string(bytes.constData(), (size_t)bytes.size());
}

static UByteArray bytesOf(const std::string & digits)
{
    std::string bytes;
    for (size_t i = 0; i + 1 < digits.size(); i += 2)
        bytes += (char)(digitOf(digits[i]) * hex + digitOf(digits[i + 1]));
    return UByteArray(bytes.data(), (int)bytes.size());
}

static bool readGuid(const std::string & text, EFI_GUID & guid)
{
    const std::string form = guidForm;
    if (text.size() != form.size())
        return false;
    for (size_t i = 0; i < form.size(); i++) {
        const bool isDigit = (text[i] >= '0' && text[i] <= '9') || (text[i] >= 'A' && text[i] <= 'F');
        const bool isDash = text[i] == '-';
        if (isDash != (form[i] == '-') || (!isDash && !isDigit))
            return false;
    }
    return ustringToGuid(uFromUtf8(text), guid);
}

// A number of 32 bits in hex digits, without zeros in front
static bool readHex(const std::string & text, UINT32 & number)
{
    static const size_t shortest = 3; // With 0x
    static const size_t longest = 10;
    if (text.size() < shortest || text.size() > longest || text.compare(0, 2, "0x") != 0)
        return false;
    if (text[2] == '0' && text.size() > shortest)
        return false;
    number = 0;
    for (size_t i = 2; i < text.size(); i++) {
        if (digitOf(text[i]) == hex)
            return false;
        number = number * hex + digitOf(text[i]);
    }
    return true;
}

static bool readPath(const std::string & text, std::vector<UINT32> & rows)
{
    size_t start = 0;
    while (start <= text.size()) {
        const size_t end = std::min(text.find('.', start), text.size());
        const std::string digits = text.substr(start, end - start);
        if (digits.empty() || (digits[0] == '0' && digits.size() > 1))
            return false;
        UINT64 row = 0;
        for (const char letter : digits) {
            row = row * decimal + digitOf(letter);
            if (digitOf(letter) >= decimal || row > UINT32_MAX)
                return false;
        }
        rows.push_back((UINT32)row);
        start = end + 1;
    }
    return true;
}

namespace {

// Takes the fields of an object one by one. Every one has to be taken, or be somebody's own addition
class Fields {
public:
    Fields(const JsonValue & object, std::string & firstProblem) : object(object), problem(firstProblem) { }

    bool has(const char* name) const { return object.field(name) != NULL; }
    // NULL if the field isn't there, which is a problem too if it is needed, or is of another kind
    const JsonValue* take(const char* name, const UINT8 kind, const bool isNeeded = true);
    std::string text(const char* name);
    UINT64 number(const char* name);
    void refuse(const std::string & why);
    void refuseForm(const char* name) { refuse("The field \"" + std::string(name) + "\" has a wrong value"); }
    void refuseRest();
    bool isRight() const { return problem.empty(); }

private:
    const JsonValue & object;
    std::string & problem; // The first one of a line
    std::set<std::string> taken;
};

// Reads one line after the other
class ChangesReader {
public:
    ChangesReader(ChangeList & list, std::vector<ListRemark> & problems)
        : list(list),
          problems(problems),
          number(0),
          isEnded(false)
    { }
    void read(const std::string & text);

private:
    ChangeList & list;
    std::vector<ListRemark> & problems;
    UINT32 number;
    bool isEnded;
    std::string problem; // Of the line that is read

    void addProblem(const UINT32 line, const std::string & text);
    void readLine(const std::string & text);
    void readStart(Fields & fields);
    void readImage(const JsonValue & value);
    void readEnd(Fields & fields);
    void readChange(Fields & fields);
    void readKind(Fields & fields, const std::string & what, ChangeLine & line);
    void readData(Fields & fields, ChangeLine & line);
    void readPatches(const JsonValue & patches, ChangeLine & line);
    void readItem(const JsonValue & value, ItemSpec & item);
    void readPointer(Fields & fields, ItemSpec & item);
    void readWhich(const JsonValue & which, ItemSpec & item);
};

} // namespace

const JsonValue* Fields::take(const char* name, const UINT8 kind, const bool isNeeded)
{
    const JsonValue* const value = object.field(name);
    taken.insert(name);
    if (!value) {
        if (isNeeded)
            refuse("The field \"" + std::string(name) + "\" is missing");
        return NULL;
    }
    const bool isEmpty =
        (kind == JsonKinds::Text && value->text.empty()) || (kind == JsonKinds::List && value->items.empty());
    if (value->kind == kind && !isEmpty)
        return value;
    refuseForm(name);
    return NULL;
}

std::string Fields::text(const char* name)
{
    const JsonValue* const value = take(name, JsonKinds::Text);
    return value ? value->text : std::string();
}

UINT64 Fields::number(const char* name)
{
    const JsonValue* const value = take(name, JsonKinds::Number);
    return value ? value->number : 0;
}

void Fields::refuse(const std::string & why)
{
    if (problem.empty())
        problem = why;
}

void Fields::refuseRest()
{
    for (const std::string & name : object.names) {
        if (taken.count(name) == 0 && name.compare(0, 2, "x-") != 0)
            refuse("Nothing is known about the field \"" + name + "\", which could be a condition");
    }
}

void ChangesReader::addProblem(const UINT32 line, const std::string & text)
{
    const ListRemark remark = { line, uFromUtf8(text), std::vector<UModelIndex>() };
    problems.push_back(remark);
}

// The image that the list is for, by its hash
void ChangesReader::readImage(const JsonValue & value)
{
    static const size_t hashDigits = 64;
    Fields fields(value, problem);
    const std::string hash = fields.text("sha256");
    if (hash.size() != hashDigits || !isDigits(hash, false))
        fields.refuseForm("sha256");
    (void)fields.take("size", JsonKinds::Number, false);
    fields.refuseRest();
    if (!fields.isRight())
        return;
    list.imageHash = bytesOf(hash);
    list.imageLine = number;
}

void ChangesReader::readStart(Fields & fields)
{
    if (fields.text("format") != "utef")
        fields.refuse("The format of the list isn't \"utef\"");
    if (fields.number("version") != 1)
        fields.refuse("The list has a version of the format that isn't known");
    if (fields.text("content") != "changes")
        fields.refuse("The file has no changes in it, but something else");
    (void)fields.take("program", JsonKinds::Text, false);
    (void)fields.take("program_version", JsonKinds::Text, false);
    const JsonValue* const image = fields.take("image", JsonKinds::Object, false);
    if (image)
        readImage(*image);
}

void ChangesReader::readEnd(Fields & fields)
{
    isEnded = true;
    (void)fields.take("exit_code", JsonKinds::Number, false);
    const JsonValue* const exit = fields.take("exit", JsonKinds::Text, false);
    if (exit && exit->text != "done")
        fields.refuse("The program that wrote the list ended with \"" + exit->text + "\"");
}

void ChangesReader::readKind(Fields & fields, const std::string & what, ChangeLine & line)
{
    if (what == "replace") {
        line.kind = ChangeKinds::Replace;
        const JsonValue* const part = fields.take("part", JsonKinds::Text, false);
        if (part && part->text != "body")
            fields.refuseForm("part");
        if (part)
            line.kind = ChangeKinds::ReplaceBody;
    }
    else if (what == "insert") {
        const std::string place = fields.text("place");
        if (place == "before")
            line.kind = ChangeKinds::InsertBefore;
        else if (place == "after")
            line.kind = ChangeKinds::InsertBehind;
        else if (place == "into")
            line.kind = ChangeKinds::InsertInto;
        else
            fields.refuseForm("place");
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
        if (!canNameFile(name))
            fields.refuseForm("file");
        line.file = uFromUtf8(name);
        return;
    }
    const std::string digits = fields.text("bytes");
    if (!isDigits(digits, false))
        fields.refuseForm("bytes");
    line.bytes = bytesOf(digits);
}

void ChangesReader::readPatches(const JsonValue & patches, ChangeLine & line)
{
    for (const JsonValue & value : patches.items) {
        Fields fields(value, problem);
        if (value.kind != JsonKinds::Object) {
            fields.refuseForm("patches");
            return;
        }
        BytePatch patch = { };
        patch.isPattern = fields.has("find");
        const std::string write = fields.text("write");
        std::string find;
        UINT64 offset = 0;
        if (patch.isPattern)
            find = fields.text("find");
        else
            offset = fields.number("at");
        if (!isDigits(write, true))
            fields.refuseForm("write");
        if (patch.isPattern && !isDigits(find, true))
            fields.refuseForm("find");
        if (offset > UINT32_MAX)
            fields.refuseForm("at");
        fields.refuseRest();
        patch.offset = (UINT32)offset;
        patch.find = uFromUtf8(find);
        patch.replace = uFromUtf8(write);
        line.patches.push_back(patch);
    }
}

void ChangesReader::readWhich(const JsonValue & which, ItemSpec & item)
{
    item.isAll = which.kind == JsonKinds::Text && which.text == "all";
    if (item.isAll)
        return;
    Fields fields(which, problem);
    if (which.kind != JsonKinds::Object) {
        fields.refuseForm("which");
        return;
    }
    const UINT64 chosen = fields.number("number");
    const UINT64 count = fields.number("of");
    if (chosen == 0 || chosen > count || count > UINT32_MAX)
        fields.refuseForm("which");
    fields.refuseRest();
    item.which = (UINT32)chosen;
    item.count = (UINT32)count;
}

// An item by its place, type and GUID. The path beside them is only a hint
void ChangesReader::readPointer(Fields & fields, ItemSpec & item)
{
    item.kind = ItemSpecKinds::Place;
    const JsonValue* const place = fields.take("place", JsonKinds::List);
    for (size_t i = 0; place && i < place->items.size(); i++) {
        Fields range(place->items[i], problem);
        if (place->items[i].kind != JsonKinds::Object) {
            fields.refuseForm("place");
            return;
        }
        const PlaceRange found = { range.number("at"), range.number("size") };
        if (found.at > UINT32_MAX || found.size > UINT32_MAX) // No image is that large
            range.refuseForm("place");
        range.refuseRest();
        item.pointer.place.push_back(found);
    }
    const std::string type = fields.text("type");
    item.pointer.type = utefTypeOfName(type);
    if (item.pointer.type == 0)
        fields.refuseForm("type");
    item.pointer.hasGuid = fields.has("guid");
    if (item.pointer.hasGuid && !readGuid(fields.text("guid"), item.pointer.guid))
        fields.refuseForm("guid");
    if (fields.has("path") && !readPath(fields.text("path"), item.rows))
        fields.refuseForm("path");
}

void ChangesReader::readItem(const JsonValue & value, ItemSpec & item)
{
    Fields fields(value, problem);
    if (fields.has("place") || fields.has("type")) {
        readPointer(fields, item);
        fields.refuseRest();
        return;
    }
    if (fields.has("path")) {
        item.kind = ItemSpecKinds::Path;
        if (!readPath(fields.text("path"), item.rows))
            fields.refuseForm("path");
        fields.refuseRest();
        return;
    }
    if (fields.has("volume")) {
        item.kind = ItemSpecKinds::Volume;
        if (!readGuid(fields.text("volume"), item.guid))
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
        if (!readHex(fields.text("microcode"), item.number))
            fields.refuseForm("microcode");
    }
    else {
        item.kind = ItemSpecKinds::File;
        if (!readGuid(fields.text("guid"), item.guid))
            fields.refuseForm("guid");
        if (fields.has("section")) {
            item.kind = ItemSpecKinds::Section;
            const UINT64 type = fields.number("section");
            if (type > UINT8_MAX)
                fields.refuseForm("section");
            item.sectionType = (UINT8)type;
        }
    }
    const JsonValue* const which = value.field("which");
    if (which) {
        readWhich(*which, item);
        (void)fields.take("which", which->kind);
    }
    fields.refuseRest();
}

// Whether an item can be a section. What a path leads to is seen only in the image
static bool canBePatched(const ItemSpec & item)
{
    if (item.kind == ItemSpecKinds::Place)
        return item.pointer.type == Types::Section;
    return item.kind == ItemSpecKinds::Section || item.kind == ItemSpecKinds::Path;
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
        const JsonValue* const patches = fields.take("patches", JsonKinds::List);
        if (patches)
            readPatches(*patches, line);
        if (!canBePatched(line.item))
            fields.refuse("Only the bytes of a section can be patched");
    }
    else if (what == "replace" || what == "insert")
        readData(fields, line);
    const bool isPlace = line.item.kind == ItemSpecKinds::Place || line.item.kind == ItemSpecKinds::Path;
    if (isPlace && list.imageHash.isEmpty())
        fields.refuse("An item can be named by its place only in a list that names its image");
    list.lines.push_back(line);
}

void ChangesReader::readLine(const std::string & text)
{
    JsonValue value;
    if (!readJson(text, value, problem))
        return;
    Fields fields(value, problem);
    if (value.kind != JsonKinds::Object) {
        fields.refuse("The line is no JSON object");
        return;
    }
    const std::string kind = fields.text("kind");
    if ((kind == "start") != (number == 1))
        fields.refuse("A list has to begin with one line of the kind \"start\"");
    else if (isEnded)
        fields.refuse("There is something behind the end of the list");
    else if (kind == "start")
        readStart(fields);
    else if (kind == "change")
        readChange(fields);
    else if (kind == "end")
        readEnd(fields);
    else
        fields.refuse("A list can't have a line of the kind \"" + kind + "\"");
    fields.refuseRest();
}

void ChangesReader::read(const std::string & text)
{
    size_t start = 0;
    while (start < text.size()) {
        const size_t end = text.find('\n', start);
        number++;
        if (end == std::string::npos) {
            addProblem(number, "The line is cut off");
            return;
        }
        if (number > mostLines) {
            addProblem(number, "The list has more than 65536 lines, and the rest isn't read");
            return;
        }
        problem.clear();
        readLine(text.substr(start, end - start));
        if (!problem.empty())
            addProblem(number, problem);
        if (!problem.empty() && number == 1) // Everything behind it means what the first line says
            return;
        start = end + 1;
    }
    if (!isEnded)
        addProblem(number, "The list has no end, so a part of it can be missing");
}

bool isUtefStream(const UByteArray & text)
{
    return !text.isEmpty() && text.at(0) == '{';
}

bool readUtefChanges(const UByteArray & text, ChangeList & list, std::vector<ListRemark> & problems)
{
    ChangesReader(list, problems).read(textOf(text));
    return problems.empty();
}
