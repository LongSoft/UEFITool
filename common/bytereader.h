/* bytereader.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef BYTEREADER_H
#define BYTEREADER_H

#include <cstring>
#include <type_traits>
#include <vector>

#include "basetypes.h"
#include "ubytearray.h"

// Reads values at offsets from an image, checking that each fits into the data in the same call that copies it.
// Offsets and sizes come from the image, so the checks are done in 64 bits, as size_t is 32 bits on 32-bit
// Windows, and a read that doesn't fit returns false. Values are copied out, which also takes care of alignment.
class ByteReader {
public:
    // The reader keeps a reference to the data, so it can't take a temporary such as model->body(index)
    explicit ByteReader(const UByteArray & data) : data(data) { }
    explicit ByteReader(const UByteArray && data) = delete;

    UINT64 size() const { return (UINT64)data.size(); }

    // Whether length bytes at offset are in the data
    bool fits(const UINT64 offset, const UINT64 length) const
    {
        return offset <= size() && length <= size() - offset;
    }

    // Copies a value at offset, such as an integer or a packed structure from the format headers
    template <typename T> bool read(const UINT64 offset, T & value) const
    {
        static_assert(std::is_trivially_copyable<T>::value, "only plain values can be copied from the data");
        if (isPlaceholder() || !fits(offset, sizeof(T)))
            return false;
        copy(data.constData() + (size_t)offset, value, IsWideInteger<T>());
        return true;
    }

    // Copies count values one after another from offset. The count comes from the image too, so the size of the
    // values is checked before it is multiplied, and nothing is allocated for a count the data can't hold
    template <typename T> bool readArray(const UINT64 offset, const UINT64 count, std::vector<T> & values) const
    {
        static_assert(std::is_trivially_copyable<T>::value, "only plain values can be copied from the data");
        if (count > size() / sizeof(T) || !fits(offset, count * sizeof(T)))
            return false;
        values.resize((size_t)count);
        // Nothing is copied from the placeholder of a null array, as in read()
        if (count > 0 && !isPlaceholder())
            copyArray(data.constData() + (size_t)offset, &values[0], (size_t)count, IsWideInteger<T>());
        return true;
    }

private:
    // A null array has no bytes, and its data is a placeholder of one byte. Nothing fits into it anyway, but
    // compilers can't tell that from its size and warn about a copy from the placeholder. They see its address
    // also where isNull() is out of line, as in Qt 6.2
    bool isPlaceholder() const { return data.constData() == UByteArray().constData(); }

    // An integer of two bytes or more is little-endian in an image, and the host gets its value, also for each
    // integer of an array. A structure is made of such integers, which the LE_ types of its fields say, so its
    // bytes are copied as they are, like single bytes.
    template <typename T>
    struct IsWideInteger
        : std::integral_constant<bool, (std::is_integral<T>::value || std::is_enum<T>::value) && sizeof(T) != 1> {
    };
    template <typename T> static void copy(const char* bytes, T & value, const std::true_type &)
    {
        value = littleEndianValue<T>(reinterpret_cast<const UINT8*>(bytes));
    }
    template <typename T> static void copy(const char* bytes, T & value, const std::false_type &)
    {
        memcpy(&value, bytes, sizeof(T));
    }
    template <typename T, size_t N> static void copy(const char* bytes, T (&values)[N], const std::false_type &)
    {
        copyArray(bytes, values, N, IsWideInteger<T>());
    }
    template <typename T>
    static void copyArray(const char* bytes, T* values, const size_t count, const std::true_type &)
    {
        for (size_t i = 0; i < count; i++)
            values[i] = littleEndianValue<T>(reinterpret_cast<const UINT8*>(bytes + i * sizeof(T)));
    }
    template <typename T>
    static void copyArray(const char* bytes, T* values, const size_t count, const std::false_type &)
    {
        memcpy(values, bytes, count * sizeof(T));
    }

    const UByteArray & data;
};

#endif // BYTEREADER_H
