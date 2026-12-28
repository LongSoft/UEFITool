/* changelist.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "changelist.h"

#include <cstring>
#include <string>

#include "buildsession.h"
#include "utef/changes.h"
#include "utef/names.h"
#include "utility.h"

static const char* const BYTE_ORDER_MARK = "\xEF\xBB\xBF";
static const size_t LONGEST_LINE = 0x10000;
static const UINT32 MOST_LINES = 0x10000;
static const size_t HASH_SIZE = 32; // Of SHA-256
static const size_t GUID_LENGTH = 36;
static const size_t HEX_DIGITS_32 = 8;
static const size_t HEX_DIGITS_8 = 2;
static const UINT32 DECIMAL = 10;
static const UINT32 HEX = 16;
static const size_t PATCH_PARTS = 3;        // What it is, what it looks for or where it is, and what it writes
static const size_t FEWEST_PATCH_WORDS = 3; // The file, the type of its section, and a patch

// Where a word begins and ends in its line
struct Word {
    size_t start;
    size_t end;
};

static bool isSpace(const char letter)
{
    return letter == ' ' || letter == '\t';
}

// The value of a hex digit, or HEX for another letter
static UINT32 digitOf(const char letter)
{
    if (letter >= '0' && letter <= '9')
        return (UINT32)(letter - '0');
    if (letter >= 'A' && letter <= 'F')
        return (UINT32)(letter - 'A') + DECIMAL;
    if (letter >= 'a' && letter <= 'f')
        return (UINT32)(letter - 'a') + DECIMAL;
    return HEX;
}

// A whole word as a number of a base up to 16 that fits into 32 bits
static bool readNumber(const std::string & word, const UINT32 base, UINT32 & number)
{
    UINT64 value = 0;
    for (size_t i = 0; i < word.size(); i++) {
        const UINT32 digit = digitOf(word[i]);
        value = value * base + digit;
        if (digit >= base || value > UINT32_MAX)
            return false;
    }
    number = (UINT32)value;
    return !word.empty();
}

// An address or CPU ID, which may have the "h" that all programs here show behind one
static bool readHexNumber(const std::string & word, UINT64 & number)
{
    UINT32 found = 0;
    std::string digits = word;
    if (digits.size() > 1 && digits[digits.size() - 1] == 'h')
        digits.erase(digits.size() - 1);
    const bool isRead = digits.size() <= HEX_DIGITS_32 && readNumber(digits, HEX, found);
    number = found;
    return isRead;
}

static bool readGuid(const std::string & word, EFI_GUID & guid)
{
    static const std::string form = "00000000-0000-0000-0000-000000000000";
    if (word.size() != GUID_LENGTH)
        return false;
    for (size_t i = 0; i < word.size(); i++) {
        const bool fits = form[i] == '-' ? word[i] == '-' : digitOf(word[i]) < HEX;
        if (!fits)
            return false;
    }
    return ustringToGuid(uFromUtf8(word), guid);
}

bool beginsChange(const std::string & word)
{
    EFI_GUID guid = { };
    if (readGuid(word, guid))
        return true;
    return word == "replace" || word == "insert" || word == "remove" || word == "keep";
}

static bool readSectionType(const std::string & word, UINT8 & type)
{
    UINT32 number = 0;
    if (word.size() > HEX_DIGITS_8 || !readNumber(word, HEX, number))
        return false;
    type = (UINT8)number;
    return true;
}

// "2/3" is the second one of three
static bool readChoice(const std::string & word, ItemSpec & item)
{
    const size_t slash = word.find('/');
    if (slash == std::string::npos)
        return false;
    UINT32 which = 0;
    UINT32 count = 0;
    if (!readNumber(word.substr(0, slash), DECIMAL, which) || !readNumber(word.substr(slash + 1), DECIMAL, count))
        return false;
    item.which = which;
    item.count = count;
    return which >= 1 && which <= count;
}

// Whether a word can only be meant as a choice, even if it is none that can be done, such as 3/2
static bool looksLikeChoice(const std::string & word)
{
    static const char digits[] = "0123456789";
    const bool hasBoth = word.find('/') != std::string::npos && word.find_first_of(digits) != std::string::npos;
    return word == "all" || (hasBoth && word.find_first_not_of(std::string(digits) + "/") == std::string::npos);
}

static bool readRows(const std::string & word, std::vector<UINT32> & rows)
{
    size_t start = 0;
    while (start <= word.size()) {
        const size_t end = std::min(word.find('.', start), word.size());
        UINT32 row = 0;
        if (!readNumber(word.substr(start, end - start), DECIMAL, row))
            return false;
        rows.push_back(row);
        start = end + 1;
    }
    return true;
}

// Whether a text is bytes in hex digits, with dots for some of them
static bool isBytePattern(const std::string & text)
{
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] != '.' && digitOf(text[i]) >= HEX)
            return false;
    }
    return !text.empty() && text.size() % 2 == 0;
}

// Whether a line has no control characters but tabs
static bool isText(const std::string & line)
{
    for (size_t i = 0; i < line.size(); i++) {
        if ((UINT8)line[i] < ' ' && line[i] != '\t')
            return false;
    }
    return true;
}

namespace {

// Reads one line, word by word
class LineReader {
public:
    LineReader(const std::string & lineText, const UINT32 lineNumber, ChangeList & changeList,
               std::vector<ListRemark> & problemRemarks, std::vector<ListRemark> & noteRemarks);
    void read();

private:
    const std::string & text;
    const UINT32 number;
    ChangeList & list;
    std::vector<ListRemark> & problems;
    std::vector<ListRemark> & notes;
    std::vector<Word> words;
    size_t next;

    size_t wordsLeft() const { return words.size() - next; }
    std::string word(const size_t index) const;
    bool take(const char* const expected, const size_t behind);
    void addProblem(const std::string & what);
    void addNote(const std::string & what);
    void readImage();
    void readPatches();
    bool readPatch(const std::string & patchText, BytePatch & patch);
    void readChange();
    bool readKind(UINT8 & kind);
    bool readItem(ItemSpec & item, const size_t behind);
    bool readGuidItem(ItemSpec & item, const size_t behind);
    bool readFile(UString & file);
};

} // namespace

LineReader::LineReader(const std::string & lineText, const UINT32 lineNumber, ChangeList & changeList,
                       std::vector<ListRemark> & problemRemarks, std::vector<ListRemark> & noteRemarks)
    : text(lineText),
      number(lineNumber),
      list(changeList),
      problems(problemRemarks),
      notes(noteRemarks),
      next(0)
{
    size_t start = 0;
    while (start < text.size()) {
        if (isSpace(text[start])) {
            start++;
            continue;
        }
        size_t end = start;
        while (end < text.size() && !isSpace(text[end]))
            end++;
        const Word found = { start, end };
        words.push_back(found);
        start = end;
    }
}

// The word at an index, empty behind the last one
std::string LineReader::word(const size_t index) const
{
    if (index >= words.size())
        return std::string();
    return text.substr(words[index].start, words[index].end - words[index].start);
}

// Takes the next word if it is this one, and as many words follow it as there have to be
bool LineReader::take(const char* const expected, const size_t behind)
{
    if (wordsLeft() <= behind || word(next) != expected)
        return false;
    next++;
    return true;
}

void LineReader::addProblem(const std::string & what)
{
    const ListRemark remark = { number, uFromUtf8(what), std::vector<UModelIndex>() };
    problems.push_back(remark);
}

void LineReader::addNote(const std::string & what)
{
    const ListRemark remark = { number, uFromUtf8(what), std::vector<UModelIndex>() };
    notes.push_back(remark);
}

void LineReader::readImage()
{
    const std::string digits = word(1);
    if (words.size() != 2
        || digits.size() != 2 * HASH_SIZE
        || digits.find('.') != std::string::npos
        || !isBytePattern(digits)) {
        addProblem("The image has to be named by its SHA-256, which is 64 hex digits");
        return;
    }
    if (!list.imageHash.isEmpty()) {
        addProblem("The image is named a second time");
        return;
    }
    std::string hash;
    for (size_t i = 0; i < digits.size(); i += 2)
        hash += (char)(digitOf(digits[i]) * HEX + digitOf(digits[i + 1]));
    list.imageHash = UByteArray(hash.data(), (int)hash.size());
    list.imageLine = number;
}

bool LineReader::readPatch(const std::string & patchText, BytePatch & patch)
{
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= patchText.size()) {
        const size_t end = std::min(patchText.find(':', start), patchText.size());
        parts.push_back(patchText.substr(start, end - start));
        start = end + 1;
    }
    if (parts.size() != PATCH_PARTS) {
        addProblem("The patch " + patchText + " doesn't have three parts with colons between them");
        return false;
    }
    patch.isPattern = parts[0] == "P";
    patch.offset = 0;
    if (patch.isPattern && !isBytePattern(parts[1])) {
        addProblem("The patch " + patchText + " looks for something that isn't whole bytes in hex digits");
        return false;
    }
    UINT32 offset = 0;
    if (!patch.isPattern && (parts[1].size() > HEX_DIGITS_32 || !readNumber(parts[1], HEX, offset))) {
        addProblem("The patch " + patchText + " has an offset that isn't a hex number of 32 bits");
        return false;
    }
    patch.offset = offset;
    if (!isBytePattern(parts[2])) {
        addProblem("The patch " + patchText + " writes something that isn't whole bytes in hex digits");
        return false;
    }
    if (patch.isPattern)
        patch.find = uFromUtf8(parts[1]);
    patch.replace = uFromUtf8(parts[2]);
    return true;
}

// Lines of the older patch files, whose reader skipped what it didn't know. A choice isn't skipped, or the patches
// would change more sections than the line says
void LineReader::readPatches()
{
    if (words.size() < FEWEST_PATCH_WORDS) {
        addNote("The line is skipped, as it has no patch");
        return;
    }
    ChangeLine line;
    line.line = number;
    line.item.kind = ItemSpecKinds::Section;
    (void)readGuid(word(0), line.item.guid);
    if (!readSectionType(word(1), line.item.sectionType)) {
        addProblem(word(1) + " isn't the type of a section, which is a hex number of two digits");
        return;
    }
    next = 2;
    line.item.isAll = take("all", 0);
    if (!line.item.isAll && readChoice(word(next), line.item))
        next++;
    if (wordsLeft() == 0)
        addNote("The line is skipped, as it has no patch");
    for (size_t i = next; i < words.size(); i++) {
        const std::string patchText = word(i);
        const std::string begin = patchText.substr(0, 2);
        if (looksLikeChoice(patchText)) {
            addProblem(patchText
                       + " doesn't say which sections to patch. That stands once behind their type, such as "
                         "2/3 for the second one of three, or \"all\"");
            return;
        }
        if (begin != "P:" && begin != "O:") {
            addNote(patchText + " is skipped, as patches begin with P: or O:");
            continue;
        }
        BytePatch patch;
        if (!readPatch(patchText, patch))
            return;
        line.patches.push_back(patch);
    }
    if (!line.patches.empty())
        list.lines.push_back(line);
}

bool LineReader::readKind(UINT8 & kind)
{
    if (take("replace", 0))
        kind = ChangeKinds::Replace;
    else if (take("remove", 0))
        kind = ChangeKinds::Remove;
    else if (take("keep", 0))
        kind = ChangeKinds::Keep;
    else if (take("insert", 0)) {
        if (take("before", 0))
            kind = ChangeKinds::InsertBefore;
        else if (take("after", 0))
            kind = ChangeKinds::InsertBehind;
        else if (take("into", 0))
            kind = ChangeKinds::InsertInto;
        else {
            addProblem("An insertion needs to say whether it goes before, after or into an item");
            return false;
        }
    }
    else {
        addProblem(word(0) + " is neither a change nor the GUID of a file to patch");
        return false;
    }
    return true;
}

// A file by its GUID, or a section in it. Two hex digits are the type of a section, unless they are the last word
// where a file has to follow
bool LineReader::readGuidItem(ItemSpec & item, const size_t behind)
{
    if (!readGuid(word(next), item.guid)) {
        addProblem(word(next) + " is neither a GUID nor a kind of item");
        return false;
    }
    next++;
    item.kind = ItemSpecKinds::File;
    if (take("file", behind) || wordsLeft() <= behind)
        return true;
    if (word(next).size() == HEX_DIGITS_8 && readSectionType(word(next), item.sectionType)) {
        item.kind = ItemSpecKinds::Section;
        next++;
    }
    return true;
}

bool LineReader::readItem(ItemSpec & item, const size_t behind)
{
    if (wordsLeft() == 0) {
        addProblem("The line names no item");
        return false;
    }
    const std::string kind = word(next);
    const std::string name = word(next + 1);
    const char* wrong = NULL;
    if (kind == "volume") {
        item.kind = ItemSpecKinds::Volume;
        if (!readGuid(name, item.guid))
            wrong = "A volume needs its GUID";
    }
    else if (kind == "region") {
        item.kind = ItemSpecKinds::Region;
        item.name = uFromUtf8(name);
        if (name.empty())
            wrong = "A region needs its name";
    }
    else if (kind == "microcode") {
        item.kind = ItemSpecKinds::Microcode;
        if (!readHexNumber(name, item.number))
            wrong = "A microcode update needs its CPU ID in hex digits";
    }
    else if (kind == "at") {
        item.kind = ItemSpecKinds::Address;
        if (!readHexNumber(name, item.number))
            wrong = "An address has to be a hex number of 32 bits";
    }
    else if (kind == "item") {
        item.kind = ItemSpecKinds::Path;
        if (!readRows(name, item.rows))
            wrong = "The path of an item has to be decimal numbers with dots between them";
    }
    if (wrong) {
        addProblem(wrong);
        return false;
    }
    if (item.kind != 0)
        next += 2;
    else if (!readGuidItem(item, behind))
        return false;

    item.isAll = take("all", behind);
    if (item.isAll || wordsLeft() <= behind || word(next).find('/') == std::string::npos)
        return true;
    if (readChoice(word(next), item)) {
        next++;
        return true;
    }
    // With a file behind it, this is the beginning of its path
    item.which = 0;
    item.count = 0;
    return true;
}

// The rest of the line, whatever is in it. Quotes keep the spaces at its ends, and words that mean something else
bool LineReader::readFile(UString & file)
{
    if (wordsLeft() == 0) {
        addProblem("The line names no file");
        return false;
    }
    const size_t start = words[next].start;
    std::string name = text.substr(start, words.back().end - start);
    if (name.size() > 1 && name[0] == '"' && name[name.size() - 1] == '"')
        name = name.substr(1, name.size() - 2);
    if (name.empty()) {
        addProblem("The name of the file is empty");
        return false;
    }
    file = uFromUtf8(name);
    return true;
}

void LineReader::readChange()
{
    ChangeLine line;
    line.line = number;
    if (!readKind(line.kind))
        return;
    const size_t behind = line.kind == ChangeKinds::Remove || line.kind == ChangeKinds::Keep ? 0 : 1;
    if (!readItem(line.item, behind))
        return;
    if (line.kind == ChangeKinds::Replace && take("body", 1))
        line.kind = ChangeKinds::ReplaceBody;
    if (behind > 0 && !readFile(line.file))
        return;
    if (behind == 0 && wordsLeft() > 0) {
        addProblem("Nothing is known about " + word(next) + " at the end of the line");
        return;
    }
    list.lines.push_back(line);
}

void LineReader::read()
{
    if (words.empty() || word(0)[0] == '#')
        return;
    EFI_GUID guid = { };
    if (word(0) == "image")
        readImage();
    else if (readGuid(word(0), guid))
        readPatches();
    else
        readChange();
}

// Rows and addresses are others in another image
static void checkImageIsNamed(const ChangeList & list, std::vector<ListRemark> & problems)
{
    for (size_t i = 0; i < list.lines.size() && list.imageHash.isEmpty(); i++) {
        const UINT8 kind = list.lines[i].item.kind;
        if (kind != ItemSpecKinds::Address && kind != ItemSpecKinds::Path)
            continue;
        const ListRemark remark = { list.lines[i].line,
                                    UString(
                                        "An item can be named by its place only in a list that has a line with "
                                        "\"image\" and the SHA-256 of the image"),
                                    std::vector<UModelIndex>() };
        problems.push_back(remark);
    }
}

bool readChangeList(const UByteArray & text, ChangeList & list, std::vector<ListRemark> & problems,
                    std::vector<ListRemark> & notes)
{
    if (isUtefStream(text))
        return readUtefChanges(text, list, problems, notes);
    const std::string all(text.constData(), (size_t)text.size());
    size_t start = 0;
    if (all.compare(0, strlen(BYTE_ORDER_MARK), BYTE_ORDER_MARK) == 0)
        start = strlen(BYTE_ORDER_MARK);
    for (UINT32 number = 1; start < all.size(); number++) {
        const size_t end = std::min(all.find('\n', start), all.size());
        std::string line = all.substr(start, end - start);
        start = end + 1;
        if (!line.empty() && line[line.size() - 1] == '\r')
            line.erase(line.size() - 1);
        const char* wrong = NULL;
        if (number > MOST_LINES)
            wrong = "The list has more than 65536 lines, and the rest isn't read";
        else if (!isText(line))
            wrong = "This isn't plain text, and the rest isn't read. Save the list as UTF-8";
        if (wrong) {
            const ListRemark remark = { number, UString(wrong), std::vector<UModelIndex>() };
            problems.push_back(remark);
            break;
        }
        if (line.size() > LONGEST_LINE) {
            const ListRemark remark = { number, UString("The line is longer than 65536 bytes"),
                                        std::vector<UModelIndex>() };
            problems.push_back(remark);
            continue;
        }
        LineReader(line, number, list, problems, notes).read();
    }
    checkImageIsNamed(list, problems);
    return problems.empty();
}

static std::string kindText(const UINT8 kind)
{
    switch (kind) {
        case ChangeKinds::Replace:
        case ChangeKinds::ReplaceBody:  return "replace";
        case ChangeKinds::InsertBefore: return "insert before";
        case ChangeKinds::InsertBehind: return "insert after";
        case ChangeKinds::InsertInto:   return "insert into";
        case ChangeKinds::Remove:       return "remove";
    }
    return "keep";
}

std::string patchToText(const BytePatch & patch)
{
    if (patch.isPattern)
        return "P:" + uToUtf8(patch.find) + ":" + uToUtf8(patch.replace);
    return "O:" + uToUtf8(usprintf("%" PRIX64, patch.offset)) + ":" + uToUtf8(patch.replace);
}

// Such as "the section at 94h of the data unpacked at 78h"
static std::string placeToText(const ItemPointer & pointer)
{
    const char* const type = utefTypeName(pointer.type);
    std::string text = "the item";
    if (type)
        text = std::string("the ") + type;
    for (size_t i = pointer.place.size(); i > 0; i--) {
        if (i < pointer.place.size())
            text += " of the data unpacked";
        text += uToUtf8(usprintf(" at %" PRIX64 "h", pointer.place[i - 1].at));
    }
    return text;
}

std::string itemSpecToText(const ItemSpec & item)
{
    const std::string guid = uToUtf8(guidToUString(item.guid, false));
    std::string text;
    switch (item.kind) {
        case ItemSpecKinds::File:      text = guid + " file"; break;
        case ItemSpecKinds::Section:   text = guid + uToUtf8(usprintf(" %02X", item.sectionType)); break;
        case ItemSpecKinds::Volume:    text = "volume " + guid; break;
        case ItemSpecKinds::Region:    text = "region " + uToUtf8(item.name); break;
        case ItemSpecKinds::Microcode: text = uToUtf8(usprintf("microcode %" PRIX64, item.number)); break;
        case ItemSpecKinds::Address:   text = uToUtf8(usprintf("at %" PRIX64, item.number)); break;
        case ItemSpecKinds::Place:     text = placeToText(item.pointer); break;
        case ItemSpecKinds::Path:
            text = "item ";
            for (size_t i = 0; i < item.rows.size(); i++) {
                if (i > 0)
                    text += ".";
                text += uToUtf8(usprintf("%u", item.rows[i]));
            }
    }
    if (item.isAll)
        text += " all";
    else if (item.which > 0)
        text += " " + std::to_string(item.which) + "/" + std::to_string(item.count);
    return text;
}

bool canNameFile(const std::string & name)
{
    return !name.empty() && isText(name);
}

// The name of a file, in quotes if it could be read as something else without them. A name that a line can't hold
// is written as an empty one, which is a problem when the list is read. Without it, a word in front would be the
// name
static std::string fileText(const UString & file)
{
    const std::string name = uToUtf8(file);
    if (!canNameFile(name))
        return "\"\"";
    const size_t space = name.find_first_of(" \t");
    const bool hasQuote = !name.empty() && name[0] == '"';
    if (space == std::string::npos && !hasQuote)
        return name;
    return "\"" + name + "\"";
}

UByteArray writeChangeList(const ChangeList & list)
{
    std::string text;
    if (!list.imageHash.isEmpty())
        text = "image "
            + uToUtf8(hexBytes(std::string(list.imageHash.constData(), (size_t)list.imageHash.size())))
            + "\n";
    for (size_t i = 0; i < list.lines.size(); i++) {
        const ChangeLine & line = list.lines[i];
        if (line.patches.empty()) {
            text += kindText(line.kind) + " " + itemSpecToText(line.item);
            if (line.kind == ChangeKinds::ReplaceBody)
                text += " body";
            if (line.kind != ChangeKinds::Remove && line.kind != ChangeKinds::Keep)
                text += " " + fileText(line.file);
            text += "\n";
            continue;
        }
        text += itemSpecToText(line.item);
        for (size_t k = 0; k < line.patches.size(); k++)
            text += " " + patchToText(line.patches[k]);
        text += "\n";
    }
    return UByteArray(text.data(), (int)text.size());
}

namespace {

// A byte to look for or to write, and which of its bits count
struct MaskedByte {
    UINT8 value;
    UINT8 mask;
};

} // namespace

static std::vector<MaskedByte> maskedBytesOf(const std::string & digits)
{
    std::vector<MaskedByte> bytes;
    for (size_t i = 0; i + 1 < digits.size(); i += 2) {
        MaskedByte byte = { };
        for (size_t k = i; k < i + 2; k++) {
            const bool isAny = digits[k] == '.';
            byte.value = (UINT8)(byte.value << 4);
            byte.mask = (UINT8)(byte.mask << 4);
            if (isAny)
                continue;
            byte.value = (UINT8)(byte.value | digitOf(digits[k]));
            byte.mask = (UINT8)(byte.mask | (HEX - 1));
        }
        bytes.push_back(byte);
    }
    return bytes;
}

static bool isAt(const std::string & data, const size_t place, const std::vector<MaskedByte> & bytes)
{
    for (size_t i = 0; i < bytes.size(); i++) {
        if (((UINT8)data[place + i] & bytes[i].mask) != bytes[i].value)
            return false;
    }
    return true;
}

UINT32 applyPatch(UByteArray & body, const BytePatch & patch, UString & problem)
{
    const std::string replace = uToUtf8(patch.replace);
    const std::string find = uToUtf8(patch.find);
    if (!isBytePattern(replace) || (patch.isPattern && !isBytePattern(find))) {
        problem = UString("isn't whole bytes in hex digits");
        return 0;
    }
    const std::vector<MaskedByte> written = maskedBytesOf(replace);
    const std::vector<MaskedByte> looked = maskedBytesOf(find);
    std::string data(body.constData(), (size_t)body.size());
    std::vector<size_t> places;
    if (!patch.isPattern)
        places.push_back((size_t)std::min(patch.offset, (UINT64)data.size()));
    for (size_t place = 0; patch.isPattern && place + looked.size() <= data.size(); place++) {
        if (isAt(data, place, looked))
            places.push_back(place);
    }
    // The last place is the one closest to the end
    if (places.empty())
        return 0;
    if ((UINT64)places.back() + written.size() > data.size()) {
        problem = usprintf("would write behind the end of the data, which has %Xh bytes", (UINT32)data.size());
        return 0;
    }
    for (size_t i = 0; i < places.size(); i++) {
        for (size_t k = 0; k < written.size(); k++) {
            const UINT8 kept = (UINT8)data[places[i] + k] & (UINT8)~written[k].mask;
            data[places[i] + k] = (char)(kept | written[k].value);
        }
    }
    body = UByteArray(data.data(), (int)data.size());
    return (UINT32)places.size();
}
