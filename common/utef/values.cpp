/* values.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "values.h"

#include <algorithm>

#include "../utility.h"
#include "characters.h"
#include "limits.h"

static const UINT32 decimal = 10;
static const UINT32 hex = 16;

// The value of a hex digit as UTEF writes them, or hex for another letter
static UINT32 digitOf(const char letter)
{
    if (letter >= '0' && letter <= '9')
        return (UINT32)(letter - '0');
    if (letter >= 'a' && letter <= 'f')
        return (UINT32)(letter - 'a') + decimal;
    return hex;
}

bool isUtefPattern(const std::string & text)
{
    for (const char letter : text) {
        if (digitOf(letter) == hex && letter != '.')
            return false;
    }
    return !text.empty() && text.size() % 2 == 0;
}

bool isUtefBytes(const std::string & text)
{
    return isUtefPattern(text) && text.find('.') == std::string::npos;
}

UByteArray utefBytes(const std::string & digits)
{
    std::string bytes;
    for (size_t i = 0; i + 1 < digits.size(); i += 2)
        bytes += (char)(digitOf(digits[i]) * hex + digitOf(digits[i + 1]));
    return UByteArray(bytes.data(), (int)bytes.size());
}

bool readUtefHash(const std::string & text, UByteArray & hash)
{
    static const size_t digits = 64;
    if (text.size() != digits || !isUtefBytes(text))
        return false;
    hash = utefBytes(text);
    return true;
}

bool readUtefGuid(const std::string & text, EFI_GUID & guid)
{
    static const std::string form = "00000000-0000-0000-0000-000000000000";
    if (text.size() != form.size())
        return false;
    for (size_t i = 0; i < form.size(); i++) {
        const bool isDigit = (text[i] >= '0' && text[i] <= '9') || (text[i] >= 'A' && text[i] <= 'F');
        const bool isRight = form[i] == '-' ? text[i] == '-' : isDigit;
        if (!isRight)
            return false;
    }
    return ustringToGuid(uFromUtf8(text), guid);
}

bool readUtefHex(const std::string & text, UINT64 & number)
{
    static const size_t shortest = 3; // With 0x
    static const size_t longest = 18;
    if (text.size() < shortest || text.size() > longest || text.compare(0, 2, "0x") != 0)
        return false;
    if (text[2] == '0' && text.size() > shortest)
        return false;
    number = 0;
    for (size_t i = 2; i < text.size(); i++) {
        if (digitOf(text[i]) == hex)
            return false;
        number = number * hex + digitOf(text[i]);
    }
    return true;
}

// Without zeros in front
static bool readDecimal(const std::string & text, UINT64 & number)
{
    number = 0;
    for (const char letter : text) {
        if (letter < '0' || letter > '9')
            return false;
        number = number * decimal + digitOf(letter);
        if (number > UtefLimits::Number)
            return false;
    }
    return !text.empty() && (text[0] != '0' || text.size() == 1);
}

bool isUtefPath(const std::string & text)
{
    UINT64 rows = 0;
    for (size_t start = 0; start <= text.size(); rows++) {
        const size_t end = std::min(text.find('.', start), text.size());
        UINT64 row = 0;
        if (rows == UtefLimits::Rows || !readDecimal(text.substr(start, end - start), row))
            return false;
        start = end + 1;
    }
    return true;
}

bool readUtefWhich(const std::string & text, UINT64 & which, UINT64 & count)
{
    const size_t slash = text.find('/');
    if (slash == std::string::npos)
        return false;
    const bool isRead = readDecimal(text.substr(0, slash), which) && readDecimal(text.substr(slash + 1), count);
    return isRead && which >= 1 && which <= count;
}

static std::string inUpperCase(const std::string & text)
{
    std::string letters = text;
    for (char & letter : letters) {
        if (letter >= 'a' && letter <= 'z')
            letter = (char)(letter - 'a' + 'A');
    }
    return letters;
}

// Whether Windows takes the name for a device, whatever stands behind the first dot
static bool isDevice(const std::string & part)
{
    static const char* const devices[] = { "NUL", "CON", "PRN", "AUX", "CONIN$", "CONOUT$", "CLOCK$" };
    static const char* const ports[] = { "COM", "LPT" };
    // The digits that look like 1, 2 and 3 above the line count, too
    static const char* const numbers[] = { "1", "2", "3", "4",        "5",        "6",
                                           "7", "8", "9", "\xC2\xB9", "\xC2\xB2", "\xC2\xB3" };
    std::string stem = part.substr(0, part.find('.'));
    stem = inUpperCase(stem.substr(0, stem.find_last_not_of(' ') + 1));
    for (const char* const device : devices) {
        if (stem == device)
            return true;
    }
    for (const char* const port : ports) {
        for (const char* const number : numbers) {
            if (stem == std::string(port) + number)
                return true;
        }
    }
    return false;
}

std::string payloadNameProblem(const std::string & name)
{
    static const size_t longestName = 4096;
    static const size_t longestPart = 255;
    if (name.size() > longestName)
        return "is too long";
    for (const UINT32 character : charactersOf(name)) {
        if (character == '\\' || character == ':' || isControlCharacter(character))
            return "has a character that not every system takes";
    }
    if (name.empty() || name[0] == '/')
        return "isn't relative to the folder of the list";
    for (size_t start = 0; start <= name.size();) {
        const size_t end = std::min(name.find('/', start), name.size());
        const std::string part = name.substr(start, end - start);
        start = end + 1;
        if (part.empty() || part == "." || part == "..")
            return "has a part that leads to no other folder below the one of the list";
        if (part.back() == ' ' || part.back() == '.')
            return "has a part with a space or a dot at its end, which not every system keeps";
        if (part.size() > longestPart)
            return "is too long";
        if (isDevice(part))
            return "is the name of a device on Windows";
    }
    return std::string();
}

bool canNamePayload(const std::string & name)
{
    return payloadNameProblem(name).empty() && isComposed(name);
}
