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

#include "treemodel.h"
#include "ustring.h"

namespace MessageLevels {
enum MessageLevel {
    Info,    // A fact about the image, nothing is wrong
    Warning, // Something unusual, or something the parser doesn't know or can't check
    Error,   // Data that contradicts itself or its format
};
}

struct Message {
    UINT8 level;
    UString text;
    UModelIndex index; // The item it is about, invalid for none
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

// A class that keeps messages
class MessageSource {
public:
    std::vector<Message> getMessages() const { return messagesVector; }
    void clearMessages() { messagesVector.clear(); }

protected:
    void msgInfo(const UString & text, const UModelIndex & index = UModelIndex())
    {
        addMessage(MessageLevels::Info, text, index);
    }
    void msgWarning(const UString & text, const UModelIndex & index = UModelIndex())
    {
        addMessage(MessageLevels::Warning, text, index);
    }
    void msgError(const UString & text, const UModelIndex & index = UModelIndex())
    {
        addMessage(MessageLevels::Error, text, index);
    }

    std::vector<Message> messagesVector;

private:
    void addMessage(const UINT8 level, const UString & text, const UModelIndex & index)
    {
        const Message message = { level, text, index };
        messagesVector.push_back(message);
    }
};

#endif // MESSAGES_H
