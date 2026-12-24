/* fileorder_tests.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include <algorithm>
#include <string>
#include <vector>

#include "../../common/fileorder.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("file order");

static const UINT8 DRIVER = EFI_FV_FILETYPE_DRIVER;

static OrderedFile movable(const std::string & bytes, const UINT8 type = DRIVER)
{
    const OrderedFile file = { toBytes(std::string(sizeof(EFI_FFS_FILE_HEADER), 'H') + bytes), type, true, false };
    return file;
}

static OrderedFile staying(OrderedFile file)
{
    file.isMovable = false;
    return file;
}

static OrderedFile joined(OrderedFile file)
{
    file.isJoined = true;
    return file;
}

// The numbers of the files, such as "0 2 1"
static std::string ordered(const std::vector<OrderedFile> & files, const UINT8 order)
{
    const std::vector<size_t> numbers = orderOfFiles(files, order);
    std::string text;
    for (size_t i = 0; i < numbers.size(); i++) {
        if (i > 0)
            text += " ";
        text += std::to_string(numbers[i]);
    }
    return text;
}

static const UINT8 orders[] = { FileOrders::Old, FileOrders::ByLikeness, FileOrders::BySize,
                                FileOrders::ByTypeAndSize };

TEST_CASE("Files that have much in common get next to each other")
{
    const std::string first = noiseOf(0x400, 1);
    const std::string second = noiseOf(0x400, 2);
    std::vector<OrderedFile> files;
    files.push_back(movable(first + noiseOf(0x100, 3)));
    files.push_back(movable(second + noiseOf(0x100, 4)));
    files.push_back(movable(first + noiseOf(0x100, 5)));
    files.push_back(movable(second + noiseOf(0x100, 6)));
    CHECK(ordered(files, FileOrders::ByLikeness) == "0 2 1 3");
    CHECK(ordered(files, FileOrders::Old) == "0 1 2 3");
    // The part that is shared counts, not where it lies, if it is a multiple of four bytes away
    files[2] = movable(noiseOf(0x100, 5) + first);
    CHECK(ordered(files, FileOrders::ByLikeness) == "0 2 1 3");
    // With nothing in common, the next one follows
    for (size_t i = 0; i < files.size(); i++)
        files[i] = movable(noiseOf(0x200, (UINT32)i + 10));
    CHECK(ordered(files, FileOrders::ByLikeness) == "0 1 2 3");
}

TEST_CASE("Files get an order by their sizes, or by their types and sizes, and equal ones keep theirs")
{
    std::vector<OrderedFile> files;
    files.push_back(movable(std::string(0x30, 'a'), EFI_FV_FILETYPE_MM));
    files.push_back(movable(std::string(0x20, 'b'), DRIVER));
    files.push_back(movable(std::string(0x30, 'c'), DRIVER));
    files.push_back(movable(std::string(0x10, 'd'), EFI_FV_FILETYPE_MM));
    files.push_back(movable(std::string(0x20, 'e'), DRIVER));
    CHECK(ordered(files, FileOrders::BySize) == "3 1 4 0 2");
    CHECK(ordered(files, FileOrders::ByTypeAndSize) == "1 4 2 3 0");
}

TEST_CASE("Files that can't move go first in their order")
{
    std::vector<OrderedFile> files;
    files.push_back(movable(std::string(0x30, 'a')));
    files.push_back(staying(movable(std::string(0x20, 'b'))));
    files.push_back(movable(std::string(0x10, 'c')));
    files.push_back(staying(movable(std::string(0x10, 'd'))));
    CHECK(ordered(files, FileOrders::BySize) == "1 3 2 0");
    CHECK(ordered(files, FileOrders::ByTypeAndSize) == "1 3 2 0");
    CHECK(ordered(files, FileOrders::ByLikeness) == "1 3 0 2");
    CHECK(ordered(files, FileOrders::Old) == "0 1 2 3");
}

TEST_CASE("Joined files go together, and stay together if one of them has to")
{
    std::vector<OrderedFile> files;
    files.push_back(movable(std::string(0x30, 'a')));
    files.push_back(movable(std::string(0x18, 'b')));
    files.push_back(joined(movable(std::string(0x18, 'c'), EFI_FV_FILETYPE_MM)));
    files.push_back(movable(std::string(0x20, 'd')));
    // The size of both counts, and the type of the first
    CHECK(ordered(files, FileOrders::BySize) == "3 0 1 2");
    CHECK(ordered(files, FileOrders::ByTypeAndSize) == "3 0 1 2");
    files[2] = staying(files[2]);
    CHECK(ordered(files, FileOrders::BySize) == "1 2 3 0");
    // Nothing is in front of the first one
    files[0] = joined(files[0]);
    CHECK(ordered(files, FileOrders::BySize) == "1 2 3 0");
}

TEST_CASE("Files that are too short for a header or for eight bytes get an order too")
{
    std::vector<OrderedFile> files;
    for (size_t size = 0; size < 40; size++) {
        const OrderedFile file = { toBytes(std::string(40 - size, 'x')), DRIVER, true, false };
        files.push_back(file);
    }
    for (size_t i = 0; i < sizeof(orders); i++) {
        std::vector<size_t> numbers = orderOfFiles(files, orders[i]);
        REQUIRE(numbers.size() == files.size());
        CHECK(numbers == orderOfFiles(files, orders[i]));
        std::sort(numbers.begin(), numbers.end());
        for (size_t j = 0; j < numbers.size(); j++)
            CHECK(numbers[j] == j);
        CHECK(orderOfFiles(std::vector<OrderedFile>(), orders[i]).empty());
    }
}

TEST_CASE("The order by likeness isn't made for very many files")
{
    std::vector<OrderedFile> files(MOST_FILES_TO_COMPARE, movable("few"));
    CHECK(orderOfFiles(files, FileOrders::ByLikeness).size() == files.size());
    files.push_back(movable("more"));
    CHECK(orderOfFiles(files, FileOrders::ByLikeness).empty());
    CHECK(orderOfFiles(files, FileOrders::BySize).size() == files.size());
    // Only those that can move count
    files[0] = staying(files[0]);
    CHECK(orderOfFiles(files, FileOrders::ByLikeness).size() == files.size());
}

TEST_SUITE_END();

} // namespace
