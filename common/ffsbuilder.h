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
#include "cbfslayout.h"
#include "compression/packing.h"
#include "formats/coreboot/coreboot_cbfs.h"
#include "records.h"
#include "ubytearray.h"
#include "ustring.h"
#include "ffsparser.h"
#include "itemplaces.h"
#include "messages.h"
#include "microcodelayout.h"
#include "protectedranges.h"
#include "renewedhashes.h"
#include "treemodel.h"
#include "volumelayout.h"
#include "volumeversion.h"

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
    Packed = 7,    // Unpacked data with a change in it, packed into the place of the old data
    Moved = 8,     // A file that gave room to another one
    Grown = 9,     // A volume that got more blocks, a file or section that got more room for its microcode, or a
                   // compressed BIOS binary that took some of the empty bytes behind it
    Linked = 10,   // Code that runs in place and moved, linked for its new address
    Inserted = 11,
    Removed = 12,
    NotLinked = 13,   // New code that can't run in its place, as it can't be linked for it
    Unaligned = 14,   // New code that is linked for its place, but asks for more alignment than that has
    Renewed = 15,     // A hash that no signature covers, calculated anew over a change
    Passed = 16,      // A file that is on the other side of one that has to stay now. That one is the cause. For a
                      // new file, the volume stands for it
    Reordered = 17,   // A volume whose drivers got another order
    Widened = 18,     // Data packed with a larger LZMA window than before
    Shrunk = 19,      // A compressed BIOS binary that left more empty bytes behind it, or a CBFS that has another
                      // empty file
    OtherHeader = 20, // A section or file with a longer or shorter header than before, or the filler in front of
                      // one, which has other bytes for that
    NewVersion = 21,  // A volume that is one of version 3 of the file system now
    Stays = 22,  // From here on it isn't what the build did, but what it decided on the way and why: an item that
                 // has to stay where it is
    Tried = 23,  // What a build tried, and how far that led
    Failed = 24, // Why there is no image
    Unchanged = 25 // A field over a change that has the value it had
};
}

// Whether an entry of the log tells what a build decided on the way, and not what is other than before
inline bool isDecision(const UINT8 result)
{
    return result >= BuildResults::Stays;
}

// Other bytes for an item, or only for its body
struct ItemReplacement {
    UModelIndex index;
    UByteArray bytes;
    bool isBody;
};

// Where a new file or section goes
namespace InsertPlaces {
enum : UINT8 {
    Before = 1,
    Behind = 2,
    Into = 3 // Behind the last section, or in front of the free space or the last large room of a volume
};
}

// A file or section that the tree doesn't have
struct ItemInsertion {
    UModelIndex index;
    UINT8 place;
    UByteArray bytes; // All of it. Its sizes and checksums are calculated anew
};

// What one build changes. All indexes are those of the tree as it is
struct ItemChanges {
    std::vector<ItemReplacement> replacements;
    std::vector<ItemInsertion> insertions;
    std::vector<UModelIndex> removals;
    std::vector<UModelIndex> kept; // Items that must not move, though nothing in the image counts on their place
    // Volumes that get new data with a section of 16 MB or more in packed data, which only a parser finds there
    std::vector<UModelIndex> largeDataIn;
};

