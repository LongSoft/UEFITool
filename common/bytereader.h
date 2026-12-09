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
        if (!fits(offset, sizeof(T)))
            return false;
        memcpy(&value, data.constData() + (size_t)offset, sizeof(T));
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
        if (count > 0)
            memcpy(&values[0], data.constData() + (size_t)offset, (size_t)count * sizeof(T));
        return true;
    }

private:
    const UByteArray & data;
};

#endif // BYTEREADER_H
