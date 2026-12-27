/* searchpattern.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef SEARCHPATTERN_H
#define SEARCHPATTERN_H

#include <vector>

#include "../common/basetypes.h"
#include "../common/ubytearray.h"
#include "../common/ustring.h"

// What a pattern given as text starts with, in the place of hex digits
#define TEXT_PATTERN_PREFIX "text:"

// Bytes to look for, where the mask has the bits that count
struct BytePattern {
    std::vector<UINT8> bytes;
    std::vector<UINT8> mask;

    int size() const { return (int)bytes.size(); }
    // Whether the bytes are in the data from one offset up to another
    bool isIn(const UByteArray & data, const int from, const int to) const;
    bool isIn(const UByteArray & data) const { return isIn(data, 0, data.size()); }
};

// What the user looks for: hex digits, with . for any digit, or a text behind its prefix. A text is found in ASCII
// and in UTF-16, in small and capital letters, so it stands for several patterns
class SearchPattern {
public:
    // Returns false if the text is no pattern
    bool read(const UString & text);
    bool isEmpty() const { return forms.empty(); }
    const std::vector<BytePattern> & all() const { return forms; }
    // Whether one of its forms is in the data
    bool isIn(const UByteArray & data) const;

private:
    bool readText(const std::string & text);

    std::vector<BytePattern> forms;
};

#endif // SEARCHPATTERN_H
