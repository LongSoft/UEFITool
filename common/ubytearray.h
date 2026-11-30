/* ubytearray.h

Copyright (c) 2016, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
*/

#ifndef UBYTEARRAY_H
#define UBYTEARRAY_H

#if defined(QT_CORE_LIB)
// Use Qt class, if Qt is available
#include <QByteArray>
#define UByteArray QByteArray
#else
// Use own implementation, which must behave exactly like QByteArray, so both builds parse images the same way
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include <algorithm>

class UByteArray
{
public:
    UByteArray() : d() {}
    UByteArray(const UByteArray & ba) : d(ba.d) {}
    UByteArray(const std::basic_string<char> & bs) : d(bs) {}
    UByteArray(const std::vector<char> & bc) : d(bc.data(), bc.size()) {}
    // Like QByteArray, a negative size means bytes is a NUL-terminated string
    UByteArray(const char* bytes, int32_t size)
        : d(bytes ? std::basic_string<char>(bytes, size < 0 ? strlen(bytes) : (size_t)size)
                  : std::basic_string<char>()) {}
    UByteArray(const size_t n, char c) : d(n, c) {}
    ~UByteArray() {}

    bool isEmpty() const { return d.length() == 0; }
       
    char* data() { return d.length() == 0 ? NULL : &(d.at(0)); /* Feels dirty, but works for all basic_string implementations I know, is fully OK in C++11 and later*/ }
    const char* data() const { return d.c_str(); }
    const char* constData() const { return d.c_str(); }
    void clear() { d.clear(); }

    UByteArray toUpper() { std::basic_string<char> s = d; std::transform(s.begin(), s.end(), s.begin(), ::toupper); return UByteArray(s); }
    uint32_t toUInt(bool* ok = NULL, const uint8_t base = 10) { return (uint32_t)strtoul(d.c_str(), NULL, base); }

    int32_t size() const { return (int32_t)d.size();  }
    char at(uint32_t i) const { return d.at(i); }
    char operator[](uint32_t i) const { return d[i]; }
    char& operator[](uint32_t i) { return d[i]; }

    bool startsWith(const UByteArray & ba) const { return 0 == d.find(ba.d, 0); }
    // A negative from counts from the end, as in QByteArray
    int indexOf(const UByteArray & ba, int from = 0) const {
        if (from < 0)
            from = std::max(from + size(), 0);
        if (from > size())
            return -1;
        size_t index = d.find(ba.d, (size_t)from);
        return index == d.npos ? -1 : (int)index;
    }
    // Searches backwards from from, which defaults to the end, as in QByteArray
    int lastIndexOf(const UByteArray & ba, int from = -1) const {
        if (from < 0)
            from += size();
        if (from < 0)
            return -1;
        size_t index = d.rfind(ba.d, (size_t)from);
        return index == d.npos ? -1 : (int)index;
    }

    // left, right and mid clamp out-of-range arguments exactly like QByteArray, they never throw
    UByteArray left(int32_t len) const {
        if (len >= size())
            return *this;
        return d.substr(0, len < 0 ? 0 : (size_t)len);
    }
    UByteArray right(int32_t len) const {
        if (len >= size())
            return *this;
        return d.substr(d.size() - (len < 0 ? 0 : (size_t)len));
    }
    UByteArray mid(int32_t pos, int32_t len = -1) const {
        const int64_t total = size();
        int64_t p = pos, l = len;
        if (p > total)
            return UByteArray();
        if (p < 0) {
            if (l < 0 || l + p >= total)
                return *this;
            if (l + p <= 0)
                return UByteArray();
            l += p;
            p = 0;
        }
        else if (l < 0 || l > total - p) {
            l = total - p;
        }
        return d.substr((size_t)p, (size_t)l);
    }

    UByteArray & operator=(const UByteArray & ba) { d = ba.d; return *this; }
    UByteArray & operator+=(const UByteArray & ba) { d += ba.d; return *this; }
    UByteArray & operator+=(const char c) { d += c; return *this; }
    bool operator== (const UByteArray & ba) const { return d == ba.d; }
    bool operator!= (const UByteArray & ba) const { return d != ba.d; }
    inline void swap(UByteArray &other) { std::swap(d, other.d); }
    UByteArray toHex() {
        std::basic_string<char> hex(size() * 2, '\x00');
        for (int32_t i = 0; i < size(); i++) {
            uint8_t low  = d[i] & 0x0F;
            uint8_t high = (d[i] & 0xF0) >> 4;
            low += (low < 10 ? '0' : 'a' - 10);
            high += (high < 10 ? '0' : 'a' - 10);
            hex[2*i] = high;
            hex[2*i + 1] = low;
        }
        return UByteArray(hex);
    }

    std::basic_string<char>::iterator begin() {return d.begin();}
    std::basic_string<char>::iterator end() {return d.end();}
    std::basic_string<char>::const_iterator begin() const {return d.begin();}
    std::basic_string<char>::const_iterator end() const {return d.end();}
    
private:
    std::basic_string<char> d;
};

inline const UByteArray operator+(const UByteArray &a1, const UByteArray &a2)
{
    return UByteArray(a1) += a2;
}

#endif // QT_CORE_LIB
#endif // UBYTEARRAY_H

