/* fileorder.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "fileorder.h"

#include <algorithm>

#include "formats/uefi/uefi_file.h"
#include "third-party/zlib/zlib.h"

namespace {

// Files that stay next to each other, as one
struct FileGroup {
    size_t first; // The number of the first file
    size_t count;
    UINT64 size;
    UINT8 type; // Of the first file
    bool isMovable;
};

// Some of the values that a file has for its bytes. The part of them that two files share is about the part of
// their bytes that they share
typedef std::vector<UINT32> Sketch;

} // namespace

static std::vector<FileGroup> groupsOf(const std::vector<OrderedFile> & files)
{
    std::vector<FileGroup> groups;
    for (size_t i = 0; i < files.size(); i++) {
        const UINT64 size = (UINT64)files[i].bytes.size();
        if (!files[i].isJoined || groups.empty()) {
            const FileGroup group = { i, 1, size, files[i].type, files[i].isMovable };
            groups.push_back(group);
            continue;
        }
        groups.back().count += 1;
        groups.back().size += size;
        groups.back().isMovable = groups.back().isMovable && files[i].isMovable;
    }
    return groups;
}

// The smallest values of the runs of eight bytes behind the headers. Every fourth byte begins one, as linkers and
// compilers put most things at multiples of four bytes
static Sketch sketchOf(const std::vector<OrderedFile> & files, const FileGroup & group)
{
    static const size_t SKETCH_SIZE = 256;
    static const size_t RUN_SIZE = 8;
    static const size_t RUN_STEP = 4;
    Sketch values;
    for (size_t i = group.first; i < group.first + group.count; i++) {
        const UByteArray & bytes = files[i].bytes;
        const UINT8* const data = reinterpret_cast<const UINT8*>(bytes.constData());
        for (size_t j = sizeof(EFI_FFS_FILE_HEADER); j + RUN_SIZE <= (size_t)bytes.size(); j += RUN_STEP)
            values.push_back((UINT32)crc32(0, data + j, (uInt)RUN_SIZE));
    }
    std::sort(values.begin(), values.end());
    values.erase(std::unique(values.begin(), values.end()), values.end());
    values.resize(std::min(values.size(), SKETCH_SIZE));
    return values;
}

static UINT64 sharedValues(const Sketch & left, const Sketch & right)
{
    UINT64 shared = 0;
    size_t i = 0;
    size_t j = 0;
    while (i < left.size() && j < right.size()) {
        const UINT32 a = left[i];
        const UINT32 b = right[j];
        if (a == b)
            shared++;
        if (a <= b)
            i++;
        if (b <= a)
            j++;
    }
    return shared;
}

// Begins with the first group, and goes on with the one that shares most with the last, of several the first
static std::vector<FileGroup> orderedByLikeness(const std::vector<OrderedFile> & files,
                                                const std::vector<FileGroup> & groups)
{
    std::vector<Sketch> sketches;
    for (size_t i = 0; i < groups.size(); i++)
        sketches.push_back(sketchOf(files, groups[i]));
    std::vector<bool> isPlaced(groups.size(), false);
    std::vector<FileGroup> ordered;
    size_t last = 0;
    while (ordered.size() < groups.size()) {
        ordered.push_back(groups[last]);
        isPlaced[last] = true;
        size_t next = groups.size();
        // The largest part shared is a fraction, so that no machine rounds it in another way
        UINT64 mostShared = 0;
        UINT64 ofValues = 1;
        for (size_t i = 0; i < groups.size(); i++) {
            if (isPlaced[i])
                continue;
            const UINT64 shared = sharedValues(sketches[last], sketches[i]);
            const UINT64 values = 1 + std::min(sketches[last].size(), sketches[i].size());
            if (next < groups.size() && shared * ofValues <= mostShared * values)
                continue;
            next = i;
            mostShared = shared;
            ofValues = values;
        }
        last = next;
    }
    return ordered;
}

static bool isSmaller(const FileGroup & left, const FileGroup & right)
{
    return left.size < right.size;
}

static bool hasLowerTypeOrSize(const FileGroup & left, const FileGroup & right)
{
    if (left.type != right.type)
        return left.type < right.type;
    return left.size < right.size;
}

std::vector<size_t> orderOfFiles(const std::vector<OrderedFile> & files, const UINT8 order)
{
    std::vector<FileGroup> groups = groupsOf(files);
    std::vector<FileGroup>::iterator movable = groups.end();
    if (order != FileOrders::Old)
        movable = std::stable_partition(groups.begin(), groups.end(),
                                        [](const FileGroup & group) { return !group.isMovable; });
    if (order == FileOrders::BySize)
        std::stable_sort(movable, groups.end(), isSmaller);
    else if (order == FileOrders::ByTypeAndSize)
        std::stable_sort(movable, groups.end(), hasLowerTypeOrSize);
    else if (order == FileOrders::ByLikeness) {
        const std::vector<FileGroup> compared(movable, groups.end());
        if (compared.size() > MOST_FILES_TO_COMPARE)
            return std::vector<size_t>();
        const std::vector<FileGroup> ordered = orderedByLikeness(files, compared);
        std::copy(ordered.begin(), ordered.end(), movable);
    }

    std::vector<size_t> numbers;
    for (size_t i = 0; i < groups.size(); i++) {
        for (size_t j = 0; j < groups[i].count; j++)
            numbers.push_back(groups[i].first + j);
    }
    return numbers;
}
