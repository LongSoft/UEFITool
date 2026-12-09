/* umemstream.h

 Copyright (c) 2023, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#ifndef UMEMSTREAM_H
#define UMEMSTREAM_H

#include <sstream>

// NOTE: this implementation is certainly not a valid replacement to std::stringstream
// NOTE: because it only supports getting through the buffer once
// NOTE: however, we already do it this way, so it's enough for practical purposes

class umembuf : public std::streambuf {
public:
    umembuf(const char* p, size_t l)
    {
        setg(const_cast<char*>(p), const_cast<char*>(p), const_cast<char*>(p) + l);
    }

    pos_type seekoff(off_type off, std::ios_base::seekdir dir,
                     std::ios_base::openmode which = std::ios_base::in) override
    {
        (void)which;
        // Kaitai seeks to offsets read from the image. A position outside the buffer fails like in a standard
        // stream, so the stream throws, instead of moving the read pointer past the end of the data.
        const off_type size = egptr() - eback();
        const off_type base =
            dir == std::ios_base::cur ? gptr() - eback() : (dir == std::ios_base::end ? size : 0);
        if (off < -base || off > size - base)
            return pos_type(off_type(-1));
        setg(eback(), eback() + base + off, egptr());
        return pos_type(base + off);
    }

    pos_type seekpos(pos_type sp, std::ios_base::openmode which) override
    {
        return seekoff(sp - pos_type(off_type(0)), std::ios_base::beg, which);
    }
};

class umemstream : public std::istream {
public:
    umemstream(const char* p, size_t l) : std::istream(&buffer_), buffer_(p, l) { rdbuf(&buffer_); }

private:
    umembuf buffer_;
};

#endif // UMEMSTREAM_H
