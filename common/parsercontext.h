/* parsercontext.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the parsers of all formats share: the tree they add items to, the messages, the opened image and the facts
 found in it so far. Each function that parses or verifies a format gets it as its first argument.
 */

#ifndef PARSERCONTEXT_H
#define PARSERCONTEXT_H

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "formats/amd/amd_image.h"
#include "basetypes.h"
#include "iteminfo.h"
#include "messages.h"
#include "records.h"
#include "treemodel.h"
#include "ubytearray.h"
#include "ustring.h"

// Protected range
typedef struct PROTECTED_RANGE_ {
    UINT32 Offset;
    UINT32 Size;
    UINT16 AlgorithmId;
    UINT8 Type;
    UINT8 IbbSet; // Boot Guard 2 can define several IBBs, the ACM measures each set of segments on its own
    UByteArray Hash;
    UModelIndex Source; // The item whose bytes hold the hash, which gets the integrity records
    UINT32 HashOffset;  // Of the hash in these bytes, 0 if it isn't kept. All such items have a header in front
} PROTECTED_RANGE;

#define PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB       0x01
#define PROTECTED_RANGE_INTEL_BOOT_GUARD_POST_IBB  0x02
#define PROTECTED_RANGE_INTEL_BOOT_GUARD_OBB       0x03
#define PROTECTED_RANGE_VENDOR_HASH_PHOENIX        0x04
#define PROTECTED_RANGE_VENDOR_HASH_AMI_V1         0x05
#define PROTECTED_RANGE_VENDOR_HASH_AMI_V2         0x06
#define PROTECTED_RANGE_VENDOR_HASH_AMI_V3         0x07
#define PROTECTED_RANGE_VENDOR_HASH_MICROSOFT_PMDA 0x08
#define PROTECTED_RANGE_VENDOR_HASH_INSYDE         0x09
#define PROTECTED_RANGE_INTEL_BOOT_GUARD_BSIS      0x0A

// What is known of the image being parsed. An image inside of another one changes it, and the parse of the outer
// image gets its own state back afterwards. So everything that belongs to one image has its place here
struct ImageState {
    ImageState()
        : imageBase(0),
          protectedRegionsBase(0),
          addressDiff(0x100000000ULL),
          x86SecCoreFound(false),
          intelImageIsCut(false),
          cutFlashEnd(0),
          fitPointer(0),
          fitPointerField(0),
          standardCompression(COMPRESSION_ALGORITHM_UNKNOWN),
          unknownProcessorId(0)
    { }

    UINT32 imageBase;
    UINT64 protectedRegionsBase;
    // What added to an offset in the opened image gives its address, or 4 GB when that isn't known
    UINT64 addressDiff;
    std::vector<std::pair<UModelIndex, UINT64>> indexesAddressDiffs; // Of each bank of an AMD image
    UModelIndex lastVtf;
    std::set<UINT64> vtfEnds; // Of all volume top files outside of compressed data, as a flash can hold copies
    UModelIndex bootBlock;    // Of a coreboot image, when it is what ends at 4 GB
    UModelIndex dxeCore;
    bool x86SecCoreFound;
    // Set when the descriptor of an Intel image puts a region past the end of the image. When that is the BIOS
    // region, its end is the end of the flash, counted from the start of the opened image
    bool intelImageIsCut;
    UINT64 cutFlashEnd;
    UINT32 fitPointer;
    // The item holding the FIT pointer and the pointer's offset in its bytes, for the reference to the FIT
    UModelIndex fitPointerSource;
    UINT32 fitPointerField;
    // EFI 1.1 or Tiano, the one all sections of the image with the standard compression use
    UINT8 standardCompression;
    // The first microcode for a processor that isn't in the list of known ones, and one for Xeon 6
    UModelIndex unknownProcessor;
    UINT32 unknownProcessorId;
    UModelIndex xeon6Microcode;
    // The copies of AMI's capsule header whose signature or hashed ROM layout is too much to hash
    std::vector<UModelIndex> romLayoutsNotHashed;
    AmdImageState amd;
};

