/* uefifind.h

Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef UEFIFIND_H
#define UEFIFIND_H

#include <iterator>
#include <set>
#include <utility>
#include <vector>

#include "../common/basetypes.h"
#include "../common/ustring.h"
#include "../common/filesystem.h"
#include "../common/ffsparser.h"
#include "../common/utility.h"

// What a pattern given as text starts with, in the place of hex digits
#define UEFIFIND_TEXT_PREFIX "text:"

// Bytes to look for, where the mask has the bits that count
struct BytePattern {
    std::vector<UINT8> bytes;
    std::vector<UINT8> mask;

    INTN findIn(const UByteArray & data) const;
};

// The files with a match, each with the section to show for it, if any. A pair is there once, and all of them are
// in the order they were found in
class FoundFiles {
public:
    typedef std::pair<UModelIndex, UModelIndex> FileAndSection;

    void add(const UModelIndex & file, const UModelIndex & section)
    {
        const FileAndSection found(file, section);
        if (known.insert(found).second)
            list.push_back(found);
    }
    const std::vector<FileAndSection> & all() const { return list; }

private:
    std::set<FileAndSection> known;
    std::vector<FileAndSection> list;
};

class UEFIFind {
public:
    explicit UEFIFind();
    ~UEFIFind();

    // Reads and parses the image. A deep search also goes into the data that doesn't lead to UEFI PI, such as ME
    // firmware, NVRAM stores and the FIT, which stay whole otherwise
    USTATUS init(const UString & path, const bool deep = false);
    // The pattern is hex digits, with . for any digit, or a text behind its prefix. A text is found in ASCII and
    // in UTF-16, in small and capital letters
    USTATUS find(const UINT8 mode, const bool count, const UString & pattern, UString & result,
                 const bool sections = false);

private:
    USTATUS findFileRecursive(const UModelIndex index, const std::vector<BytePattern> & patterns, const UINT8 mode,
                              FoundFiles & files, const bool sections);

    FfsParser* ffsParser;
    TreeModel* model;
    bool initDone;
};

#endif // UEFIFIND_H
