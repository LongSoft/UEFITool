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
#include "../../common/buildeffects.h"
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

// The same for a file of another type, one of EFI_FV_FILETYPE_*
std::string typedFile(const char letter, const UINT8 type, const size_t size);

// The GUID of such a file, as text
std::string guidOf(const char letter);

std::string padFile(const size_t size, const UINT8 guidByte = 0xFF);

std::string volumeOf(const std::string & first, const std::string & second, const std::string & third = "",
                     const std::string & fourth = "");

// A volume of drivers with these letters. A small letter is a freeform file with the GUID of the large one, and _
// an empty pad file
std::string volumeInOrder(const std::string & letters);

// The same volume with blocks of 100h bytes
std::string withSmallBlocks(std::string volume);

// Bytes that no packer makes shorter, others for each seed
std::string noiseOf(const size_t size, const UINT32 seed);

std::string noisyDriver(const char letter, const std::string & noise);

// Four drivers of noise. A and C have most of it in common, and so have B and D
std::vector<std::string> pairedDrivers();

// A file with a packed volume of some files and free space. Its packer finds no bytes again that lie further back
// than the drivers of a pair do from each other
std::string packedVolume(const char letter, const std::vector<std::string> & files, const size_t size = 0x10000);

// Code that holds the GUID of version 3 of the file system, as that of a core that can read it, or only the one of
// version 2
std::string coreCode(const bool knowsVersion3);

// A core with such code
std::string coreFile(const char letter, const UINT8 type, const bool knowsVersion3 = true);

// A raw file of any size with the large header that only version 2 of the file system has: the usual one, and the
// size in 32 bits behind it
std::string oldLargeFile(const char letter, const std::string & data);

// A volume with the GUID of another file system, and the right checksum for that
std::string withFileSystem(std::string volume, const UByteArray & guid);

// A packed volume with the letter P and a size, by an LZMA packer with a window of a size
std::string lzmaVolume(const std::vector<std::string> & files, const UINT32 window, const size_t size);

// A volume of files, a last one with the letter W, and so much free space at least
std::string volumeAround(const std::string & files, const size_t room);

// The first file with raw data of a letter, wherever it is
UModelIndex fileOf(const TreeModel & model, const UModelIndex & index, const char letter);

// An image as the parser finds it, which has to keep the invariants of the tree
struct Parsed {
    TreeModel model;
    UByteArray bytes;
    std::vector<Message> parserMessages;
    std::vector<std::string> messages; // The same as texts
    explicit Parsed(const std::string & image) : bytes(toBytes(image))
    {
        FfsParser parser(&model);
        REQUIRE(parser.parse(bytes) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(bytes).empty());
        parserMessages = parser.getMessages();
        for (size_t i = 0; i < parserMessages.size(); i++)
            messages.push_back(std::string(messageToUString(&model, parserMessages[i]).toLocal8Bit()));
    }
    ParsedImage image() const
    {
        const ParsedImage parsed = { bytes, model, parserMessages };
        return parsed;
    }
    UModelIndex file(const char letter) const
    {
        const UModelIndex found = fileOf(model, model.index(0, 0), letter);
        REQUIRE(found.isValid());
        return found;
    }
    // How many messages have the text in them
    size_t messagesWith(const char* text) const;
    UModelIndex raw(const char letter) const { return model.index(0, 0, file(letter)); }
    UINT32 place(const char letter) const { return model.offset(file(letter)); }
    size_t dataSize(const char letter) const { return (size_t)model.bodySize(raw(letter)); }
};

// The letters of the files in a volume, with _ for a pad file and . for free space
std::string letters(const Parsed & parsed, const UModelIndex & volume);

// Builds the image with items inserted and removed
ReplaceResult built(const Parsed & before, const ItemChanges & changes, std::string & image,
                    std::vector<BuildLogEntry>* log = NULL);

ItemChanges inserting(const UModelIndex & index, const UINT8 place, const std::string & bytes);

ItemChanges replacing(const UModelIndex & index, const std::string & bytes, const bool isBody);

ItemChanges removing(const UModelIndex & index);

// All changes of both
ItemChanges together(const ItemChanges & first, const ItemChanges & second);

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

// An image of 40h bytes with a padding of 10h bytes at 20h, whose records the cases set
struct PlainImage {
    PlainImage()
        : bytes(toBytes(std::string(0x40, '.'))),
          root(model.addItem(0, Types::Image, Subtypes::UefiImage, UString("image"), UString(), UString(),
                             UByteArray(), bytes, UByteArray())),
          item(model.addItem(0x20, Types::Padding, 0, UString("padding"), UString(), UString(), UByteArray(),
                             bytes.mid(0x20, 0x10), UByteArray(), root))
    { }
    // What changes at an offset do, with the same tree and messages after it
    std::vector<BuildEffect> changedAt(const std::vector<UINT32> & offsets) const
    {
        UByteArray changed = bytes;
        for (size_t i = 0; i < offsets.size(); i++)
            changed[(int)offsets[i]] = 'X';
        const ParsedImage before = { bytes, model, messages };
        const ParsedImage after = { changed, model, messages };
        return effectsOf(before, after);
    }
    std::vector<BuildEffect> changedAt(const UINT32 offset) const
    {
        return changedAt(std::vector<UINT32>(1, offset));
    }
    ParsedImage image() const
    {
        const ParsedImage parsed = { bytes, model, messages };
        return parsed;
    }
    void addHash(const UINT8 result, const UINT32 offset, const UINT32 size, const UINT32 group = 1,
                 const UINT8 mechanism = IntegrityMechanisms::DellRanges)
    {
        INTEGRITY_RECORD integrityRecord = { };
        integrityRecord.offset = offset;
        integrityRecord.size = size;
        integrityRecord.group = group;
        integrityRecord.mechanism = mechanism;
        integrityRecord.result = result;
        REQUIRE(model.addRecord(item, integrityRecord));
    }
    // Says that the item holds the hash of a group
    void addStoredHash(const UINT32 group)
    {
        STORED_HASH_RECORD hashRecord = { };
        hashRecord.group = group;
        hashRecord.algorithm = TCG_HASH_ALGORITHM_ID_SHA256;
        hashRecord.form = StoredHashForms::Plain;
        REQUIRE(model.addRecord(item, hashRecord));
    }
    TreeModel model;
    UByteArray bytes;
    UModelIndex root;
    UModelIndex item;
    std::vector<Message> messages;
};

// Items of 8 bytes at the given places, with an address at the start of the image that leads to 60h
void addReferencedItems(TreeModel & model, const UINT32 firstSize, const UINT8 secondType,
                        const char* secondName = "second");

#endif // PARSED_IMAGE_H
