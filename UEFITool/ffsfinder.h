/* fssfinder.h

Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef FFSFINDER_H
#define FFSFINDER_H

#include <vector>

#include "../common/ubytearray.h"
#include "../common/ustring.h"
#include "../common/basetypes.h"
#include "../common/treemodel.h"

// What a search found. The offset is the one in the whole data of the item, which the hex view shows. A match in
// the info text or in the unpacked data isn't in there, so its offset and size are 0
struct FinderMessage {
    UString text;
    UModelIndex index;
    UINT32 offset;
    UINT32 size;
};

class FfsFinder {
public:
    FfsFinder(const TreeModel* treeModel) : model(treeModel) { }
    ~FfsFinder() { }

    std::vector<FinderMessage> getMessages() const { return messagesVector; }
    void clearMessages() { messagesVector.clear(); }

    USTATUS findHexPattern(const UByteArray & hexPattern, const UINT8 mode);
    USTATUS findGuidPattern(const UByteArray & guidPattern, const UINT8 mode);
    USTATUS findTextPattern(const UString & pattern, const UINT8 mode, const bool unicode,
                            const Qt::CaseSensitivity caseSensitive);

private:
    // The data of an item a search looks through. What starts in the header goes on into the body
    enum SearchArea { HeaderArea, BodyArea, UncompressedArea };

    const TreeModel* model;
    std::vector<FinderMessage> messagesVector;

    void msg(const UString & message, const UModelIndex & index = UModelIndex())
    {
        const FinderMessage found = { message, index, 0, 0 };
        messagesVector.push_back(found);
    }

    UString itemPath(const UModelIndex & index) const;
    void addMatch(const UModelIndex & index, const UString & text, const SearchArea area, const UINT32 offset,
                  const UINT32 size);
    bool matchHexDigits(const UModelIndex & index, const UByteArray & data, const UByteArray & digits,
                        const UString & kind, const UByteArray & pattern, const SearchArea area,
                        const UINT32 end = 0xFFFFFFFF, const UINT32 dataOffset = 0);
    bool findHexBetweenChildren(const UModelIndex & index, const UByteArray & hexPattern);
    bool matchText(const UModelIndex & index, const UByteArray & data, const UString & bytes,
                   const UString & pattern, const bool unicode, const Qt::CaseSensitivity caseSensitive,
                   const SearchArea area);
    USTATUS findHexPattern(const UModelIndex & index, const UByteArray & hexPattern, const UINT8 mode);
    USTATUS findGuidPattern(const UModelIndex & index, const UByteArray & guidPattern, const UINT8 mode);
    USTATUS findTextPattern(const UModelIndex & index, const UString & pattern, const UINT8 mode,
                            const bool unicode, const Qt::CaseSensitivity caseSensitive);
};

#endif // FFSFINDER_H