// Why items can't be changed
namespace ReplaceErrors {
enum : UINT8 {
    None = 0,
    NoSuchItem = 1,      // Or it is in no item that is built
    OtherSize = 2,       // The item can't have another size, as the one around it can't move what follows
    Overlapping = 3,     // With another replacement, so that one of them would be lost
    ItemsDontFill = 4,   // An item above can't be built from the items in it
    NotPackable = 5,     // An item above has data in a compression that nothing packs
    NoRoom = 6,          // A volume above has too little room, and can't grow
    SizeTooLarge = 7,    // The size of an item above doesn't fit into its header
    PlacesChange = 8,    // Items move anew each time the code in them is linked for its new place
    NotPlaceable = 9,    // Only files of a volume and sections can be inserted and removed, and only whole ones
    HasToStay = 10,      // An item would move in its file, or with it, and something counts on its place
    LinkedTwoWays = 11,  // The code of a volume is linked in more than one way, and nothing tells which one new
                         // code needs. The item in the way is code linked in another way than most
    OtherBootBlock = 12, // A microcode update would get into another one of the blocks that a top swap exchanges
    OtherUnpackedSize =
        13,                // A new compressed BIOS binary has more or less data in it than the old one, or that of
                           // a coreboot file is too large for its memory
    OverwritesItself = 14, // A stage of coreboot has too little memory to be unpacked over itself
    UnusableStream = 15,   // New packed data for coreboot that its unpacker doesn't support
    NeedsVersion3 = 16     // An item gets too large for a volume of version 2 of the file system, and that can't
                           // become one of version 3. The item in the way tells why
};
}

// What became of a build, and the item an error is about
struct ReplaceResult {
    UINT8 error;
    UModelIndex index;
    UINT32 missing;        // How many bytes of room are too few
    UModelIndex blockedBy; // The item that is in the way, such as one that has to stay, if it isn't the end
    UINT32 largest;        // No microcode update larger than this fits. A smaller one can still lack room for the
                           // file around it. 0 if it isn't known
    bool hasOtherOrders;   // Whether files were allowed to lie in another order, and that didn't help
};

// A line of the build log: an item, what is said about it, and the items that are the reason for it: the one that
// changed the bytes of a checksum, or those whose hashes and signatures cover a field
struct BuildLogEntry {
    UModelIndex index;
    UINT8 result;
    UString text;
    std::vector<UModelIndex> causes;
    ByteRanges written; // The bytes of a changed field or new item in the image, none for one in unpacked data
    UINT32 packedSize;  // Of all of an item whose data was packed again, 0 in every other line
};

// A volume whose files aren't in the order they were
struct OtherOrder {
    UModelIndex volume;
    bool hasNewStartOrder; // Its drivers got another order
    bool hasPassed;        // Files passed some that have to stay
};

// What a build did to items that no change names, and that a comparison of the trees has to know
struct LoggedChanges {
    std::vector<OtherOrder> otherOrders;
    std::vector<UModelIndex> movedCbfsFiles;
    std::vector<UModelIndex>
        otherHeaders; // Items with a longer or shorter header, and the fillers in front of them
    std::vector<UModelIndex> newVersions; // Volumes that are of version 3 of the file system now
};
LoggedChanges changesIn(const TreeModel & model, const std::vector<BuildLogEntry> & log);

// What a build tries when a volume lacks room, one after the other until it fits. What a step gained is kept
namespace RoomSteps {
enum : UINT8 {
    None = 0,
    Passing = 1, // Let files pass others that have to stay
    Order = 2,   // Pack the drivers in another order
    Window = 3   // Pack the changed data with a larger LZMA window, which not every unpacker may take
};
}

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

    // Builds the image with items replaced, inserted and removed, whatever hashes and signatures cover them. Above
    // a change, only the fields that it gives another value are written, and all else stays as it was, wrong
    // checksums included. An item that is replaced as a whole gets all of its fields calculated. Packed data with
    // a change in it is packed again, into the place it had if it fits. An item of another size moves what follows
    // it in its file and volume, up to the next room. The image keeps its size
    ReplaceResult build(const UModelIndex & root, const ItemChanges & changes, UByteArray & image);
    ReplaceResult replace(const UModelIndex & root, const std::vector<ItemReplacement> & changes,
                          UByteArray & image);
    // Whether the changes fit the items they are for and each other. Nothing is built, so what only a build finds,
    // such as too little room, isn't known
    ReplaceResult check(const UModelIndex & root, const ItemChanges & changes);
    // The error of the first change that doesn't fit its item, without looking through the tree for what else the
    // changes affect
    UINT8 checkAlone(const UModelIndex & root, const ItemChanges & changes);

    // The last step that a build may take when a volume lacks room, all if nothing else is said
    void setLastRoomStep(const UINT8 step) { lastRoomStep = step; }

    // What isn't as it was, each item after the ones in it, with what the build decided in between. It is there
    // for a build that failed, too
    std::vector<BuildLogEntry> log() const { return logEntries; }
    BuildCounts counts() const { return buildCounts; }

