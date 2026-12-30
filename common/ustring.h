/* ustring.h

Copyright (c) 2016, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
*/

#ifndef USTRING_H
#define USTRING_H

#include "littleendian.h"

#include <string>

#if defined(QT_CORE_LIB)
// Use Qt class, if Qt is available
#include <QString>
#define UString     QString
#else
// Use own implementation, which must behave exactly like QString for the functions it has, so both builds show
// the same texts. The one difference is what a character is: QString counts UTF-16 units, this class the bytes
// of UTF-8.
#include <stddef.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <vector>

class UString {
public:
    UString() { }
    // Like for QString, NULL is an empty string
    UString(const char* s)
    {
        if (s)
            append(s, strlen(s));
    }
    // Like for QString, a negative size means that s ends with a NUL
    UString(const char* s, int size)
    {
        if (s && size < 0)
            append(s, strlen(s));
        else if (s)
            append(s, (size_t)size);
    }
    UString(const std::string & s) { append(s.data(), s.size()); }

    int size() const { return d.empty() ? 0 : (int)d.size() - 1; }
    int length() const { return size(); }
    bool isEmpty() const { return d.empty(); }
    void clear() { d.clear(); }
    // The bytes of the string, which are UTF-8 whatever the encoding of the system is
    const char* toLocal8Bit() const { return d.empty() ? "" : d.data(); }

    char operator[](int i) const { return d[(size_t)i]; }
    char & operator[](int i) { return d[(size_t)i]; }

    UString & operator+=(const UString & s)
    {
        if (&s == this)
            return *this += UString(s);
        append(s.d.data(), (size_t)s.size());
        return *this;
    }
    UString & operator+=(char c)
    {
        append(&c, 1);
        return *this;
    }

    bool contains(const UString & s) const { return find(s, 0) >= 0; }
    bool startsWith(const UString & s) const { return matches(0, s); }
    bool endsWith(const UString & s) const { return matches(size() - s.size(), s); }

    // The first n characters, all of them if there are fewer or n is negative
    UString left(int n) const { return mid(0, n); }
    // n characters from pos on, all that follow if n is negative. What n counts before the start is left out.
    UString mid(int pos, int n = -1) const
    {
        if (pos < 0) {
            if (n >= 0)
                n = n > -pos ? n + pos : 0;
            pos = 0;
        }
        if (pos >= size())
            return UString();
        if (n < 0 || n > size() - pos)
            n = size() - pos;
        return UString(d.data() + pos, n);
    }
    // Takes the last n characters off, all if there are fewer, none if n is negative
    void chop(int n)
    {
        if (n >= size())
            clear();
        else if (n > 0)
            *this = left(size() - n);
    }
    // The string with spaces behind it up to width characters, a longer one as it is
    UString leftJustified(int width) const
    {
        UString s(*this);
        if (width > size())
            s += UString(std::string((size_t)(width - size()), ' '));
        return s;
    }
    // Replaces every occurrence of before, from the first to the last
    UString & replace(const UString & before, const UString & after)
    {
        UString result;
        int done = 0;
        for (int at = find(before, 0); !before.isEmpty() && at >= 0; at = find(before, done)) {
            result += mid(done, at - done);
            result += after;
            done = at + before.size();
        }
        result += mid(done);
        return *this = result;
    }

private:
    // The text and its final NUL, nothing at all for an empty string. A std::string keeps short texts in a
    // buffer of its own, in which the sanitizers don't see a read past the end of the text. A vector has none.
    std::vector<char> d;

    // s must not be a part of this string, because adding to it moves its bytes
    void append(const char* s, size_t n)
    {
        if (n == 0)
            return;
        if (!d.empty())
            d.pop_back();
        d.insert(d.end(), s, s + n);
        d.push_back('\0');
    }
    // The size as a 32-bit count, so that compilers see that it can't be more than an object holds
    bool matches(int pos, const UString & s) const
    {
        return pos >= 0
            && s.size() <= size() - pos
            && memcmp(toLocal8Bit() + pos, s.toLocal8Bit(), (uint32_t)s.size()) == 0;
    }
    int find(const UString & s, int from) const
    {
        for (int pos = from; pos <= size() - s.size(); pos++) {
            if (matches(pos, s))
                return pos;
        }
        return -1;
    }
};

inline UString operator+(UString a, const UString & b)
{
    a += b;
    return a;
}
inline UString operator+(UString a, char b)
{
    a += b;
    return a;
}
inline UString operator+(char a, const UString & b)
{
    return UString(&a, 1) + b;
}
inline bool operator==(const UString & a, const UString & b)
{
    return a.size() == b.size() && memcmp(a.toLocal8Bit(), b.toLocal8Bit(), (size_t)a.size()) == 0;
}
inline bool operator!=(const UString & a, const UString & b)
{
    return !(a == b);
}
// By the bytes of UTF-8, which is the order of the characters
inline bool operator<(const UString & a, const UString & b)
{
    const int common = std::min(a.size(), b.size());
    const int order = common > 0 ? memcmp(a.toLocal8Bit(), b.toLocal8Bit(), (size_t)common) : 0;
    return order < 0 || (order == 0 && a.size() < b.size());
}
#endif // QT_CORE_LIB

#if defined(__clang__) || defined(__GNUC__)
#define ATTRIBUTE_FORMAT_(t, f, a) __attribute__((format(t, f, a)))
#else
#define ATTRIBUTE_FORMAT_(t, f, a)
#endif

#ifdef U_LITTLE_ENDIAN_IS_CLASS
// The integers of structures are classes here, which a variadic function can't take. The values are checked
// against the format where usprintf is that function, which is on the little-endian hosts. Here the attribute
// only makes the compiler warn of a format that isn't a literal.
UString usprintfOfValues(const char* fmt, ...) ATTRIBUTE_FORMAT_(printf, 1, 0);
template <typename... Arguments>
ATTRIBUTE_FORMAT_(printf, 1, 0)
inline UString usprintf(const char* fmt, const Arguments... arguments)
{
    return usprintfOfValues(fmt, variadicValue(arguments)...);
}
#else
UString usprintf(const char* fmt, ...) ATTRIBUTE_FORMAT_(printf, 1, 2);
#endif
UString urepeated(char c, int len);
// Decodes UCS-2 LE from at most max_len bytes, UCS-2 strings in images aren't always NUL-terminated
UString uFromUcs2(const char* str, size_t max_len);
// Decodes an 8-bit string from an image as Latin-1, up to a NUL character or max_len bytes
UString uFromLatin1(const char* str, size_t max_len);
// Texts of files that users write, which are UTF-8 on every system
UString uFromUtf8(const std::string & text);
std::string uToUtf8(const UString & text);

#endif // USTRING_H
