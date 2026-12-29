/* dell_component_list.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Dell's list of the firmware components of the machine, with their versions.
 */

#include "dell_component_list.h"

#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"

extern const UByteArray DELL_COMPONENT_LIST_FILE_GUID // F9538723-8852-4A1A-BB8D-439947891214
    ("\x23\x87\x53\xF9\x52\x88\x1A\x4A\xBB\x8D\x43\x99\x47\x89\x12\x14", 16);

namespace {

struct Component {
    UINT32 offset;
    UINT32 size;
    DELL_COMPONENT_HEADER header;
};

// Reads the records up to the end of the data, and fails unless they fill it exactly
bool readComponents(const UByteArray & data, std::vector<Component> & components)
{
    const ByteReader reader(data);
    const UINT32 headerSize = (UINT32)sizeof(DELL_COMPONENT_HEADER);
    UINT32 offset = 0;
    while (offset < (UINT32)data.size()) {
        Component component;
        component.offset = offset;
        if (!reader.read(offset, component.header) || component.header.FirstField != DELL_COMPONENT_FIRST_FIELD)
            return false;
        const UINT64 nameSize = ((UINT64)component.header.NameLength + 1) * sizeof(CHAR16);
        if (!reader.fits(offset + headerSize, nameSize))
            return false;
        LE_UINT16 end = { };
        if (!reader.read((UINT32)(offset + headerSize + nameSize - sizeof(end)), end) || end != 0)
            return false;
        component.size = (UINT32)(headerSize + nameSize);
        components.push_back(component);
        offset += component.size;
    }
    return !components.empty();
}

// The parts as their kinds say they are written, joined by dots. Empty when a part is of another kind
UString versionText(const DELL_COMPONENT_HEADER & header)
{
    static const char digits[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    std::string text;
    for (UINT32 i = 0; i < DELL_COMPONENT_VERSION_PARTS; i++) {
        const UINT16 value = header.Version[i];
        const char kind = header.VersionKinds[i];
        if (kind == DELL_COMPONENT_UNUSED_PART)
            continue;
        const bool isLetter = kind == DELL_COMPONENT_LETTER_PART && value < DELL_COMPONENT_LETTER_BASE;
        if (kind != DELL_COMPONENT_NUMBER_PART && !isLetter)
            return UString();
        if (!text.empty())
            text += '.';
        if (isLetter)
            text += digits[value];
        else
            text += std::to_string(value);
    }
    return UString(text.c_str());
}

// The size of the name in bytes, without the spaces at its end, which aren't shown
UINT32 shownNameSize(const UByteArray & data, const UINT32 offset, const UINT32 length)
{
    UINT32 size = length * (UINT32)sizeof(CHAR16);
    while (size > 0) {
        const bool isSpace = data.at(offset + size - 2) == ' ' && data.at(offset + size - 1) == 0;
        if (!isSpace)
            break;
        size -= (UINT32)sizeof(CHAR16);
    }
    return size;
}

UString versionNumbers(const DELL_COMPONENT_HEADER & header)
{
    const UINT16 major = header.Version[0];
    const UINT16 minor = header.Version[1];
    const UINT16 third = header.Version[2];
    const UINT16 fourth = header.Version[3];
    return usprintf("%u.%u.%u.%u", major, minor, third, fourth);
}

}

USTATUS parseDellComponentList(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const UByteArray data = model->body(index);
    std::vector<Component> components;
    if (!readComponents(data, components))
        return U_INVALID_STORE;

    const UINT32 headerSize = (UINT32)sizeof(DELL_COMPONENT_HEADER);
    const UINT32 sectionHeaderSize = model->headerSize(index);
    if (!context.hasRoomForItems(components.size(), index))
        return U_SUCCESS;
    for (const Component & component : components) {
        const UINT32 nameOffset = component.offset + headerSize;
        const UINT32 nameSize = shownNameSize(data, nameOffset, component.header.NameLength);
        const UString name = uFromUcs2(data.constData() + nameOffset, nameSize);
        const EFI_GUID guid = component.header.Guid;
        // The kinds of the parts are a guide to how Dell writes the version; the numbers are what is stored
        const UString written = versionText(component.header);
        UString version = versionNumbers(component.header);
        if (!written.isEmpty())
            version = written + UString(" (") + version + UString(")");
        ItemInfo info;
        info.text("Name", name);
        info.text("GUID", guidToUString(guid, false));
        info.text("Version", version);
        model->addItem(sectionHeaderSize + component.offset, Types::DellComponent, 0, UString("Dell component"),
                       name, info.lines(), data.mid(component.offset, headerSize),
                       data.mid(nameOffset, component.size - headerSize), UByteArray(), index);
    }
    return U_SUCCESS;
}
