/* littleendian.h

Copyright (c) 2026, Piotr Kubaj. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef LITTLEENDIAN_H
#define LITTLEENDIAN_H

#include <stdint.h>

// Firmware images keep their integers little-endian, whatever the host that parses them does. GCC and Clang
// name the byte order of the host; MSVC has no big-endian target.
#if defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
#define U_BIG_ENDIAN_HOST
#endif

#ifdef __cplusplus
#include <stddef.h>
#include <type_traits>

// The integer that bytes in the order of an image are, and the bytes of an integer in that order. Both are
// written with shifts, so they do the same on every host, and a little-endian one runs the code that a
// big-endian one needs.
template <typename T> inline T littleEndianValue(const uint8_t* bytes)
{
    typedef typename std::make_unsigned<T>::type Unsigned;
    Unsigned value = 0;
    for (size_t i = sizeof(T); i > 0; i--)
        value = (Unsigned)((uint64_t)value << 8 | bytes[i - 1]);
    return (T)value;
}

template <typename T> inline void littleEndianBytes(const T value, uint8_t* bytes)
{
    typedef typename std::make_unsigned<T>::type Unsigned;
    Unsigned rest = (Unsigned)value;
    for (size_t i = 0; i < sizeof(T); i++) {
        bytes[i] = (uint8_t)rest;
        rest = (Unsigned)((uint64_t)rest >> 8);
    }
}

// A little-endian integer as its bytes. A structure made of these is still a copy of the bytes of the image,
// which can be hashed and written back as it is, and the value is put together where it is used. It converts
// both ways, so `condition ? field : 0` doesn't compile: with one way only, the field would become an int
// there, whatever its size and sign. Such a field takes a cast to its integer type.
template <typename T> class LittleEndian {
public:
    LittleEndian() = default;
    LittleEndian(const T value) { littleEndianBytes<T>(value, bytes); }

    operator T() const { return littleEndianValue<T>(bytes); }

    LittleEndian & operator=(const T value)
    {
        littleEndianBytes<T>(value, bytes);
        return *this;
    }

    LittleEndian & operator+=(const T value) { return *this = (T)(T(*this) + value); }
    LittleEndian & operator-=(const T value) { return *this = (T)(T(*this) - value); }
    LittleEndian & operator|=(const T value) { return *this = (T)(T(*this) | value); }
    LittleEndian & operator&=(const T value) { return *this = (T)(T(*this) & value); }

private:
    uint8_t bytes[sizeof(T)];
};

// A bit field of a little-endian integer: Width bits, the lowest of them bit Shift of the integer. The fields
// of one integer are the members of a union, so each of them names its bits itself. A C++ bit field can't
// stand for them: compilers number its bits from the other end on a big-endian host, in an integer whose
// bytes are swapped there as well.
template <typename T, unsigned Shift, unsigned Width> class LittleEndianBits {
public:
    LittleEndianBits() = default;
    // Bits are assigned, as the rest of their integer stays. Declared so that `condition ? bits : 0` doesn't
    // compile, like for LittleEndian.
    LittleEndianBits(const T value) = delete;

    operator T() const { return (T)((T(unit) >> Shift) & mask()); }

    LittleEndianBits & operator=(const T value)
    {
        unit = (T)((T(unit) & ~((uint64_t)mask() << Shift)) | ((uint64_t)(value & mask()) << Shift));
        return *this;
    }

private:
    static T mask() { return (T)(((uint64_t)1 << Width) - 1); }
    LittleEndian<T> unit;
};

// The integer types of structures read from images. A little-endian host reads them as its own integers. A
// big-endian one needs the bytes, and U_LITTLE_ENDIAN_AS_BYTES asks for them on any host, which shows a
// little-endian one the code a big-endian one compiles.
#if defined(U_BIG_ENDIAN_HOST) || defined(U_LITTLE_ENDIAN_AS_BYTES)
#define U_LITTLE_ENDIAN_IS_CLASS
typedef LittleEndian<int16_t> LE_INT16;
typedef LittleEndian<uint16_t> LE_UINT16;
typedef LittleEndian<int32_t> LE_INT32;
typedef LittleEndian<uint32_t> LE_UINT32;
typedef LittleEndian<int64_t> LE_INT64;
typedef LittleEndian<uint64_t> LE_UINT64;
typedef LittleEndian<uint16_t> LE_CHAR16;
#endif

// What a variadic function gets for a value: an integer of the host for an integer of an image, which is a
// class the function can't take, and the value itself otherwise
template <typename T> inline T variadicValue(const T value)
{
    return value;
}
template <typename T> inline T variadicValue(const LittleEndian<T> value)
{
    return value;
}
template <typename T, unsigned Shift, unsigned Width>
inline T variadicValue(const LittleEndianBits<T, Shift, Width> value)
{
    return value;
}
#endif // __cplusplus

// C code reads no structures from images, and gets their integers as those of the host
#ifndef U_LITTLE_ENDIAN_IS_CLASS
typedef int16_t LE_INT16;
typedef uint16_t LE_UINT16;
typedef int32_t LE_INT32;
typedef uint32_t LE_UINT32;
typedef int64_t LE_INT64;
typedef uint64_t LE_UINT64;
typedef uint16_t LE_CHAR16;
#endif

#endif // LITTLEENDIAN_H
