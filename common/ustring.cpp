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
#include <string>
#include <vector>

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
/* Give WATCOM C/C++, MSVC some latitude for their non-support of vsnprintf */
#if defined(__WATCOMC__) || defined(_MSC_VER)
#define exvsnprintf(r, b, n, f, a)                                                                                \
    {                                                                                                             \
        r = _vsnprintf(b, n, f, a);                                                                               \
    }
#else
#ifdef BSTRLIB_NOVSNP
/* This is just a hack.  If you are using a system without a vsnprintf, it is
 not recommended that bformat be used at all. */
#define exvsnprintf(r, b, n, f, a)                                                                                \
    {                                                                                                             \
        vsprintf(b, f, a);                                                                                        \
        r = -1;                                                                                                   \
    }
#define START_VSNBUFF (256)
#else

#if defined(__GNUC__) && !defined(__PPC__) && !defined(__WIN32__)
/* Something is making gcc complain about this prototype not being here, so
 I've just gone ahead and put it in. */
extern "C" {
extern int vsnprintf(char* buf, size_t count, const char* format, va_list arg);
}
#endif

#define exvsnprintf(r, b, n, f, a)                                                                                \
    {                                                                                                             \
        r = vsnprintf(b, n, f, a);                                                                                \
    }
#endif
#endif

#ifndef START_VSNBUFF
#define START_VSNBUFF (16)
#endif

UString usprintf(const char* fmt, ...)
{
    UString msg;
    bstring b;
    va_list arglist;
    int r, n;

    if (fmt == NULL) {
        msg = "<NULL>";
    }
    else {

        if ((b = bfromcstr("")) == NULL) {
            msg = "<NULL>";
        }
        else {
            if ((n = (int)(2 * (strlen)(fmt))) < START_VSNBUFF)
                n = START_VSNBUFF;
            for (;;) {
                if (BSTR_OK != balloc(b, n + 2)) {
                    b = bformat("<NULL>");
                    break;
                }

                va_start(arglist, fmt);
                exvsnprintf(r, reinterpret_cast<char*>(b->data), n + 1, fmt, arglist);
                va_end(arglist);

                b->data[n] = '\0';
                b->slen = (int)(strlen)(reinterpret_cast<char*>(b->data));

                if (b->slen < n)
                    break;
                if (r > n)
                    n = r;
                else
                    n += n;
            }
            msg = *b;
            bdestroy(b);
        }
    }

    return msg;
}

UString urepeated(char c, int len)
{
    return UString(c, len);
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