private:
    // The bytes of an item built anew, and the first item in it whose fields changed some of them, if any
    struct BuiltBytes {
        UByteArray bytes;
        UModelIndex changed;
        UINT32 usedSpace;      // Of a volume whose files were placed anew, 0 for any other item
        UINT32 unpackedSize;   // Of a section whose data got another size, 0 for any other item
        UINT64 unpackerMemory; // That a section has to state now, 0 for any other item
        UINT32 tailSize;       // Of the bytes behind the body, such as those up to the next file of a CBFS
        UByteArray header;     // Of a payload with segments of other sizes, and of a FIT with other entries

        BuiltBytes() : usedSpace(0), unpackedSize(0), unpackerMemory(0), tailSize(0) { }
    };

    // Bytes of the image that a hash or signature covers, or that are one, and the item that holds it
    struct ProtectedBytes {
        UINT64 start;
        UINT64 end;
        UINT64 lastEnd; // Of all ranges the search has left when it comes to this one
        size_t order;   // In the tree
        UModelIndex holder;
    };

    // How far an item moves, modulo 4 GB
    struct Distance {
        UINT32 inImage;
        UINT32 inVolume;

        Distance() : inImage(0), inVolume(0) { }
    };

    // The value that a reference has to get, as what it leads to moved
    struct NewReference {
        REFERENCE_RECORD reference; // As it was
        UINT64 value;
        UModelIndex cause; // The item whose new size moved the other one

        bool operator==(const NewReference & other) const { return value == other.value && cause == other.cause; }
    };

    // The entry that a FIT gets for a new microcode update, next to that of the update beside it
    struct NewFitEntry {
        UINT8 place; // InsertPlaces::Before or Behind
        UINT64 address;
        size_t newItem; // The number of the update

        bool operator==(const NewFitEntry & other) const
        {
            return address == other.address && newItem == other.newItem;
        }
    };

    // What happens to an entry of a FIT and next to it, as updates come and go
    struct FitEntryChange {
        UModelIndex removedWith; // The update that goes, if any
        std::vector<NewFitEntry> added;

        bool operator==(const FitEntryChange & other) const
        {
            return removedWith == other.removedWith && added == other.added;
        }
    };
    typedef std::map<const void*, FitEntryChange> FitEntryChanges; // By the entry

    // The bytes that a stored hash gets, as something under it changed
    struct NewHash {
        UModelIndex holder;
        UByteArray bytes;
        UINT8 mechanism;
        UModelIndex cause; // The item with the first change under it, as it was
        UString growth;    // How the size changes that follows it in AMI's file, or nothing
    };

    // What the data of a section was packed to in the round before
    struct PackedOnce {
        UByteArray data;
        PackingChoice choice;
        PackedData packed;
    };
    struct PackedBefore {
        UModelIndex index;
        PackedOnce usual;
        PackedOnce widened; // With the largest window, for a section that may have it
        PackedOnce single;  // With only the settings that were best for the old order of its files
    };
    typedef std::map<const void*, PackedBefore> PackedSections;

    // The order that the drivers of a volume get, one of FileOrders
    struct NewOrder {
        UModelIndex volume;
        UINT8 order;
    };
    typedef std::map<const void*, NewOrder> NewOrders; // By the volume

    // What the rounds of a build start from
    struct BuildStart {
        std::set<const void*> changedItems;
        std::vector<UINT32> newPlaces;
    };

    // What a build ended with, for one that failed
    struct BuildEnd {
        ReplaceResult failure;
        std::vector<BuildLogEntry> log;
        BuildCounts counts;
    };

    // The search for room in a volume, step by step
    struct RoomSearch {
        UModelIndex root;
        BuildStart start;
        BuildEnd best;   // Of the build that lacked the fewest bytes so far in the volume that lacks room now
        BuildEnd fewest; // The same for all volumes that lacked room
        std::vector<BuildLogEntry> steps;
        std::set<const void*> withOtherOrders; // Volumes that lacked room in every other order that was tried
    };

    // A file that has no room in its part of a CBFS and goes into another one
    struct MovedCbfsFile {
        UModelIndex index;
        UModelIndex part;
        std::vector<UModelIndex> fullParts; // Those without room for it
        UByteArray bytes;                   // As it was built last
        UModelIndex changed;                // The change in it
    };

    const TreeModel* model;
    UINT8 lastRoomStep;
    std::vector<ProtectedBytes> protectedBytes;
    std::vector<BuildLogEntry> logEntries;
    BuildCounts buildCounts;
    std::map<UINT32, BuiltBytes> splitData; // The whole data of each split item, by the base of the item
    bool buildsAll;                         // And not only what holds a change
    std::map<const void*, const ItemReplacement*> replacements; // By item
    std::vector<const ItemInsertion*> newItems;
    std::vector<UINT32> newPlaces; // Of the new items, from the start of the item around them, once they are known
    std::map<const void*, std::vector<size_t>> insertions; // The numbers of the new items, by the item they go to
    std::set<const void*> removedItems;
    std::vector<UModelIndex> removedUpdates;  // Those of them that are microcode
    std::set<const void*> changedItems;       // Those replaced, and all that hold bytes of changed ones
    std::map<UINT32, UModelIndex> splitRests; // The items with the rest of split data, by the split item's base
    ReplaceResult failure;                    // The first item above a change that can't be built
    std::map<const void*, UINT32> distances;  // That items move in the one around them, modulo 4 GB
    Distance distance;                        // That the item being built moves
    ItemPlaces places;
    bool hasNewCode; // That has to be linked for its place, and anew when that changes
    std::vector<std::pair<UModelIndex, UModelIndex>> movedUpdates; // With the item whose new size moved them
    std::map<const void*, NewReference> newReferences;             // Of the entries of FITs that lead to them
    FitEntryChanges fitEntryChanges;
    std::map<const void*, std::map<UINT32, NewHash>> newHashes; // By the item that holds them, and the place in it
    PackedSections packedBefore;                                // By the section. Packing takes long
    PackedSections packedReordered;                             // The same for those with files in another order
    std::set<const void*> widenedSections; // That may have a larger window, as a volume lacks room
    std::set<const void*> passingVolumes;  // Whose files may pass those that have to stay, for the same reason
    NewOrders newOrders;                   // For the same reason
    std::map<const void*, PackingChoice> singlePackings; // By the section, while orders are compared
    bool lacksRoomForFiles;                              // Whether that is what made the build fail
    std::vector<MovedCbfsFile> movedCbfsFiles;
    bool hasNewCbfsParts; // Whether one of these goes elsewhere than in the last round, or has other bytes
    std::map<const void*, UINT32> headerGrowths;    // By the item, how much longer its header is, modulo 4 GB
    std::map<const void*, UModelIndex> newVersions; // By the volume that becomes one of version 3, what needs it
    std::set<const void*> largeDataIn;              // Volumes whose new packed data need that version
    std::map<const void*, VersionProblem> versionProblems; // By the volume

    void reset();
    void clearResults();
    UByteArray buildRoot(const UModelIndex & root);
    void buildUntilPlacesStay(const UModelIndex & root, UByteArray & image);
    void buildUntilHashesStay(const UModelIndex & root, UByteArray & image);
    void buildAndCheck(const UModelIndex & root, UByteArray & image);
    void startOver(const BuildStart & start);
    bool widenSectionsIn(const UModelIndex & volume);
    bool letFilesPassIn(const UModelIndex & volume, UString & reason);
    void addStep(RoomSearch & search, const UString & name, const UString & text) const;
    UINT8 buildStep(RoomSearch & search, const UString & name, UByteArray & image);
    void collectPackedDrivers(const UModelIndex & index, const BuildStart & start, const bool isPacked,
                              std::vector<UModelIndex> & volumes) const;
    UINT32 packOnceAround(const UModelIndex & volume, const UModelIndex & around);
    UINT8 reorderVolume(RoomSearch & search, const UModelIndex & volume, UByteArray & image);
    UINT8 reorderVolumes(RoomSearch & search, UByteArray & image);
    UINT8 passFiles(RoomSearch & search, UByteArray & image);
    UINT8 widenWindows(RoomSearch & search, UByteArray & image);
    UINT8 orderOf(const UModelIndex & volume) const;
    bool holdsNewOrder(const UModelIndex & section) const;
    void buildWithMoreRoom(const UModelIndex & root, const BuildStart & start, UByteArray & image);
    bool isInOtherChange(const UModelIndex & index) const;
    void addNewRange(const RenewableHash & hash, const UByteArray & image, NewHash & wanted) const;
    bool markNewHash(const RenewableHash & hash, const UByteArray & oldImage, const UByteArray & image);
    void writeNewHash(const NewHash & hash, const UINT32 offset, const UINT32 place, BuiltBytes & item);
    void writeNewHashes(const UModelIndex & index, BuiltBytes & item);
    void writeDescriptorHashes(const UModelIndex & index, BuiltBytes & item);
    void correctTables(const UModelIndex & index, UByteArray & bytes);
    void checkUnpackedSize(const UModelIndex & index, const UByteArray & bytes);
    void readUnpackedSize(const UModelIndex & index, const UByteArray & data, BuiltBytes & item) const;
    void checkCbfsData(const UModelIndex & index, const UByteArray & data, BuiltBytes & item);
    void checkCbfsStreams(const UModelIndex & index, const std::vector<CbfsStream> & streams,
                          const std::vector<CbfsStream> & before);
    void checkUnpacksInPlace(const UModelIndex & index, const CbfsStream & stream);
    void addTail(const UModelIndex & index, BuiltBytes & item) const;
    void renewCbfsHash(const UModelIndex & index, BuiltBytes & item);
    Distance distanceOf(const UModelIndex & index, const Distance & around) const;
    Distance distanceIn(const UModelIndex & index, const Distance & own) const;
    UINT32 linkDistance(const UModelIndex & index, const Distance & own);
    UINT32 lostCodeAlignment(const UModelIndex & index, const Distance & own);
    bool markMovedCode(const UModelIndex & index, const Distance & around);
    bool markFitEntries();
    bool refuseFitChange(const UModelIndex & update, const UModelIndex & entry, const char* what);
    bool markMovedUpdates();
    bool markNewUpdates();
    bool markRemovedUpdates();
    bool isUpdateWithPlace(const UModelIndex & index) const;
    bool listsEmptyPlace(const UModelIndex & fit, const UINT32 base);
    bool checkUpdateGoes(const UModelIndex & update);
    bool hasFitEntryChanges(const UModelIndex & index) const;
    void addFitEntries(const UModelIndex & entry, const UINT8 place, std::vector<UByteArray> & entries);
    void buildFitBody(const UModelIndex & index, BuiltBytes & data);
    bool checkNewVolume(const UModelIndex & index, const ItemReplacement & replacement, const Distance & around);
    bool checkPlaces(const UModelIndex & index, const Distance & around, const UModelIndex & moved,
                     const bool isInCore);
    void setDistance(const UModelIndex & index, const UINT32 from, const UINT32 to);
    UINT32 headerGrowthOf(const UModelIndex & index) const;
    UINT8 versionOf(const UModelIndex & volume) const;
    bool getsOldLargeFile(const UModelIndex & volume) const;
    void collectChangingCores(const UModelIndex & index, std::set<const void*> & cores) const;
    bool getVersion3(const UModelIndex & index, const UModelIndex & volume, const bool isNew);
    UModelIndex fillerInFrontOf(const UModelIndex & section, const UINT32 room) const;
    bool fitHeader(const UModelIndex & index, const bool isWhole, BuiltBytes & item);
    bool fitNewHeader(const UModelIndex & index, const UModelIndex & volume, const bool isFile, UByteArray & item);
    UByteArray partBeforeHeader(const std::vector<VolumePart> & parts, const size_t part);
    void linkCode(const UModelIndex & index, BuiltBytes & item);
    void linkNewCode(const UModelIndex & index, const UModelIndex & holder, const UINT32 place, const bool isFile,
                     UByteArray & item);
    void setFailure(const UINT8 error, const UModelIndex & index, const UString & text, const UINT32 missing = 0,
                    const UModelIndex & blockedBy = UModelIndex());
    void logPassed(const UModelIndex & index, const std::vector<VolumePart> & parts, const VolumeLayout & layout);
    void logLayout(const UModelIndex & index, const std::vector<VolumePart> & parts, const VolumeLayout & layout);
    void logWindow(const UModelIndex & index, const UINT32 window, const UINT32 oldWindow,
                   const UModelIndex & changed);
    void logPacking(const UModelIndex & index, const PackedData & packed, const UString & window = UString());
    bool isInBuild(const UModelIndex & root, const UModelIndex & index) const;
    ReplaceResult collectItems(const UModelIndex & root, const ItemChanges & changes,
                               std::vector<UModelIndex> & changed);
    ReplaceResult collectChanges(const UModelIndex & root, const ItemChanges & changes);
    UINT8 checkReplacement(const UModelIndex & root, const ItemReplacement & change);
    UINT8 checkInsertion(const UModelIndex & root, const ItemInsertion & insertion);
    UINT8 checkKept(const UModelIndex & root, const UModelIndex & index) const;
    UINT8 checkRemoval(const UModelIndex & root, const UModelIndex & index);
    bool holdsFiles(const UModelIndex & index) const;
    bool isPastFiles(const UModelIndex & index) const;
    bool holdsSections(const UModelIndex & index) const;
    bool isOtherwiseChanged(const UModelIndex & index) const;
    void collectSplitRests(const UModelIndex & index);
    bool markHolders(const UModelIndex & index);
    const ItemReplacement* replacementOf(const UModelIndex & index) const;
    void collectProtectedBytes(const UModelIndex & index);
    UINT64 findLastEnds(const size_t first, const size_t last);
    void findProtectedBytes(const size_t first, const size_t last, const UINT64 start, const UINT64 end,
                            std::vector<const ProtectedBytes*> & found) const;
    std::vector<UModelIndex> protectorsOf(const ByteRanges & places) const;
    BuiltBytes asIs(const UModelIndex & index) const;
    void makeVersion3(const UModelIndex & index, BuiltBytes & item);
    BuiltBytes buildItem(const UModelIndex & index);
    BuiltBytes buildChanged(const UModelIndex & index);
    BuiltBytes buildFitEntry(const UModelIndex & index, const NewReference & change);
    BuiltBytes buildReplacement(const UModelIndex & index, const ItemReplacement & replacement);
    const PackedData & packOnce(const UModelIndex & index, const UByteArray & data, const PackingChoice & choice,
                                PackedOnce & before) const;
    const PackedData & packSection(const UModelIndex & index, const BuiltBytes & data);
    BuiltBytes buildPacked(const UModelIndex & index, const BuiltBytes & data);
    BuiltBytes buildSplitPart(const UModelIndex & index, const UINT32 itemBase, const bool isRest) const;
    bool buildItemsIn(const UModelIndex & index, BuiltBytes & data);
    bool insertItems(const UModelIndex & index, const UINT8 place, std::vector<VolumePart> & parts);
    bool insertInto(const UModelIndex & index, std::vector<VolumePart> & parts);
    bool insertsBetween(const UModelIndex & first, const UModelIndex & second) const;
    UByteArray buildNewItem(const UModelIndex & index, const UModelIndex & holder, const size_t number);
    bool placeFiles(const UModelIndex & index, const std::vector<VolumePart> & parts, BuiltBytes & data);
    bool canJoin(const UModelIndex & index, const std::vector<VolumePart> & parts, const size_t part) const;
    void refuseSizes(const std::vector<VolumePart> & parts, const std::vector<size_t> & stuck);
    bool joinItems(const UModelIndex & index, const std::vector<VolumePart> & parts, BuiltBytes & data);
    bool joinSegments(const UModelIndex & index, const std::vector<VolumePart> & parts, BuiltBytes & data);
    UString reasonToStayInCbfs(const VolumePart & part);
    MovedCbfsFile* movedCbfsFile(const UModelIndex & file);
    CbfsPart cbfsPartOf(const VolumePart & part);
    void addCbfsFilesFromElsewhere(const UModelIndex & system, std::vector<VolumePart> & parts,
                                   std::vector<CbfsPart> & files);
    bool findCbfsPart(const UModelIndex & system, const VolumePart & file, const UModelIndex & changed,
                      UINT32 & missing);
    bool refuseCbfsFile(const VolumePart & file, const UINT32 missing);
    bool movedAway(const UModelIndex & file, const UModelIndex & system);
    void logCbfsPlace(const UModelIndex & file, const UModelIndex & system, const CbfsPlace & place,
                      const UModelIndex & changed);
    bool placeCbfsFiles(const UModelIndex & index, const std::vector<VolumePart> & parts, BuiltBytes & data);
    bool canPlaceMicrocode(const UModelIndex & index, const std::vector<VolumePart> & parts) const;
    void refuseMicrocode(const UModelIndex & index, const MicrocodeLayout & layout, const UINT32 largest);
    bool placeMicrocode(const UModelIndex & index, const std::vector<VolumePart> & parts, BuiltBytes & data);
    bool canUsePaddingBehind(const UModelIndex & index, const std::vector<VolumePart> & parts) const;
    UINT32 roomBehind(const std::vector<VolumePart> & parts, const size_t part, UModelIndex & padding,
                      UModelIndex & blockedBy);
    std::vector<UModelIndex> causesOfSize(const UModelIndex & index) const;
    bool takeBytesBehind(const std::vector<VolumePart> & parts, const size_t part);
    bool usePaddingBehind(const std::vector<VolumePart> & parts, BuiltBytes & data);
    void buildSplitItems(const UModelIndex & index);
    bool hadField(const UModelIndex & index, const FieldCalculator calculate, const FieldFacts & facts) const;
    bool wasRight(const UModelIndex & index, const FieldCalculator calculate, const FieldFacts & facts,
                  const UINT64 value) const;
    bool buildFields(const UModelIndex & index, BuiltBytes & item, BuildLogEntry & blocked);
    UByteArray buildAlignmentBytes(const UModelIndex & index, const UINT32 position) const;
    VOLUME_RECORD volumeAround(const UModelIndex & index) const;
    UINT32 startOfFreeSpace(const UModelIndex & volume) const;
    UINT64 statedVolumeLength(const UModelIndex & index) const;
    std::vector<FieldCalculator> fieldsOf(const UModelIndex & index, FieldFacts & facts) const;
    void addBuiltFacts(const UModelIndex & index, const BuiltBytes & item, FieldFacts & facts) const;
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