// An area of a flash map with its place in the opened image
struct FlashMapArea {
    UINT32 map; // The number of the map in the image
    UINT64 start;
    UINT64 end;
    UString name;
};

// The lists of items kept for later. Each has a name of its own, because a format would silently find nothing if
// it looked for the items of another one by a type that format no longer uses
namespace ItemLists {
enum {
    IntelPfrBlocks,
    DellHashTables,
    DellSistBlocks,
    DellVolumeHashTables,
    HpSignaturePages,
    HpBootBlocks,
    HpCopyTables,
    HpHashTables,
    HpHashTableSignatures,
    VbootBlocks,
    CbfsFileSystems,
    AmiHashedRomLayouts,
    LenovoTcpaBlocks,
    LenovoObbDigests,
    InsydeSbbDigests,
    InsydeFlashDeviceMaps,
    HpRangeTables,
    InsydeStoredHashes,
    IntelFspManifests,
    IntelFspInfoHeaders, // Of FSP-M and FSP-S, whose hashes are in the manifests
    ControllerManifests,
    ControllerFirmware, // Where Intel PFR looks for the hash of its root key
    SignedEneFirmware,
    PcdDatabases, // Their tokens count on from those of another one
    SlicPubkeys,
    SlicMarkers, // Signed by one of the keys
    BiosGuardScripts,
    PpamModules,
    PpamManifests,         // Hold the hashes of the module in their volume
    CseBootPolicies,       // Hold the hashes of the BIOS parts in CSE partitions
    CseObbModules,         // Lie in other partitions than the policy
    CseDefaultFilesHashes, // Extensions of manifests without a module for these files
    CseDefaultFiles,       // Lie in the file system
    PspFiles,              // Signed by keys in other files
    FasrManifests,         // Hold the hashes of volumes
    EfiExecutables,        // PE32 and TE images for the firmware, not for an operating system
    HpVolumeSignatures,    // Verified with a key in the boot volume
    NvarStores,            // Files that can be copies of each other
    HpBootCopySignatures,  // The files with them, verified the same way
    HpVolumeBlocks,        // $HS2, $HCS and $HSS, verified once their volumes are unpacked
};
}

#define MAX_UNPACKED_BLOCKS 16 // Real images hold a few blocks of packed vendor data, crafted ones thousands
#define MAX_VERIFIED_ITEMS  16 // Of a list whose items take long to verify, for the same reason
#define MAX_VERIFIED_SIGNATURES    128 // Real images hold a few dozen
#define MAX_VERIFIED_HASH_FILES    64  // Real images hold a few
#define MAX_CONTROLLER_PUBLIC_KEYS 16 // Real images hold one or two
#define MAX_HASHED_IMAGE_SIZES     16 // How often the size of the image is hashed or searched at most
#define MAX_JOINED_SIZE            ((UINT64)INT32_MAX / 2) // Of a byte array that ranges or modules are joined to

// All packed data of an image can unpack to this much, or to a few times the size of a large image, which is more
// than any real image needs
#define MIN_UNPACKING_BUDGET     ((UINT64)256 * 1024 * 1024)
#define MAX_UNPACKED_IMAGE_SIZES 4

// Each item takes more than a hundred times the memory of an empty section, and packed data can be full of these.
// Real images have fewer than twenty thousand items
#define MAX_ITEMS 250000

#define MAX_PROBED_PSP_ENTRIES 250000 // Real images have a few hundred, each read by several probes

// Malformed images can nest volumes, raw areas and sections deep enough to overflow the stack, while real images
// are about 20 levels deep, so parsing stops well before the stack can run out
#define FFS_PARSER_MAX_NESTING_LEVEL 64

// Bytes of an item, by their offset in it
struct ItemRange {
    UINT32 offset;
    UINT32 size;
};

// A hash or signature that lies in the item it protects: what it covers, and where it lies itself, with its key
struct ItemProtection {
    UINT8 mechanism;
    UINT16 algorithm;
    UINT8 result;
    ItemRange covered;
    ItemRange own;
};

