/* searchpattern.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/
#include "searchpattern.h"
#include "../common/utility.h"

#include <cctype>
#include <string>

bool BytePattern::isIn(const UByteArray & data, const int from, const int to) const
{
    return findPattern(bytes.data(), mask.data(), bytes.size(), reinterpret_cast<const UINT8*>(data.constData()),
                       (UINTN)to, (UINTN)from)
        >= 0;
}

bool SearchPattern::read(const UString & text)
{
    forms.clear();
    const std::string pattern = text.toLocal8Bit();
    const std::string prefix = TEXT_PATTERN_PREFIX;
    if (pattern.compare(0, prefix.size(), prefix) == 0)
        return readText(pattern.substr(prefix.size()));
    BytePattern digits;
    if (!makePattern(pattern.c_str(), digits.bytes, digits.mask))
        return false;
    forms.push_back(digits);
    return true;
}

// A text as one byte for each character and as two, with the bit open that tells small letters from capital ones
bool SearchPattern::readText(const std::string & text)
{
    static const UINT8 caseBit = 'a' ^ 'A';
    static const UINT8 wholeByte = 0xFF;
    BytePattern narrow;
    BytePattern wide;
    for (size_t i = 0; i < text.size(); i++) {
        const unsigned char symbol = (unsigned char)text[i];
        if (symbol < ' ' || symbol > '~')
            return false;
        const UINT8 mask = std::isalpha(symbol) ? (UINT8)(wholeByte ^ caseBit) : wholeByte;
        narrow.bytes.push_back(symbol & mask);
        narrow.mask.push_back(mask);
        wide.bytes.push_back(symbol & mask);
        wide.mask.push_back(mask);
        wide.bytes.push_back(0);
        wide.mask.push_back(wholeByte);
    }
    if (text.empty())
        return false;
    forms.push_back(narrow);
    forms.push_back(wide);
    return true;
}

bool SearchPattern::isIn(const UByteArray & data) const
{
    for (size_t i = 0; i < forms.size(); i++) {
        if (forms[i].isIn(data))
            return true;
    }
    return false;
}
