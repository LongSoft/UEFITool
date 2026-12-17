/* messages.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The messages about an image, which the parsers and the builder keep for their caller.
 */

#ifndef MESSAGES_H
#define MESSAGES_H

#include <vector>

#include "basetypes.h"
#include "treemodel.h"
#include "ustring.h"

namespace MessageLevels {
enum MessageLevel {
    Info,    // A fact about the image, nothing is wrong
    Warning, // Something unusual, or something the parser doesn't know or can't check
    Error,   // Data that contradicts itself or its format
};
}

// Every format has a block of message numbers, and letters that stand for it in front of them, see messages.cpp.
// Programs that read the output rely on the letters and on the numbers within a block. So new messages get the
// next free number, and from version 1.0.0 on the number of a removed one isn't used again
#define MESSAGES_PER_FORMAT 1000

namespace MessageFormats {
enum MessageFormat {
    Image = 1 * MESSAGES_PER_FORMAT,
    RawArea = 2 * MESSAGES_PER_FORMAT,
    BruteForce = 3 * MESSAGES_PER_FORMAT,
    Builder = 4 * MESSAGES_PER_FORMAT,
    ProtectedRange = 5 * MESSAGES_PER_FORMAT,
    Address = 6 * MESSAGES_PER_FORMAT,
    Capsule = 7 * MESSAGES_PER_FORMAT,
    Volume = 8 * MESSAGES_PER_FORMAT,
    File = 9 * MESSAGES_PER_FORMAT,
    Section = 10 * MESSAGES_PER_FORMAT,
    Depex = 11 * MESSAGES_PER_FORMAT,
    Pe = 12 * MESSAGES_PER_FORMAT,
    Nsdb = 13 * MESSAGES_PER_FORMAT,
    Nvram = 14 * MESSAGES_PER_FORMAT,
    Vss = 15 * MESSAGES_PER_FORMAT,
    Ftw = 16 * MESSAGES_PER_FORMAT,
    IntelImage = 18 * MESSAGES_PER_FORMAT,
    Imd = 19 * MESSAGES_PER_FORMAT,
    Microcode = 20 * MESSAGES_PER_FORMAT,
    Fit = 21 * MESSAGES_PER_FORMAT,
    Acm = 22 * MESSAGES_PER_FORMAT,
    BootGuard = 23 * MESSAGES_PER_FORMAT,
    KeyManifest = 24 * MESSAGES_PER_FORMAT,
    BootPolicy = 25 * MESSAGES_PER_FORMAT,
    PlatformBootPolicy = 26 * MESSAGES_PER_FORMAT,
    Fasr = 27 * MESSAGES_PER_FORMAT,
    Fsp = 28 * MESSAGES_PER_FORMAT,
    Pfr = 29 * MESSAGES_PER_FORMAT,
    Me = 30 * MESSAGES_PER_FORMAT,
    Fpt = 31 * MESSAGES_PER_FORMAT,
    Ifwi = 32 * MESSAGES_PER_FORMAT,
    Bpdt = 33 * MESSAGES_PER_FORMAT,
    Cpd = 34 * MESSAGES_PER_FORMAT,
    MeCode = 35 * MESSAGES_PER_FORMAT,
    AmdImage = 36 * MESSAGES_PER_FORMAT,
    Psp = 37 * MESSAGES_PER_FORMAT,
    Ami = 38 * MESSAGES_PER_FORMAT,
    Nvar = 39 * MESSAGES_PER_FORMAT,
    Insyde = 40 * MESSAGES_PER_FORMAT,
    Fdc = 41 * MESSAGES_PER_FORMAT,
    Fdm = 42 * MESSAGES_PER_FORMAT,
    Phoenix = 43 * MESSAGES_PER_FORMAT,
    Evsa = 44 * MESSAGES_PER_FORMAT,
    Cmdb = 45 * MESSAGES_PER_FORMAT,
    Dell = 46 * MESSAGES_PER_FORMAT,
    Dvar = 47 * MESSAGES_PER_FORMAT,
    Hp = 48 * MESSAGES_PER_FORMAT,
    Lenv = 49 * MESSAGES_PER_FORMAT,
    Sysf = 50 * MESSAGES_PER_FORMAT,
    Sony = 51 * MESSAGES_PER_FORMAT,
    Fujitsu = 52 * MESSAGES_PER_FORMAT,
    Controller = 53 * MESSAGES_PER_FORMAT,
    Microchip = 54 * MESSAGES_PER_FORMAT,
    Pcd = 55 * MESSAGES_PER_FORMAT,
    Picture = 56 * MESSAGES_PER_FORMAT,
    Absolute = 57 * MESSAGES_PER_FORMAT,
    Ppam = 58 * MESSAGES_PER_FORMAT,
};
}

struct Message {
    UINT8 level;
    UINT32 number; // Says which place in the code added it
    UString text;
    UModelIndex index; // The item it is about, invalid for none
};

// A message about an item that isn't in the tree yet, with the part of the text behind the item's name
struct MessageText {
    UINT32 number;
    UString text;

    MessageText() : number(0) { }
    MessageText(const UINT32 messageNumber, const UString & messageText) : number(messageNumber), text(messageText)
    { }
};

// The level as the word in front of a message in text output
inline UString messageLevelToUString(const UINT8 level)
{
    switch (level) {
        case MessageLevels::Info:    return UString("info");
        case MessageLevels::Warning: return UString("warning");
        default:                     return UString("error");
    }
}

// The number as the output shows it: "VOL-004"
UString messageNumberToUString(const UINT32 number);

// A message as a line of text output: "error VOL-004 at 1A0000h: text". The place is the base of the item the
// message is about. An item in unpacked data has none, so there it is "inside" and the base of the packed item
UString messageToUString(const TreeModel* model, const Message & message);

// A class that keeps messages
class MessageSource {
public:
    std::vector<Message> getMessages() const { return messagesVector; }
    void clearMessages() { messagesVector.clear(); }

protected:
    void msgInfo(const UINT32 number, const UString & text, const UModelIndex & index = UModelIndex())
    {
        addMessage(MessageLevels::Info, number, text, index);
    }
    void msgWarning(const UINT32 number, const UString & text, const UModelIndex & index = UModelIndex())
    {
        addMessage(MessageLevels::Warning, number, text, index);
    }
    void msgError(const UINT32 number, const UString & text, const UModelIndex & index = UModelIndex())
    {
        addMessage(MessageLevels::Error, number, text, index);
    }

    std::vector<Message> messagesVector;

private:
    void addMessage(const UINT8 level, const UINT32 number, const UString & text, const UModelIndex & index)
    {
        const Message message = { level, number, text, index };
        messagesVector.push_back(message);
    }
};

#endif // MESSAGES_H