struct ParserContext : public MessageSource {
    explicit ParserContext(TreeModel* treeModel)
        : model(treeModel),
          bruteForce(false),
          pfrRootKeyHashAlgorithm(0),
          firstPassProgress(NULL),
          firstPassProgressOwner(NULL),
          maxItems(MAX_ITEMS),
          itemsStopped(false),
          hashingBudget(0),
          unpackedBlocks(0),
          unpackingBudget(MIN_UNPACKING_BUDGET),
          unpackingStopped(false),
          rangeHashingStopped(false),
          rowBudget(MAX_LISTED_ROWS),
          pspProbeBudget(MAX_PROBED_PSP_ENTRIES),
          verifiedAcms(0),
          verifiedSignatures(0),
          verifiedHashFiles(0),
          verifiedVolumes(0),
          verifiedQualcommImages(0),
          verifiedManifests(0),
          integrityGroups(0)
    { }
    virtual ~ParserContext() { }

    // Forgets what was found in the last image
    void reset(const UByteArray & image);

    TreeModel* model;
    // Brute-force mode. The normal parse keeps the raw file and section bodies it saw, for the brute-force pass to
    // try as images, and that pass keeps the volume facts of the files it finds outside volumes
    bool bruteForce;
    std::vector<UModelIndex> bruteForceImageBodies;
    std::map<const void*, VOLUME_RECORD> bruteForceFileFacts;
    // The Intel and AMD images the brute-force pass found in data of the image. They aren't the platform's
    // layout, so their items get no pins and no CPU addresses
    std::set<const void*> bruteForceImages;
    UByteArray openedImage;
    ImageState imageState;
    UString securityInfo; // The text of the Security tab
    // The public keys of Boot Guard as PEM texts, each with the part it belongs to: ACM, Key Manifest or Boot
    // Policy
    std::vector<std::pair<UString, UByteArray>> bootGuardKeys;
    // The hash of the root key of Intel PFR in Boot Guard's key manifest, empty without one
    UByteArray pfrRootKeyHash;
    UINT16 pfrRootKeyHashAlgorithm;

    // Messages, which MessageSource lets only its own classes add
    using MessageSource::msgError;
    using MessageSource::msgInfo;
    using MessageSource::msgWarning;
    // The number of messages so far, and dropping the ones added after it, for a search whose findings are
    // reported again when they are parsed
    size_t messageCount() const { return messagesVector.size(); }
    void dropMessagesAfter(const size_t count) { messagesVector.resize(count); }
    // Takes over a message of another context for the same tree
    using MessageSource::addMessage;

    // Tells the caller of the parse how far into the image the first pass has got, at an item it reached. The
    // class that runs the parse sets the hook; a context without one, such as a scratch one, reports nothing
    typedef void (*FirstPassProgressHook)(void* owner, const UModelIndex & index);
    FirstPassProgressHook firstPassProgress;
    void* firstPassProgressOwner;
    void reportFirstPassProgress(const UModelIndex & index)
    {
        if (firstPassProgress != NULL)
            firstPassProgress(firstPassProgressOwner, index);
    }

    // The texts of an item and those above it, which a parser changes when it adds items. They are saved and
    // restored around a parser whose items say nothing about the ones around them
    struct AncestorText {
        UModelIndex index;
        UString text;
    };
    std::vector<AncestorText> saveAncestorTexts(const UModelIndex & index) const;
    void restoreAncestorTexts(const std::vector<AncestorText> & states);

    // Whether an item is too deep in the tree for its contents to be parsed, or the tree is full, with a warning
    // when it is
    bool nestedTooDeep(const UModelIndex & index);
    // Whether an image may have as many items more, which go into the one given. A warning at the first item whose
    // contents don't fit, and nothing fits after it
    bool hasRoomForItems(const size_t count, const UModelIndex & index);
    bool hasMaxItems(const UModelIndex & index) { return !hasRoomForItems(1, index); }
    size_t maxItems;
    bool itemsStopped;

