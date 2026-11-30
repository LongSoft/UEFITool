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
#include <memory>
#include <stdexcept>
#include <algorithm>

class UByteArray
{
public:
    UByteArray() {}
    UByteArray(const UByteArray & ba) : d(ba.d) {}
    UByteArray(const std::basic_string<char> & bs) { assign(bs.data(), bs.size()); }
    UByteArray(const std::vector<char> & bc) { assign(bc.data(), bc.size()); }
    // Like QByteArray, a negative size means bytes is a NUL-terminated string
    UByteArray(const char* bytes, int32_t size) {
        if (bytes)
            assign(bytes, size < 0 ? strlen(bytes) : (size_t)size);
    }
    UByteArray(const size_t n, char c) { if (n) d = std::make_shared<String>(n, c); }
    ~UByteArray() {}

    bool isEmpty() const { return size() == 0; }

    char* data() { if (isEmpty()) return NULL; detach(); return &(*d)[0]; }
    const char* data() const { return constData(); }
    const char* constData() const { return d ? d->c_str() : ""; }
    void clear() { d.reset(); }

    UByteArray toUpper() {
        String s(constData(), (size_t)size());
        std::transform(s.begin(), s.end(), s.begin(), ::toupper);
        return UByteArray(s);
    }
    uint32_t toUInt(bool* ok = NULL, const uint8_t base = 10) {
        return (uint32_t)strtoul(constData(), NULL, base);
    }

    int32_t size() const { return d ? (int32_t)d->size() : 0; }
    char at(uint32_t i) const {
        if (i >= (uint32_t)size())
            throw std::out_of_range("UByteArray::at");
        return (*d)[i];
    }
    char operator[](uint32_t i) const { return constData()[i]; }
    char& operator[](uint32_t i) { detach(); return (*d)[i]; }

    bool startsWith(const UByteArray & ba) const {
        return ba.size() <= size() && 0 == memcmp(constData(), ba.constData(), (size_t)ba.size());
    }
    // A negative from counts from the end, as in QByteArray
    int indexOf(const UByteArray & ba, int from = 0) const {
        if (from < 0)
            from = std::max(from + size(), 0);
        if (from > size())
            return -1;
        if (ba.isEmpty())
            return from;
        if (isEmpty())
            return -1;
        size_t index = d->find(*ba.d, (size_t)from);
        return index == String::npos ? -1 : (int)index;
    }
    // Searches backwards like QByteArray: a negative from counts from the end for a one-byte pattern,
    // but means the very end for a longer one
    int lastIndexOf(const UByteArray & ba, int from = -1) const {
        if (ba.isEmpty()) {
            if (from < 0)
                from += size();
            return from < 0 ? -1 : std::min(from, size());
        }
        if (isEmpty())
            return -1;
        if (ba.size() == 1) {
            if (from < 0)
                from += size();
            else if (from > size())
                from = size() - 1;
            if (from < 0)
                return -1;
        }
        else {
            const int delta = size() - ba.size();
            if (from < 0)
                from = delta;
            if (from < 0 || from > size())
                return -1;
            if (from > delta)
                from = delta;
        }
        size_t index = d->rfind(*ba.d, (size_t)from);
        return index == String::npos ? -1 : (int)index;
    }

    // left, right and mid clamp out-of-range arguments exactly like QByteArray, they never throw
    UByteArray left(int32_t len) const {
        if (len >= size())
            return *this;
        return UByteArray(constData(), len < 0 ? 0 : len);
    }
    UByteArray right(int32_t len) const {
        if (len >= size())
            return *this;
        const int32_t n = len < 0 ? 0 : len;
        return UByteArray(constData() + size() - n, n);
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
        if (p == 0 && l == total)
            return *this;
        return UByteArray(constData() + p, (int32_t)l);
    }

    UByteArray & operator=(const UByteArray & ba) { d = ba.d; return *this; }
    UByteArray & operator+=(const UByteArray & ba) {
        if (ba.isEmpty())
            return *this;
        if (isEmpty()) {
            d = ba.d;
            return *this;
        }
        detach();
        d->append(*ba.d);
        return *this;
    }
    UByteArray & operator+=(const char c) { detach(); d->push_back(c); return *this; }
    bool operator== (const UByteArray & ba) const {
        return size() == ba.size() && 0 == memcmp(constData(), ba.constData(), (size_t)size());
    }
    bool operator!= (const UByteArray & ba) const { return !(*this == ba); }
    inline void swap(UByteArray &other) { d.swap(other.d); }
    UByteArray toHex() {
        String hex(size() * 2, '\x00');
        const char* bytes = constData();
        for (int32_t i = 0; i < size(); i++) {
            uint8_t low  = bytes[i] & 0x0F;
            uint8_t high = (bytes[i] & 0xF0) >> 4;
            low += (low < 10 ? '0' : 'a' - 10);
            high += (high < 10 ? '0' : 'a' - 10);
            hex[2*i] = high;
            hex[2*i + 1] = low;
        }
        return UByteArray(hex);
    }

    char* begin() { return data(); }
    char* end() { return data() + size(); }
    const char* begin() const { return constData(); }
    const char* end() const { return constData() + size(); }

private:
    typedef std::basic_string<char> String;

    // Copies share the bytes like QByteArray copies do, a writer gets its own copy first. Null means empty.
    std::shared_ptr<String> d;

    void assign(const char* bytes, size_t size) { if (size) d = std::make_shared<String>(bytes, size); }
    void detach() {
        if (!d)
            d = std::make_shared<String>();
        else if (d.use_count() > 1)
            d = std::make_shared<String>(*d);
    }
};

inline const UByteArray operator+(const UByteArray &a1, const UByteArray &a2)
{
    return UByteArray(a1) += a2;
}

#endif // QT_CORE_LIB
#endif // UBYTEARRAY_H

