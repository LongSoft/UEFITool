/* ami_sign_on.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The sign-on of AMI firmware, the two messages its setup shows at start.
 */

#include "ami_sign_on.h"

#include <cstring>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"

extern const UByteArray AMI_SIGN_ON_SECTION_GUID // 2EBE0275-6458-4AF9-91ED-D3F4EDB100AA
    ("\x75\x02\xBE\x2E\x58\x64\xF9\x4A\x91\xED\xD3\xF4\xED\xB1\x00\xAA", 16);
extern const UByteArray AMI_SIGN_ON_SECTION_GUID2 // FB1B5133-B3B2-4F14-9675-BEF833BB1440
    ("\x33\x51\x1B\xFB\xB2\xB3\x14\x4F\x96\x75\xBE\xF8\x33\xBB\x14\x40", 16);

// Where the message at the offset ends, behind its zero, or 0 if no zero ends it
static UINT32 messageEnd(const UByteArray & data, const UINT32 offset)
{
    const int zero = data.indexOf(UByteArray(1, '\0'), (int)offset);
    if (zero < 0)
        return 0;
    return (UINT32)zero + 1;
}

// The message from the offset up to the end, without its zero. A vendor can leave either message empty
static UString messageText(const UByteArray & data, const UINT32 offset, const UINT32 end)
{
    const UString text = paddedString(data.constData() + offset, end - offset);
    if (text.isEmpty())
        return UString("empty");
    return text;
}

// Finds what follows the messages about the logo. Returns false if there is something else, or nothing
static bool findLogo(const UByteArray & data, const UINT32 messagesEnd, UINT32 & offset, AMI_SIGN_ON_LOGO & logo)
{
    const ByteReader reader(data);
    offset = messagesEnd;
    UINT8 byte = 0;
    while (reader.read(offset, byte) && byte == 0)
        offset++;
    return reader.read(offset, logo)
        && std::memcmp(logo.Signature, AMI_SIGN_ON_LOGO_SIGNATURE, sizeof(logo.Signature)) == 0
        && logo.Version == AMI_SIGN_ON_LOGO_VERSION;
}

static void addLogoLines(const AMI_SIGN_ON_LOGO & logo, ItemInfo & info)
{
    const std::vector<ItemInfo::BitName> formats = { { AMI_SIGN_ON_LOGO_BMP, "BMP" },
                                                     { AMI_SIGN_ON_LOGO_JPEG, "JPEG" },
                                                     { AMI_SIGN_ON_LOGO_GIF, "GIF" },
                                                     { AMI_SIGN_ON_LOGO_PCX, "PCX" },
                                                     { AMI_SIGN_ON_LOGO_PNG, "PNG" } };
    info.bitsByMask("Logo formats", logo.Formats, formats, 8);
    if (logo.Width == 0 && logo.Height == 0)
        info.text("Largest logo", UString("not set"));
    else
        info.text("Largest logo", usprintf("%ux%u", logo.Width, logo.Height));
}

USTATUS parseAmiSignOn(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const UByteArray data = model->body(index);
    AMI_SIGN_ON_HEADER header;
    if (!ByteReader(data).read(0, header))
        return U_INVALID_STORE;
    const bool isSignOn = std::memcmp(header.Signature, AMI_SIGN_ON_SIGNATURE, sizeof(header.Signature)) == 0;
    if (!isSignOn || header.Version != AMI_SIGN_ON_VERSION)
        return U_INVALID_STORE;
    const UINT32 headerSize = (UINT32)sizeof(header);
    const UINT32 secondStart = messageEnd(data, headerSize);
    if (secondStart == 0)
        return U_INVALID_STORE;
    const UINT32 messagesEnd = messageEnd(data, secondStart);
    if (messagesEnd == 0)
        return U_INVALID_STORE;

    // The setup puts its own version and year where the first message has placeholders
    ItemInfo info;
    info.number("Version", header.Version);
    info.text("First message", messageText(data, headerSize, secondStart));
    info.text("Second message", messageText(data, secondStart, messagesEnd));
    AMI_SIGN_ON_LOGO logo;
    UINT32 end = messagesEnd;
    UINT32 logoOffset = 0;
    if (findLogo(data, messagesEnd, logoOffset, logo)) {
        addLogoLines(logo, info);
        end = logoOffset + (UINT32)sizeof(logo);
    }
    const UINT32 offset = model->headerSize(index);
    model->addItem(offset, Types::AmiSignOn, 0, UString("AMI sign-on"), UString(), info.lines(),
                   data.left(headerSize), data.mid(headerSize, messagesEnd - headerSize),
                   data.mid(messagesEnd, end - messagesEnd), index);
    // What follows moves with the sign-on: a padding of the raw area would fix the section, which can be in
    // compressed data
    if ((UINT32)data.size() > end) {
        const UByteArray rest = data.mid(end);
        model->addItem(offset + end, Types::Padding, getPaddingType(rest), UString("Padding"), UString(),
                       UString(), UByteArray(), rest, UByteArray(), index);
    }
    return U_SUCCESS;
}