    // Keeps an item in one of the ItemLists, which a format goes through once the image is parsed
    void verifyLater(const UINT8 list, const UModelIndex & index);
    std::map<UINT8, std::vector<UModelIndex>> itemsToVerify; // By list
    // Items with the results of their own hashes. They share packed data that mixes their bytes, so the hash of
    // each one covers the bytes of all
    std::vector<std::pair<UModelIndex, UINT8>> ownResults;
    // Items with a signature by a key that nothing valid vouches for, with the result of the hash of that key.
    // Their signatures don't protect the hashes in them
    std::vector<std::pair<UModelIndex, UINT8>> untrustedSignatures;
    // Keeps a public key of controller firmware that HP's signed ranges may need, once for all copies of it
    void addControllerKey(const std::string & key, const UModelIndex & index);
    std::vector<std::pair<std::string, UModelIndex>> controllerKeys;
    // Asked before that many bytes are hashed or searched. All formats share one limit, so that a crafted image
    // with many entries for the same data can't multiply the work; returns false once it is reached
    bool takeHashingBudget(const UINT64 size);
    // The same for parts of the image that are joined to hash them, whose sum a table can state
    bool mayHashJoined(const UINT64 size) { return size <= MAX_JOINED_SIZE && takeHashingBudget(size); }
    UINT64 hashingBudget;

    // The blocks of packed vendor data of one image that are unpacked, 16 at most. Returns whether the item may be
    // one more, with a message at the first one that may not
    bool mayUnpack(const UModelIndex & index);
    UINT32 unpackedBlocks;
    // The same for formats with many packed blocks in real images: the size they unpack to is taken from a budget.
    // Asked before unpacked data is kept, and once it was refused nothing else is unpacked
    bool mayUnpack(const UModelIndex & index, const UINT64 unpackedSize);
    UINT64 unpackingBudget;
    bool unpackingStopped;
    bool rangeHashingStopped; // By the same limit
    UINT32 rowBudget;         // The rows that the lists in the infos of one image can still have
    // The entries of AMD directories that probes can still read. The tables a probe reads can overlap, those added
    // to the tree can't
    UINT32 pspProbeBudget;
    UINT32 verifiedAcms;      // Of one image, as each takes an RSA operation
    // Whether one more PKCS#7 signature or signed section of the image can be verified. An image chooses the keys
    // of these, and packed data can hold any number of them
    bool mayVerifySignature();
    UINT32 verifiedSignatures;
    // The same for the hash files of vendors, for whose ranges the tree is searched
    bool mayVerifyHashFile();
    UINT32 verifiedHashFiles;
    UINT32 verifiedVolumes;   // Of one image, as each takes an RSA operation and a hash of the volume
    UINT32 verifiedQualcommImages; // Of one image, as each takes a signature for each of its certificates
    UINT32 verifiedManifests; // Of one image, ME manifests, as each takes an RSA operation
    // Goes on with what another context for the same tree has left of all limits above
    void takeLimitsOf(const ParserContext & other);
    void setUnpackedData(const UModelIndex & index, const UByteArray & unpacked, const UINT8 algorithm);
    // Searches the unpacked data of an item, which becomes a padding below the item if nothing in it is known. A
    // whole PE image becomes an executable below it instead
    void searchUnpackedData(const UModelIndex & index);
    // All three of them
    void parseUnpackedData(const UModelIndex & index, const UByteArray & unpacked, const UINT8 algorithm);

    // The ranges whose hashes the parsers of other formats find, until the second pass knows the addresses
    std::vector<PROTECTED_RANGE> protectedRanges;
    // The hashes of the initial boot block in the boot policy. Only the algorithm, the set and the hash are set
    std::vector<PROTECTED_RANGE> ibbHashes;

    // The address of the first byte of an item, 4 GB or above if none is known
    UINT64 itemAddress(const UModelIndex & index) const;

    // Records why an item must stay at its address, once for each reason and detail; only on items with fixed
    // addresses
    void addPin(const UModelIndex & index, const UINT8 reason, const UINT8 detail = 0);

