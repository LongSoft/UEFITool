/* changelist.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef CHANGELIST_H
#define CHANGELIST_H

#include <string>
#include <vector>

#include "basetypes.h"
#include "treemodel.h"
#include "ubytearray.h"
#include "ustring.h"
#include "utef/places.h"

// A list of changes is a text file, whose format is in changelist.md, or a stream of utef/utef.md

// What a line names an item by
namespace ItemSpecKinds {
enum : UINT8 { File = 1, Section = 2, Volume = 3, Region = 4, Microcode = 5, Address = 6, Path = 7, Place = 8 };
}

struct ItemSpec {
    UINT8 kind;
    EFI_GUID guid; // Of a file or volume, or of the file of a section
    UINT8 sectionType;
    UString name;             // Of a region
    UINT64 number;            // An address, or the CPU ID of a microcode update
    std::vector<UINT32> rows; // Of a path, from the root on
    ItemPointer pointer;      // Of a place
    bool isAll;
    UINT64 which; // Of several matches, from 1 on, or 0 if the line doesn't say
    UINT64 count; // How many there have to be then

    ItemSpec() : kind(0), guid(), sectionType(0), number(0), isAll(false), which(0), count(0) { }
};

// Bytes in hex digits, with a "." for a digit that can be any or stays as it is
struct BytePatch {
    bool isPattern; // It has to be searched for, and lies at the offset otherwise
    UINT64 offset;
    UString find;
    UString replace;
};

struct ChangeLine {
    UINT32 line; // From 1 on
    UINT8 kind;  // One of ChangeKinds, or 0 for patches
    ItemSpec item;
    UString file;
    UByteArray fileHash; // The SHA-256 the file has to have, or empty
    bool hasFileSize;
    UINT64 fileSize;  // The size it has to have then
    UByteArray bytes; // What the file would hold, if the list has it itself
    std::vector<BytePatch> patches;

    ChangeLine() : line(0), kind(0), hasFileSize(false), fileSize(0) { }
};

struct ChangeList {
    UByteArray imageHash; // The SHA-256 of the image the list is for, if it names one
    UINT32 imageLine;     // Where it does
    bool hasImageSize;
    UINT64 imageSize; // Of the same image
    std::vector<ChangeLine> lines;
    bool isUtef;       // Or a text otherwise
    UINT32 streamSize; // Of the list as UTEF in bytes, or 0 if it has no start or no end
    UINT32 startCount; // How many streams begin in its file

    ChangeList() : imageLine(0), hasImageSize(false), imageSize(0), isUtef(false), streamSize(0), startCount(0) { }
};

// What is said about a line, and the items it is about if there are several
struct ListRemark {
    UINT32 line;
    UString text;
    std::vector<UModelIndex> matches;
};

// Reads a list to its end, whatever is wrong in it. Returns false if something is. Notes are about what is skipped
bool readChangeList(const UByteArray & text, ChangeList & list, std::vector<ListRemark> & problems,
                    std::vector<ListRemark> & notes);
// Writes a list that reads back as the same
UByteArray writeChangeList(const ChangeList & list);

// Whether a change can begin with a word: with what it does, or with the GUID of a file to patch
bool beginsChange(const std::string & word);

// Whether a line can hold the name of a file
bool canNameFile(const std::string & name);

// An item and a patch as the lines of a list have them
std::string itemSpecToText(const ItemSpec & item);
std::string patchToText(const BytePatch & patch);

// Applies a patch to the data of a section, whose size stays as it is. It finds all places of a pattern first,
// also those that overlap, then writes to them in their order, and returns how many there are. With a problem,
// which goes on after the words "the patch", nothing is written
UINT32 applyPatch(UByteArray & body, const BytePatch & patch, UString & problem);

#endif // CHANGELIST_H
