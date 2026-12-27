/* changeswriter.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "changes.h"

#include "../buildoutcome.h"
#include "../buildsession.h"
#include "../listresolver.h"
#include "../types.h"
#include "../utility.h"
#include "names.h"
#include "places.h"
#include "treewriter.h"

static std::string textOf(const UByteArray & bytes)
{
    return std::string(bytes.constData(), (size_t)bytes.size());
}

static std::string inSmallLetters(const UString & text)
{
    std::string letters = uToUtf8(text);
    for (char & letter : letters) {
        if (letter >= 'A' && letter <= 'Z')
            letter = (char)(letter - 'A' + 'a');
    }
    return letters;
}

static std::vector<JsonObject> patchesOf(const ChangeLine & line)
{
    std::vector<JsonObject> patches;
    for (const BytePatch & patch : line.patches) {
        JsonObject object;
        if (patch.isPattern)
            object.text("find", inSmallLetters(patch.find));
        else
            object.number("at", patch.offset);
        patches.push_back(object.text("write", inSmallLetters(patch.replace)));
    }
    return patches;
}

static std::string regionName(const UString & name)
{
    for (int subtype = 0; subtype <= UINT8_MAX; subtype++) {
        if (inSmallLetters(regionTypeToUString((UINT8)subtype)) == inSmallLetters(name))
            return utefSubtypeName(Types::Region, (UINT8)subtype);
    }
    return "unknown";
}

// An item by what it holds, which can be there several times
static JsonObject itemByContents(const ItemSpec & item)
{
    const std::string guid = uToUtf8(guidToUString(item.guid, false));
    JsonObject object;
    if (item.kind == ItemSpecKinds::Volume)
        object.text("volume", guid);
    else if (item.kind == ItemSpecKinds::Region)
        object.text("region", regionName(item.name));
    else if (item.kind == ItemSpecKinds::Microcode)
        object.text("microcode", utefHex(item.number));
    else
        object.text("guid", guid);
    if (item.kind == ItemSpecKinds::Section)
        object.number("section", item.sectionType);
    if (item.isAll)
        object.text("which", "all");
    if (item.which > 0) {
        JsonObject which;
        object.object("which", which.number("number", item.which).number("of", item.count));
    }
    return object;
}

static JsonObject changeOf(const ChangeLine & line, const JsonObject & item)
{
    JsonObject object;
    object.text("kind", "change");
    const char* place = NULL;
    switch (line.kind) {
        case ChangeKinds::Replace:
        case ChangeKinds::ReplaceBody:  object.text("do", "replace"); break;
        case ChangeKinds::InsertBefore: place = "before"; break;
        case ChangeKinds::InsertBehind: place = "after"; break;
        case ChangeKinds::InsertInto:   place = "into"; break;
        case ChangeKinds::Remove:       object.text("do", "remove"); break;
        case ChangeKinds::Keep:         object.text("do", "keep"); break;
        default:                        object.text("do", "patch");
    }
    if (place)
        object.text("do", "insert").text("place", place);
    object.object("item", item);
    if (line.kind == ChangeKinds::ReplaceBody)
        object.text("part", "body");
    object.text("file", uToUtf8(line.file)).text("bytes", uToUtf8(hexBytes(textOf(line.bytes))));
    return object.list("patches", patchesOf(line));
}

static bool isByPlace(const ItemSpec & item)
{
    return item.kind == ItemSpecKinds::Address
        || item.kind == ItemSpecKinds::Path
        || item.kind == ItemSpecKinds::Place;
}

// The items that a line with a place means. If it means none, it stays a line that no reader takes
static std::vector<JsonObject> itemsByPlace(const TreeModel & model, const ItemSpec & item)
{
    const std::vector<UModelIndex> matches = matchesOf(model, item);
    std::vector<JsonObject> items;
    for (size_t i = 0; i < matches.size(); i++) {
        if (item.which == 0 || item.which == i + 1)
            items.push_back(utefPointer(pointerTo(model, matches[i]), uToUtf8(pathOf(matches[i]))));
    }
    if (items.empty())
        items.push_back(JsonObject());
    return items;
}

UByteArray writeUtefChanges(const ParsedImage & image, const ChangeList & list, const std::string & program,
                            const std::string & version)
{
    bool needsImage = !list.imageHash.isEmpty();
    for (const ChangeLine & line : list.lines)
        needsImage = needsImage || isByPlace(line.item);
    JsonObject start = utefStart("changes", program, version);
    if (needsImage)
        start.object("image", utefFile(image.bytes));
    std::string text = start.str() + "\n";
    for (const ChangeLine & line : list.lines) {
        std::vector<JsonObject> items(1, itemByContents(line.item));
        if (isByPlace(line.item))
            items = itemsByPlace(image.model, line.item);
        for (const JsonObject & item : items)
            text += changeOf(line, item).str() + "\n";
    }
    JsonObject end;
    text += end.text("kind", "end").str() + "\n";
    return UByteArray(text.data(), (int)text.size());
}
