/* ffsbuilder.h

Copyright (c) 2016, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef FFSBUILDER_H
#define FFSBUILDER_H

#include <map>
#include <set>
#include <vector>

#include "basetypes.h"
#include "builderfields.h"
#include "records.h"
#include "ubytearray.h"
#include "ustring.h"
#include "ffsparser.h"
#include "messages.h"
#include "protectedranges.h"
#include "treemodel.h"

// How many hashes over a field the log names. An image can have as many over each of its fields as it likes
#define MAX_FIELD_PROTECTORS 16

// What became of an item, or of a field in it, when its image was built again
namespace BuildResults {
enum : UINT8 {
    Changed = 1,
    NotPacked = 2, // Unpacked data that was built differently, with its packed bytes as they were
    Copied = 3,    // An item that can't be built from the items in it, or a header that can't be made right, or
                   // an item whose checksum can't follow a change in it, as a hash or signature covers it
    Kept = 4,      // Calculated differently, but a hash or signature covers the bytes
    RightNow = 5,  // A wrong checksum that a change to the bytes it covers made right
    Replaced = 6,  // An item that got other bytes
    Packed = 7     // Unpacked data with a change in it, packed into the place of the old data
};
}

// Other bytes for an item, or only for its body
struct ItemReplacement {
    UModelIndex index;
    UByteArray bytes;
    bool isBody;
};

// Why items can't be replaced
namespace ReplaceErrors {
enum : UINT8 {
    None = 0,
    NoSuchItem = 1,    // Or it is in no item that is built
    OtherSize = 2,     // It would move what follows the item
    Overlapping = 3,   // With another replacement, so that one of them would be lost
    ItemsDontFill = 4, // An item above can't be built from the items in it
    NotPackable = 5,   // An item above has data nothing packs, or only so that its unpacker lacks memory
    PackedTooLarge = 6 // The data of an item above needs more room with the change in it than it had
};
}

// What became of a replacement, and the item an error is about
struct ReplaceResult {
    UINT8 error;
    UModelIndex index;
    UINT32 missing; // How many bytes packed data that is too large would need more
};

// A line of the build log: an item, what is said about it, and the items that are the reason for it: the one that
// changed the bytes of a checksum, or those whose hashes and signatures cover a field
struct BuildLogEntry {
    UModelIndex index;
    UINT8 result;
    UString text;
    std::vector<UModelIndex> causes;
    ByteRanges written; // The bytes of a changed field or new item in the image, none for one in unpacked data
};

// How many items were built, and what became of the fields calculated for them
struct BuildCounts {
    UINT32 volumes;
    UINT32 files;
    UINT32 sections;
    UINT32 others; // Other items with items in them
    UINT32 same;
    UINT32 changed;
    UINT32 kept;
};

// Builds an image from the items of its tree, from the innermost ones outwards. An item is built from the items in
// it, and everything else is the bytes the parser kept
class FfsBuilder : public MessageSource {
public:
    explicit FfsBuilder(const TreeModel* treeModel);

    // Builds every item anew but those marked for removal, to prove the builder and the parser against each other
    USTATUS rebuildAll(const UModelIndex & root, UByteArray & image);

    // Builds the image with other bytes of the same size in some of its items, whatever hashes and signatures
    // cover them. Above a change, only the fields that it gives another value are written, and all else stays as
    // it was, wrong checksums included. An item that is replaced as a whole gets all of its fields calculated.
    // Packed data with a change in it is packed again into the place it had
    ReplaceResult replace(const UModelIndex & root, const std::vector<ItemReplacement> & changes,
                          UByteArray & image);

    // What isn't as it was, each item after the ones in it
    std::vector<BuildLogEntry> log() const { return logEntries; }
    BuildCounts counts() const { return buildCounts; }

private:
    // The bytes of an item built anew, and the first item in it whose fields changed some of them, if any
    struct BuiltBytes {
        UByteArray bytes;
        UModelIndex changed;
    };

    // Bytes of the image that a hash or signature covers, or that are one, and the item that holds it
    struct ProtectedBytes {
        UINT64 start;
        UINT64 end;
        UINT64 lastEnd; // Of all ranges the search has left when it comes to this one
        size_t order;   // In the tree
        UModelIndex holder;
    };

    const TreeModel* model;
    std::vector<ProtectedBytes> protectedBytes;
    std::vector<BuildLogEntry> logEntries;
    BuildCounts buildCounts;
    std::map<UINT32, BuiltBytes> splitData; // The whole data of each split item, by the base of the item
    bool buildsAll;                         // And not only what holds a change
    std::map<const void*, const ItemReplacement*> replacements; // By item
    std::set<const void*> changedItems;                         // Those replaced, and all that hold bytes of them
    std::map<UINT32, UModelIndex> splitRests; // The items with the rest of split data, by the split item's base
    ReplaceResult failure;                    // The first item above a change that can't be built

    void reset();
    void setFailure(const UINT8 error, const UModelIndex & index, const UINT32 missing);
    bool isInBuild(const UModelIndex & root, const UModelIndex & index) const;
    UINT8 checkReplacement(const UModelIndex & root, const ItemReplacement & change);
    void collectSplitRests(const UModelIndex & index);
    bool markHolders(const UModelIndex & index);
    const ItemReplacement* replacementOf(const UModelIndex & index) const;
    void collectProtectedBytes(const UModelIndex & index);
    UINT64 findLastEnds(const size_t first, const size_t last);
    void findProtectedBytes(const size_t first, const size_t last, const UINT64 start, const UINT64 end,
                            std::vector<const ProtectedBytes*> & found) const;
    ByteRanges placesOf(const UModelIndex & index, const UINT32 offset, const UINT32 size) const;
    std::vector<UModelIndex> protectorsOf(const ByteRanges & places) const;
    BuiltBytes asIs(const UModelIndex & index) const;
    BuiltBytes buildItem(const UModelIndex & index);
    BuiltBytes buildReplacement(const UModelIndex & index, const ItemReplacement & replacement);
    BuiltBytes buildPacked(const UModelIndex & index, const BuiltBytes & data);
    BuiltBytes buildSplitPart(const UModelIndex & index, const UINT32 itemBase, const bool isRest) const;
    bool buildItemsIn(const UModelIndex & index, BuiltBytes & data);
    void buildSplitItems(const UModelIndex & index);
    bool wasRight(const UModelIndex & index, const FieldCalculator calculate, const FieldFacts & facts,
                  const UINT64 value) const;
    bool buildFields(const UModelIndex & index, BuiltBytes & item, BuildLogEntry & blocked);
    UByteArray buildAlignmentBytes(const UModelIndex & index, const UINT32 position) const;
    VOLUME_RECORD volumeAround(const UModelIndex & index) const;
    UINT32 startOfFreeSpace(const UModelIndex & volume) const;
    UINT64 statedVolumeLength(const UModelIndex & index) const;
    std::vector<FieldCalculator> fieldsOf(const UModelIndex & index, FieldFacts & facts) const;
    bool hasValidFileState(const UModelIndex & index) const;
    void countItem(const UModelIndex & index, const bool hasItems);
    void addLogEntry(const UModelIndex & index, const UINT8 result, const UString & text,
                     const std::vector<UModelIndex> & causes = std::vector<UModelIndex>());
};

class FfsOperations {
public:
    FfsOperations(TreeModel* treeModel) : model(treeModel) { }
    ~FfsOperations() { };

    std::vector<std::pair<UString, UModelIndex>> getMessages() const { return messagesVector; }
    void clearMessages() { messagesVector.clear(); }

    USTATUS extract(const UModelIndex & index, UString & name, UByteArray & extracted, const UINT8 mode);
    USTATUS replace(const UModelIndex & index, UByteArray & data, const UINT8 mode);

    USTATUS remove(const UModelIndex & index);
    USTATUS rebuild(const UModelIndex & index);

private:
    TreeModel* model;

    std::vector<std::pair<UString, UModelIndex>> messagesVector;

    void msg(const UString & message, const UModelIndex & index = UModelIndex())
    {
        messagesVector.push_back(std::pair<UString, UModelIndex>(message, index));
    }
};

#endif // FFSBUILDER_H
