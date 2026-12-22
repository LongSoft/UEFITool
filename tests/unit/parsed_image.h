/* parsed_image.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Images that tests parse, change and build, for the tests of the builder.
 */

#ifndef PARSED_IMAGE_H
#define PARSED_IMAGE_H

#include <string>
#include <vector>

#include "../../common/basetypes.h"
#include "../../common/ffsbuilder.h"
#include "../../common/ffsparser.h"
#include "../../common/parserinvariants.h"
#include "../../common/treemodel.h"
#include "../../common/ubytearray.h"
#include "image_helpers.h"
#include "unit_tests.h"

std::string textOf(const UByteArray & bytes);

// A file with one raw section of a size, filled with a letter
std::string fileWith(const char letter, const size_t size, const UINT8 attributes = 0);

std::string padFile(const size_t size, const UINT8 guidByte = 0xFF);

std::string volumeOf(const std::string & first, const std::string & second, const std::string & third = "",
                     const std::string & fourth = "");

// The first file with raw data of a letter, wherever it is
UModelIndex fileOf(const TreeModel & model, const UModelIndex & index, const char letter);

// An image as the parser finds it, which has to keep the invariants of the tree
struct Parsed {
    TreeModel model;
    std::vector<std::string> messages;
    explicit Parsed(const std::string & image)
    {
        FfsParser parser(&model);
        const UByteArray bytes = toBytes(image);
        REQUIRE(parser.parse(bytes) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(bytes).empty());
        const std::vector<Message> found = parser.getMessages();
        for (size_t i = 0; i < found.size(); i++)
            messages.push_back(std::string(messageToUString(&model, found[i]).toLocal8Bit()));
    }
    UModelIndex file(const char letter) const
    {
        const UModelIndex found = fileOf(model, model.index(0, 0), letter);
        REQUIRE(found.isValid());
        return found;
    }
    UModelIndex raw(const char letter) const { return model.index(0, 0, file(letter)); }
    UINT32 place(const char letter) const { return model.offset(file(letter)); }
    size_t dataSize(const char letter) const { return (size_t)model.bodySize(raw(letter)); }
};

// Builds the image with items inserted and removed
ReplaceResult built(const Parsed & before, const ItemChanges & changes, std::string & image,
                    std::vector<BuildLogEntry>* log = NULL);

ItemChanges inserting(const UModelIndex & index, const UINT8 place, const std::string & bytes);

ItemChanges replacing(const UModelIndex & index, const std::string & bytes, const bool isBody);

ItemChanges removing(const UModelIndex & index);

static const UINT32 TE_STRIPPED = 0x100;
static const size_t TE_ADDRESS = 0x40; // In the image

// A TE image linked for its address, and for the address of one of its own bytes. Its relocations name that one
std::string teLinkedFor(const UINT32 address, const bool hasRelocations = true);

// Two modules behind a file, linked for a volume at an address. The second one has its base in the header of the
// image it was made from, like modules of older tools
std::string volumeWithModules(const size_t size, const UINT32 address, const bool hasRelocations = true,
                              const size_t volumeSize = 0);

// The same volume with free space for more modules
std::string roomyVolumeWithModules(const UINT32 address);

#endif // PARSED_IMAGE_H