    // Adds a record while the item has room for it and for the pin that says the rest were left out, which
    // takes the last place; returns false for a record left out
    template <typename T> bool addRecord(const UModelIndex & index, const T & record)
    {
        if (model->recordCount(index) < MAX_ITEM_RECORDS - 1)
            return model->addRecord(index, record);
        dropRecord(index);
        return false;
    }
    void dropRecord(const UModelIndex & index);
    // Records that an item is on a recovery path, once for each reason; never in an image found in a file
    void addRecoveryPath(const UModelIndex & index, const UINT8 reason);
    // Records a field of the source item that holds a reference, marked not found when it leads to no item
    bool addReference(const UModelIndex & source, const UINT32 field, const UINT8 width, const UINT64 value,
                      const UINT8 encoding, const UINT8 purpose = ReferencePurposes::Unnamed);
    bool addReference(const UModelIndex & source, REFERENCE_RECORD reference);
    // References by address found in the first pass resolve only once the image's place in the address space is
    // known, so they are added to their items after the second pass
    void deferReference(const UModelIndex & source, const UINT32 field, const UINT8 width, const UINT64 value,
                        const UINT8 encoding);
    // How tables in an item give addresses: those in an AMD image are where the PSP reads the flash, as in its
    // directories, all others are physical addresses
    UINT8 addressEncoding(const UModelIndex & index) const;
    // A 32-bit offset from the start of the flash leads to an item only in an AMD image, where the PSP's
    // addresses are such offsets too. Elsewhere the opened image needn't start where the flash does
    void deferFlashOffsetReference(const UModelIndex & source, const UINT32 field, const UINT32 offset);
    std::vector<std::pair<UModelIndex, REFERENCE_RECORD>> deferredReferences;
    std::set<const void*> referencedItems; // Those a reference leads to
    // The names of the areas in the flash maps of the opened image, each by the offset in the image from which on
    // it is the innermost one, up to the next offset. The name is empty where there is no area
    std::map<UINT32, UString> flashAreas;
    // All areas of these maps, in the order of each map
    std::vector<FlashMapArea> flashMapAreas;
    // The name of the area at an offset in the opened image, and where the next one starts, UINT32_MAX without one
    UString flashAreaAt(const UINT32 offset, UINT32 & end) const;
    std::vector<std::pair<UModelIndex, UString>> builtModules; // With the names in their build paths
    // Records a range of image bytes a check covers on the item holding its hash or signature. That item can lie
    // in decompressed data, the bytes can't
    void addIntegrity(const UModelIndex & source, const UINT8 mechanism, const UINT16 algorithm,
                      const UINT8 result, const UINT32 group, const UINT32 offset, const UINT32 size);
    // Records a hash or signature that fits no data of the image, or doesn't say what it covers. It is a check
    // without a range, and one that is right can't be among them
    void addUnplacedHash(const UModelIndex & source, const UINT8 mechanism, const UINT16 algorithm,
                         const UINT8 result);
    // Tells of each item of a list behind the first ones, which are all that get verified, that its hashes or
    // signatures aren't. The label is the one of their results, and the names say what there are too many of.
    // Without a mechanism they get no record
    void leaveUnverified(const std::vector<UModelIndex> & items, const size_t verified, const char* label,
                         const char* names, const UINT8 mechanism = 0, const UINT16 algorithm = 0);
    // Records the bytes from start to end that the signature with the records of the last group can't cover, as
    // they hold its key and the signature itself
    void addSignatureBlock(const UModelIndex & source, const UINT32 start, const UINT32 end);
    // Records where the hash with a group of integrity records is stored in an item, and how
    void addStoredHash(const UModelIndex & holder, const UINT32 group, const UINT16 algorithm, const UINT32 offset,
                       const UINT8 form = StoredHashForms::Plain);
    // Records both for a hash or signature in the item itself. One in decompressed data gets no record
    void addOwnProtection(const UModelIndex & item, const ItemProtection & protection);
    // The number of the last group of integrity records
    UINT32 integrityGroups;
};

#endif // PARSERCONTEXT_H
