/* ustring.cpp

 Copyright (c) 2016, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 */

#include "ustring.h"
#include <cstddef>
#include <cstdint>
#include <stdarg.h>
#include <stdio.h>
#include <string>
#include <vector>

#ifdef U_LITTLE_ENDIAN_IS_CLASS
// usprintf is a template then, which calls the function defined here
#define usprintf usprintfOfValues
#endif

#if defined(QT_CORE_LIB)
UString usprintf(const char* fmt, ...)
{
    UString msg;
    va_list vl;
    va_start(vl, fmt);

    msg = msg.vasprintf(fmt, vl);

    va_end(vl);
    return msg;
};

UString urepeated(char c, int len)
{
    return UString(len, c);
}
#else
UString usprintf(const char* fmt, ...)
{
    va_list arguments;
    va_start(arguments, fmt);
    const int length = vsnprintf(NULL, 0, fmt, arguments);
    va_end(arguments);
    if (length <= 0)
        return UString();

    std::vector<char> text((size_t)length + 1);
    va_start(arguments, fmt);
    vsnprintf(text.data(), text.size(), fmt, arguments);
    va_end(arguments);
    return UString(text.data());
}

UString urepeated(char c, int len)
{
    return len > 0 ? UString(std::string((size_t)len, c)) : UString();
}
#endif

UString uFromUcs2(const char* str, size_t max_len)
{
    // UCS-2 LE up to a NUL character, str may not be aligned. Every 16-bit unit is a character on its own,
    // so units in the surrogate range aren't valid characters and become U+FFFD instead of being paired.
    std::vector<uint16_t> units;
    for (size_t i = 0; i + 1 < max_len; i += 2) {
        uint16_t unit = (uint16_t)((uint8_t)str[i] | ((uint8_t)str[i + 1] << 8));
        if (unit == 0)
            break;
        if (unit >= 0xD800 && unit <= 0xDFFF)
            unit = 0xFFFD;
        units.push_back(unit);
    }
#if defined(QT_CORE_LIB)
    return QString(reinterpret_cast<const QChar*>(units.data()), (int)units.size());
#else
    // Non-Qt strings hold UTF-8
    std::string utf8;
    for (size_t i = 0; i < units.size(); i++) {
        const uint16_t u = units[i];
        if (u < 0x80) {
            utf8 += (char)u;
        }
        else if (u < 0x800) {
            utf8 += (char)(0xC0 | (u >> 6));
            utf8 += (char)(0x80 | (u & 0x3F));
        }
        else {
            utf8 += (char)(0xE0 | (u >> 12));
            utf8 += (char)(0x80 | ((u >> 6) & 0x3F));
            utf8 += (char)(0x80 | (u & 0x3F));
        }
    }
    return UString(utf8.data(), (int)utf8.size());
#endif
}

UString uFromLatin1(const char* str, size_t max_len)
{
    size_t len = 0;
    while (len < max_len && str[len])
        len++;
#if defined(QT_CORE_LIB)
    return QString::fromLatin1(str, (int)len);
#else
    // Non-Qt strings hold UTF-8, so bytes above 7Fh take two bytes there
    std::string utf8;
    for (size_t i = 0; i < len; i++) {
        const uint8_t c = (uint8_t)str[i];
        if (c < 0x80) {
            utf8 += (char)c;
        }
        else {
            utf8 += (char)(0xC0 | (c >> 6));
            utf8 += (char)(0x80 | (c & 0x3F));
        }
    }
    return UString(utf8.data(), (int)utf8.size());
#endif
}

UString uFromUtf8(const std::string & text)
{
#if defined(QT_CORE_LIB)
    return QString::fromUtf8(text.data(), (int)text.size());
#else
    return UString(text);
#endif
}

std::string uToUtf8(const UString & text)
{
#if defined(QT_CORE_LIB)
    const QByteArray bytes = text.toUtf8();
    return std::string(bytes.constData(), (size_t)bytes.size());
#else
    return std::string(text.toLocal8Bit(), (size_t)text.size());
#endif
}
