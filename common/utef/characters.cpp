/* characters.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "characters.h"

#include <algorithm>

#define REPLACEMENT_CHARACTER "\xEF\xBF\xBD" // U+FFFD in UTF-8
#define FIRST_LARGE_CHARACTER 0x10000        // The first one with four bytes

// In UTF-8, each byte of a character but the first one has these two bits, and six of the character
#define NEXT_BYTE      0x80
#define NEXT_BYTE_MASK 0xC0
#define NEXT_BYTE_BITS 6

struct ByteLimits {
    UINT8 lowest;
    UINT8 highest;
};

// The bytes that characters of one, two, three and four bytes begin with
static const ByteLimits firstBytes[] = { { 0x00, 0x7F }, { 0xC2, 0xDF }, { 0xE0, 0xEF }, { 0xF0, 0xF4 } };
// The first bytes that not every byte can follow, and those that can. The others would make a form longer than
// needed, half of a character in UTF-16, or one over U+10FFFF
static const UINT8 choosyBytes[] = { 0xE0, 0xED, 0xF0, 0xF4 };
static const ByteLimits secondBytes[] = { { 0xA0, 0xBF }, { 0x80, 0x9F }, { 0x90, 0xBF }, { 0x80, 0x8F } };

static bool isIn(const ByteLimits & limits, const UINT8 byte)
{
    return byte >= limits.lowest && byte <= limits.highest;
}

static bool isSecondByte(const UINT8 first, const UINT8 second)
{
    for (size_t i = 0; i < sizeof(choosyBytes); i++) {
        if (first == choosyBytes[i])
            return isIn(secondBytes[i], second);
    }
    return true;
}

// How many bytes a character has that begins with this one, or 0 if none does
static size_t characterSize(const UINT8 first)
{
    for (size_t i = 0; i < sizeof(firstBytes) / sizeof(firstBytes[0]); i++) {
        if (isIn(firstBytes[i], first))
            return i + 1;
    }
    return 0;
}

size_t characterSizeAt(const std::string & text, const size_t offset, size_t & badSize)
{
    const UINT8 first = (UINT8)text[offset];
    const size_t size = characterSize(first);
    badSize = 1; // Of a whole character it is never larger than the size
    for (size_t i = 1; i < size; i++) {
        if (offset + i >= text.size())
            return 0;
        const UINT8 next = (UINT8)text[offset + i];
        if ((next & NEXT_BYTE_MASK) != NEXT_BYTE || (i == 1 && !isSecondByte(first, next)))
            return 0;
        badSize = i + 1;
    }
    return size;
}

std::string wholeCharacters(const std::string & text)
{
    std::string whole;
    size_t badSize = 0;
    for (size_t offset = 0; offset < text.size();) {
        const size_t size = characterSizeAt(text, offset, badSize);
        if (size == 0)
            whole += REPLACEMENT_CHARACTER;
        else
            whole.append(text, offset, size);
        offset += std::max(size, badSize);
    }
    return whole;
}

size_t characterCount(const std::string & text)
{
    size_t count = 0;
    for (const char byte : text)
        count += ((UINT8)byte & NEXT_BYTE_MASK) != NEXT_BYTE;
    return count;
}

std::string shortened(const std::string & text, const size_t mostCharacters)
{
    static const std::string dots = "...";
    // Each character has a byte at least
    if (text.size() <= mostCharacters || characterCount(text) <= mostCharacters)
        return text;
    size_t left = mostCharacters - dots.size();
    size_t end = 0;
    for (; left > 0; left--) {
        for (end++; end < text.size() && ((UINT8)text[end] & NEXT_BYTE_MASK) == NEXT_BYTE;)
            end++;
    }
    return text.substr(0, end) + dots;
}

std::string utf8Of(const UINT32 character)
{
    // The first characters that need two, three and four bytes, and what the first byte has besides its bits
    static const UINT32 limits[] = { 0x80, 0x800, FIRST_LARGE_CHARACTER };
    static const UINT8 marks[] = { 0x00, 0xC0, 0xE0, 0xF0 };
    size_t last = 0;
    while (last < sizeof(limits) / sizeof(limits[0]) && character >= limits[last])
        last++;
    std::string text(last + 1, '\0');
    UINT32 rest = character;
    for (size_t i = last; i > 0; i--, rest >>= NEXT_BYTE_BITS)
        text[i] = (char)(NEXT_BYTE | (rest & (UINT8)~NEXT_BYTE_MASK));
    text[0] = (char)(marks[last] | rest);
    return text;
}

std::vector<UINT32> charactersOf(const std::string & text)
{
    static const UINT8 marks[] = { 0x00, 0x00, 0xC0, 0xE0, 0xF0 }; // Of the first byte, by the size
    const std::string whole = wholeCharacters(text);
    std::vector<UINT32> characters;
    size_t badSize = 0;
    for (size_t offset = 0; offset < whole.size();) {
        const size_t size = characterSizeAt(whole, offset, badSize);
        UINT32 character = (UINT8)whole[offset] & (UINT8)~marks[size];
        for (size_t i = 1; i < size; i++)
            character = (character << NEXT_BYTE_BITS) | ((UINT8)whole[offset + i] & (UINT8)~NEXT_BYTE_MASK);
        characters.push_back(character);
        offset += size;
    }
    return characters;
}

struct CharacterRange {
    UINT32 first;
    UINT32 last;
};

template <size_t count> static bool isInAny(const CharacterRange (&ranges)[count], const UINT32 character)
{
    for (size_t i = 0; i < count; i++) {
        if (character >= ranges[i].first && character <= ranges[i].last)
            return true;
    }
    return false;
}

bool isControlCharacter(const UINT32 character)
{
    static const CharacterRange ranges[] = { { 0x00, 0x1F }, { 0x7F, 0x9F } };
    return isInAny(ranges, character);
}

bool isFormatCharacter(const UINT32 character)
{
    static const CharacterRange ranges[] = {
        { 0xAD, 0xAD },       { 0x600, 0x605 },     { 0x61C, 0x61C },     { 0x6DD, 0x6DD },
        { 0x70F, 0x70F },     { 0x890, 0x891 },     { 0x8E2, 0x8E2 },     { 0x180E, 0x180E },
        { 0x200B, 0x200F },   { 0x202A, 0x202E },   { 0x2060, 0x2064 },   { 0x2066, 0x206F },
        { 0xFEFF, 0xFEFF },   { 0xFFF9, 0xFFFB },   { 0x110BD, 0x110BD }, { 0x110CD, 0x110CD },
        { 0x13430, 0x1343F }, { 0x1BCA0, 0x1BCA3 }, { 0x1D173, 0x1D17A }, { 0xE0001, 0xE0001 },
        { 0xE0020, 0xE007F },
    };
    return isInAny(ranges, character);
}

bool isComposed(const std::string & text)
{
    // Of Latin, Greek, Cyrillic, Hebrew, Arabic, Chinese, Japanese and Korean, signs and pictures
    static const CharacterRange ranges[] = {
        { 0x20, 0x7E },       { 0xA0, 0xAC },     { 0xAE, 0x2FF },    { 0x370, 0x373 },   { 0x375, 0x377 },
        { 0x37A, 0x37D },     { 0x384, 0x386 },   { 0x388, 0x38A },   { 0x38E, 0x3A1 },   { 0x3A3, 0x482 },
        { 0x48A, 0x52F },     { 0x5D0, 0x5EA },   { 0x620, 0x64A },   { 0x1E00, 0x1EFF }, { 0x2010, 0x2027 },
        { 0x2030, 0x205E },   { 0x20A0, 0x20C0 }, { 0x2100, 0x2125 }, { 0x212C, 0x218B }, { 0x3001, 0x3029 },
        { 0x3041, 0x3096 },   { 0x309D, 0x30FF }, { 0x4E00, 0x9FFF }, { 0xAC00, 0xD7A3 }, { 0xFF01, 0xFFBE },
        { 0x1F300, 0x1FAF0 },
    };
    for (const UINT32 character : charactersOf(text)) {
        if (!isInAny(ranges, character))
            return false;
    }
    return true;
}

std::string printable(const std::string & text)
{
    static const size_t mostCharacters = 200;
    std::string clean;
    for (const UINT32 character : charactersOf(shortened(wholeCharacters(text), mostCharacters))) {
        if (isControlCharacter(character) || isFormatCharacter(character))
            clean += REPLACEMENT_CHARACTER;
        else
            clean += utf8Of(character);
    }
    return clean;
}
