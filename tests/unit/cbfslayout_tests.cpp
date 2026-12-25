/* cbfslayout_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the places that files of a CBFS get when some have another size.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../common/cbfslayout.h"
#include "../../common/formats/coreboot/coreboot_cbfs.h"
#include "../../common/ustring.h"
#include "image_helpers.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("CBFS layout");

static UINT32 upToNextFile(const UINT32 size)
{
    return (size + CBFS_FILE_ALIGNMENT - 1) / CBFS_FILE_ALIGNMENT * CBFS_FILE_ALIGNMENT;
}

static CbfsPart packedFile(const UINT32 oldSize, const UINT32 size)
{
    const CbfsPart part = { 0, oldSize, size, false, true, false };
    return part;
}

static CbfsPart otherFile(const UINT32 size)
{
    const CbfsPart part = { 0, size, size, false, false, false };
    return part;
}

static CbfsPart emptyFile(const UINT32 size)
{
    const CbfsPart part = { 0, size, size, true, false, false };
    return part;
}

static CbfsPart newFile(const UINT32 size)
{
    const CbfsPart part = { 0, 0, size, false, true, true };
    return part;
}

// A file system of these files, one behind the other, which ends with the last one unless it goes on
struct System {
    std::vector<CbfsPart> parts;
    UINT32 size;
    CbfsLayout layout;

    explicit System(const std::vector<CbfsPart> & files, const UINT32 wholeSize = 0) : parts(files), size(0)
    {
        for (size_t i = 0; i < parts.size() && !parts[i].isNew; i++) {
            parts[i].offset = size;
            size += upToNextFile(parts[i].oldSize);
        }
        if (wholeSize > 0)
            size = wholeSize;
        layout = layOutCbfs(parts, size);
    }

    // Each place as "number of the file@offset", or "empty offset+size" for a new empty file
    std::vector<std::string> places() const
    {
        std::vector<std::string> texts;
        for (size_t i = 0; i < layout.places.size(); i++) {
            const CbfsPlace & place = layout.places[i];
            if (place.part == NO_CBFS_PART)
                texts.push_back(str(usprintf("empty %X+%X", place.offset, place.size)));
            else
                texts.push_back(str(usprintf("%u@%X", (UINT32)place.part, place.offset)));
        }
        return texts;
    }

    // Whether the places follow each other without a gap, from the first byte to the last
    bool isWhole() const
    {
        UINT32 end = 0;
        for (size_t i = 0; i < layout.places.size(); i++) {
            const CbfsPlace & place = layout.places[i];
            if (place.offset != end || place.offset % CBFS_FILE_ALIGNMENT != 0)
                return false;
            end += place.size;
        }
        return end == size;
    }
};

typedef std::vector<std::string> Places;
typedef std::vector<size_t> Moved;

static void checkFits(const System & system, const Places & places, const Moved & moved)
{
    CHECK(system.layout.lacking == NO_CBFS_PART);
    CHECK(system.layout.missing == 0);
    CHECK(system.isWhole());
    CHECK(system.places() == places);
    CHECK(system.layout.moved == moved);
}

static void checkLacks(const System & system, const size_t part, const UINT32 missing, const size_t blockedBy)
{
    CHECK(system.layout.places.empty());
    CHECK(system.layout.moved.empty());
    CHECK(system.layout.lacking == part);
    CHECK(system.layout.missing == missing);
    CHECK(system.layout.blockedBy == blockedBy);
}

TEST_CASE("Files that keep their sizes stay, and so do two empty files next to each other")
{
    const System system({ otherFile(0x81), emptyFile(0x40), emptyFile(0x100), packedFile(0x90, 0x90) });
    checkFits(system, { "0@0", "1@C0", "2@100", "3@200" }, { });
}

TEST_CASE("A packed file grows into its tail")
{
    const System system({ packedFile(0x90, 0xC0), otherFile(0x40), emptyFile(0x100) });
    checkFits(system, { "0@0", "1@C0", "2@100" }, { });
}

TEST_CASE("A packed file grows into the empty files behind it")
{
    checkFits(System({ packedFile(0x90, 0xC1), emptyFile(0x100), otherFile(0x40) }),
              { "0@0", "empty 100+C0", "2@1C0" }, { });
    checkFits(System({ packedFile(0x90, 0x140), emptyFile(0x40), emptyFile(0x80), otherFile(0x40) }),
              { "0@0", "empty 140+40", "3@180" }, { });
    // Up to the last byte, and then there is no empty file any more
    checkFits(System({ packedFile(0x90, 0x1C0), emptyFile(0x100), otherFile(0x40) }), { "0@0", "2@1C0" }, { });
}

TEST_CASE("A packed file that got shorter leaves an empty file")
{
    checkFits(System({ packedFile(0x100, 0xC1), otherFile(0x40) }), { "0@0", "1@100" }, { });
    checkFits(System({ packedFile(0x100, 0xC0), otherFile(0x40) }), { "0@0", "empty C0+40", "1@100" }, { });
    checkFits(System({ packedFile(0x100, 0x80), emptyFile(0x40), otherFile(0x40) }),
              { "0@0", "empty 80+C0", "2@140" }, { });
    checkFits(System({ otherFile(0x40), packedFile(0x100, 0x80) }), { "0@0", "1@40", "empty C0+80" }, { });
}

TEST_CASE("A packed file moves to the start of the smallest empty file that holds it")
{
    const System system({ otherFile(0x40), packedFile(0x80, 0xC0), otherFile(0x40), emptyFile(0x400),
                          otherFile(0x40), emptyFile(0x100), otherFile(0x40), emptyFile(0x80) });
    checkFits(system,
              { "0@0", "empty 40+80", "2@C0", "3@100", "4@500", "1@540", "empty 600+40", "6@640", "7@680" },
              { 1 });
}

TEST_CASE("The place that a file leaves is joined with the empty files on both sides")
{
    const System system({ otherFile(0x40), emptyFile(0x40), packedFile(0x80, 0x140), emptyFile(0x40),
                          otherFile(0x40), emptyFile(0x140) });
    checkFits(system, { "0@0", "empty 40+100", "4@140", "2@180" }, { 2 });
}

TEST_CASE("A file can move up into the empty file in front of it, over its old place")
{
    const System system({ otherFile(0x40), emptyFile(0x80), packedFile(0x80, 0xC0), otherFile(0x40) });
    checkFits(system, { "0@0", "2@40", "empty 100+40", "3@140" }, { 2 });
}

TEST_CASE("The first and the last file of a CBFS can move, too")
{
    checkFits(System({ packedFile(0x40, 0x80), otherFile(0x40), emptyFile(0x100) }),
              { "empty 0+40", "1@40", "0@80", "empty 100+80" }, { 0 });
    checkFits(System({ emptyFile(0x100), otherFile(0x40), packedFile(0x40, 0x80) }),
              { "2@0", "empty 80+80", "1@100", "empty 140+40" }, { 2 });
}

TEST_CASE("Of several files that move, the largest is placed first")
{
    // The smaller one would take the only place for the larger one
    const System system({ packedFile(0x40, 0x80), otherFile(0x40), packedFile(0x40, 0xC0), otherFile(0x40),
                          emptyFile(0xC0), otherFile(0x40), emptyFile(0x100) });
    checkFits(system, { "empty 0+40", "1@40", "empty 80+40", "3@C0", "2@100", "5@1C0", "0@200", "empty 280+80" },
              { 0, 2 });
}

TEST_CASE("A file stays when the one behind it moves away and leaves enough room")
{
    const System system({ packedFile(0x40, 0x80), packedFile(0x40, 0x100), otherFile(0x40), emptyFile(0x100) });
    checkFits(system, { "0@0", "2@80", "1@C0" }, { 1 });
}

TEST_CASE("A file without room says how many bytes are missing, and what is behind it")
{
    checkLacks(System({ packedFile(0x40, 0x141), otherFile(0x40), emptyFile(0x100) }), 0, 0x80, 1);
    checkLacks(System({ otherFile(0x40), packedFile(0x40, 0x80) }), 1, 0x40, NO_CBFS_PART);
    // The empty file is taken by the larger one
    checkLacks(System({ packedFile(0x40, 0x80), otherFile(0x40), packedFile(0x40, 0x100), otherFile(0x40),
                        emptyFile(0x100) }),
               0, 0x40, 1);
}

TEST_CASE("A file that can't move only grows where it is")
{
    std::vector<CbfsPart> files = { packedFile(0x40, 0x80), otherFile(0x40), emptyFile(0x400) };
    files[0].canMove = false;
    checkLacks(System(files), 0, 0x40, 1);
    files.erase(files.begin() + 1);
    checkFits(System(files), { "0@0", "empty 80+3C0" }, { });
}

TEST_CASE("A file from elsewhere gets a place like one that has to move")
{
    checkFits(System({ emptyFile(0x200), otherFile(0x40), emptyFile(0x100), newFile(0xC0) }),
              { "0@0", "1@200", "3@240", "empty 300+40" }, { 3 });
    // The larger one goes first
    checkFits(System({ packedFile(0x40, 0x80), otherFile(0x40), emptyFile(0x100), otherFile(0x40),
                       emptyFile(0x140), newFile(0xC0) }),
              { "empty 0+40", "1@40", "5@80", "empty 140+40", "3@180", "0@1C0", "empty 240+C0" }, { 0, 5 });
    checkFits(System({ emptyFile(0x100), otherFile(0x40), newFile(0x80), newFile(0x80) }),
              { "2@0", "3@80", "1@100" }, { 2, 3 });
    // The start of the file system isn't its old place
    checkFits(System({ packedFile(0x100, 0x100), emptyFile(0x100), newFile(0x100) }), { "0@0", "2@100" }, { 2 });
}

TEST_CASE("A file from elsewhere without room is the one that lacks it")
{
    checkLacks(System({ otherFile(0x40), emptyFile(0x100), otherFile(0x40), newFile(0x140) }), 3, 0x40,
               NO_CBFS_PART);
    checkLacks(System({ otherFile(0x40), newFile(0x40) }), 1, 0x40, NO_CBFS_PART);
}

TEST_CASE("What is left of an empty file has to hold a header")
{
    // The last file of a CBFS can end anywhere
    const UINT32 headerSize = CBFS_EMPTY_FILE_SIZE;
    for (UINT32 more = headerSize - 1; more <= headerSize; more++) {
        CAPTURE(more);
        const UINT32 size = 0x80 + more;
        const System system({ packedFile(0x40, 0x80), emptyFile(0x40 + more) }, size);
        if (more == headerSize)
            checkFits(system, { "0@0", "empty 80+1C" }, { });
        else
            checkLacks(system, 0, 1, NO_CBFS_PART);
    }
}

TEST_CASE("A file without any bytes takes no room, also when another one moves to its place")
{
    CbfsPart nothing = otherFile(0x40);
    nothing.size = 0;
    checkFits(System({ packedFile(0x40, 0x80), otherFile(0x40), nothing, emptyFile(0x100) }),
              { "empty 0+40", "1@40", "2@80", "0@80", "empty 100+C0" }, { 0 });
}

TEST_CASE("A CBFS that ends within the tail of its last file")
{
    const std::vector<CbfsPart> files = { otherFile(0x40), packedFile(0x50, 0x50) };
    checkFits(System(files, 0x40 + 0x58), { "0@0", "1@40" }, { });
    std::vector<CbfsPart> longer = files;
    longer[1].size = 0x51;
    checkLacks(System(longer, 0x40 + 0x58), 1, 0x28, NO_CBFS_PART);
}

TEST_SUITE_END();

} // namespace
