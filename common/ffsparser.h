/* ffsparser.h

Copyright (c) 2017, LongSoft. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHWARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
*/

#ifndef FFSPARSER_H
#define FFSPARSER_H

#include <map>
#include <set>
#include <string>
#include <vector>

#include "basetypes.h"
#include "ustring.h"
#include "ubytearray.h"
#include "messages.h"
#include "treemodel.h"
#include "intel_microcode.h"
#include "amd_microcode.h"
#include "descriptor.h"
#include "ffs.h"
#include "records.h"
#include "fitparser.h"
#include "fspmanifest.h"
#include "hprangetable.h"

// Region info
typedef struct REGION_INFO_ {
    UINT32 offset = 0;
    UINT32 length = 0;
    UINT32 missing = 0; // bytes past the end of the image
    UINT8 type = 0;
    UByteArray data;
    friend bool operator<(const struct REGION_INFO_ & lhs, const struct REGION_INFO_ & rhs)
    {
        return lhs.offset < rhs.offset;
    }
} REGION_INFO;

// BPDT partition info
typedef struct BPDT_PARTITION_INFO_ {
    BPDT_ENTRY ptEntry = { };
    UINT8 type = 0;
    UModelIndex index;
    friend bool operator<(const struct BPDT_PARTITION_INFO_ & lhs, const struct BPDT_PARTITION_INFO_ & rhs)
    {
        return lhs.ptEntry.Offset < rhs.ptEntry.Offset;
    }
} BPDT_PARTITION_INFO;

// CPD partition info
typedef struct CPD_PARTITION_INFO_ {
    CPD_ENTRY ptEntry = { };
    UINT8 type = 0;
    bool hasMetaData = false;
    UINT32 tableLength = 0; // As the partition table gives it, which is the unpacked size of a Huffman module
    UByteArray attributes;  // The module attributes extension of its metadata
    UModelIndex index;
    friend bool operator<(const struct CPD_PARTITION_INFO_ & lhs, const struct CPD_PARTITION_INFO_ & rhs)
    {
        return lhs.ptEntry.Offset.Offset < rhs.ptEntry.Offset.Offset;
    }
} CPD_PARTITION_INFO;

// One part of a partition that is split over two boot partitions
typedef struct SPLIT_PARTITION_INFO_ {
    UINT32 type = 0;
    bool isFirst = false;
    UModelIndex index;
} SPLIT_PARTITION_INFO;

// Protected range
typedef struct PROTECTED_RANGE_ {
    UINT32 Offset;
    UINT32 Size;
    UINT16 AlgorithmId;
    UINT8 Type;
    UINT8 IbbSet; // Boot Guard 2 can define several IBBs, the ACM measures each set of segments on its own
    UByteArray Hash;
    UModelIndex Source; // The item whose bytes hold the digest, which gets the coverage records
} PROTECTED_RANGE;

// AMD PSP file info
typedef struct PSP_FILE_SPEC_ {
    UINT32 offset;
    UINT32 size;
    UINT32 parent; // parent base
    UString name;
    UINT16 flags;
    UINT8 type;
    UINT8 sub;
    UINT8 inst;
    UINT8 rom;
    UINT8 wr : 1,
        dir : 1,  // false: PSP, true: BIOS
        rst : 1,  // BIOS only
        cpy : 1,  // BIOS only
        ro : 1,   // BIOS only
        comp : 1; // BIOS only
    UINT8 reg;    // BIOS only
    UINT64 dest;  // BIOS only
} PSP_FILE_SPEC;

// AMD embedded firmware structure, to add to the tree once the files of its directories are added
typedef struct AMD_EFS_ITEM_ {
    UINT32 offset;
    UINT32 endOffset;
    UINT64 maxPspOffset;
    UString strippedBy; // The directory table inside the structure that ends it, if there is one
    UString pointers;   // Its firmware and directory pointers as info text, a line each
} AMD_EFS_ITEM;

// AMD PSP file to add to the tree, now or once the volume it is in is parsed
typedef struct PSP_FILE_ITEM_ {
    UINT32 offset;
    UINT32 size;
    UINT32 parent; // parent base
    UINT8 type;
    bool biosDirectory; // the type is a BIOS directory type
    bool compressed;
    UByteArray uncompressed;
    UString name;
    UString text;
    UString info;
    UINT8 subtype; // the directory of the file: PSP, BIOS or both (AnyDirectory)
} PSP_FILE_ITEM;

#define PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB       0x01
#define PROTECTED_RANGE_INTEL_BOOT_GUARD_POST_IBB  0x02
#define PROTECTED_RANGE_INTEL_BOOT_GUARD_OBB       0x03
#define PROTECTED_RANGE_VENDOR_HASH_PHOENIX        0x04
#define PROTECTED_RANGE_VENDOR_HASH_AMI_V1         0x05
#define PROTECTED_RANGE_VENDOR_HASH_AMI_V2         0x06
#define PROTECTED_RANGE_VENDOR_HASH_AMI_V3         0x07
#define PROTECTED_RANGE_VENDOR_HASH_MICROSOFT_PMDA 0x08
#define PROTECTED_RANGE_VENDOR_HASH_INSYDE         0x09
#define PROTECTED_RANGE_VENDOR_SIGNED_HP           0x0A
#define PROTECTED_RANGE_VENDOR_HASH_DELL           0x0B
#define PROTECTED_RANGE_INTEL_PFR                  0x0C

// Malformed images can nest volumes, raw areas and sections deep enough to overflow the stack, while real images
// are about 20 levels deep, so parsing stops well before the stack can run out
#define FFS_PARSER_MAX_NESTING_LEVEL 64

// The pad files of a volume share one GUID or a few, while the image decides how many there are, so a volume
// keeps records for the first GUIDs only and leaves room for its other records
#define MAX_PAD_FILE_GUID_RECORDS 256

// Real images hold up to four Phoenix flash maps, so the parser reads no more of them than this: a crafted image
// could hold millions, each of up to 65535 entries
#define MAX_PHOENIX_FLASH_MAPS 16

struct HpRangeTable;
class FitParser;
class NvramParser;
class MeParser;

class FfsParser : public MessageSource {
public:
    // Constructor and destructor
    FfsParser(TreeModel* treeModel);
    ~FfsParser();

    // Obtain the messages of this parser and the parsers it calls
    std::vector<Message> getMessages() const;

    // Parse firmware image
    USTATUS parse(const UByteArray & buffer);

    // In brute-force mode, parse() also searches the data no parser explained for more structures
    void setBruteForce(const bool enabled) { bruteForce = enabled; }
    bool getBruteForce() const { return bruteForce; }

    // Without the NVRAM, ME and FIT parsers, their data stays whole, and so do raw files and raw sections.
    // UEFIFind turns them off unless a search is deep, as most look for a file, not for a part of it
    void setNvramMeFitParsing(const bool enabled) { nvramMeFitParsing = enabled; }

    // The items the brute-force search found, in the order it found them. Items inside a find are not listed
    // apart, as they open from it
    std::vector<UModelIndex> getBruteForceFinds() const { return bruteForceFinds; }
    // The items the finds bring, the finds and everything parsed inside them
    UINT32 getBruteForceItemCount() const { return bruteForceFound; }
    // For each detector, the most work it did in one leaf, in hundredths of the leaf's size: how close the
    // search came to the budget that stops it, which is what a change to a detector or the budget is tuned by
    std::vector<std::pair<UString, UINT32>> getBruteForceWork() const;

    // Progress of parse(), phase by phase. The callback returns whether to go on, and false stops only the
    // brute-force search, as the tree is whole only once the other phases finish
    enum ParsePhase { ParsePhaseFirstPass = 0, ParsePhaseSecondPass, ParsePhaseBruteForce, ParsePhaseTreeCheck };
    typedef bool (*ParseProgressCallback)(void* context, const UINT8 phase, const UINT64 done, const UINT64 total);
    void setProgressCallback(ParseProgressCallback callback, void* context)
    {
        progressCallback = callback;
        progressContext = context;
    }

    // Obtain parsed FIT table
    std::vector<std::pair<std::vector<UString>, UModelIndex>> getFitTable() const;

    // Obtain Security Info
    UString getSecurityInfo() const;
    // The Boot Guard public keys as PEM texts, each with its kind: ACM, Key Manifest or Boot Policy
    std::vector<std::pair<UString, UByteArray>> getPublicKeys() const;

    // Obtain offset/address difference
    UINT64 getAddressDiff() const { return addressDiff; }
    std::vector<std::pair<UModelIndex, UINT64>> getIndexesAddressDiffs() const { return indexesAddressDiffs; }

    // Output some info to stdout
    void outputInfo(void);

private:
    TreeModel* model;

    FitParser* fitParser;
    NvramParser* nvramParser;
    MeParser* meParser;

    UByteArray openedImage;
    UModelIndex lastVtf;
    bool x86SecCoreFound;
    UINT32 imageBase;
    UINT64 addressDiff;
    // Set when the descriptor of an Intel image puts a region past the end of the image. When that is the BIOS
    // region, its end is the end of the flash, counted from the start of the opened image
    bool intelImageIsCut;
    UINT64 cutFlashEnd;
    UINT32 fitPointer;
    // The item holding the FIT pointer and the pointer's offset in its bytes, for the reference to the FIT
    UModelIndex fitPointerSource;
    UINT32 fitPointerField;
    UINT64 pspMaxOffset;
    UINT32 pspRomSize;
    UINT32 pspSlotBase;
    // Size of the part of the ROM in front of the data parsed, if that is a copy of only its end
    UINT32 pspMissingStart;
    UINT32 pspOutOfRange;
    bool pspInsertAnywhere;
    UINT32 pspDirectoryDepth;
    std::set<UINT32> pspProbedDirectories;
    std::vector<std::pair<UModelIndex, UINT64>> indexesAddressDiffs;
    std::vector<PSP_FILE_SPEC> pspFilesList;
    // The image base and destination of each BIOS image the PSP decompresses before the x86 side starts
    std::vector<std::pair<UINT32, UINT64>> pspBiosImages;
    std::vector<std::pair<UINT32, UINT32>> amdVolumeRanges;
    std::vector<PSP_FILE_ITEM> pspDeferredFiles;
    UString securityInfo;

    std::vector<PROTECTED_RANGE> protectedRanges;
    // HP's signed range tables, and the public keys of the controller firmware that checks them, with its items
    std::vector<UModelIndex> hpRangeTables;
    // Vendor data to check once the image is parsed, with the kind of the check
    std::vector<std::pair<UModelIndex, UINT8>> vendorChecks;
    std::vector<UModelIndex> pfrBlocks; // To check once the image is parsed
    UINT32 unpackedBlocks; // Of vendor data. Bounds the work on crafted images, which can hold thousands of them
    // The boot manifests of Intel's FSP, checked once the addresses are known
    std::vector<UModelIndex> fspManifests;
    std::vector<std::pair<std::string, UModelIndex>> controllerKeys;
    std::vector<UModelIndex> signedEneControllers;
    // IBB digests the Boot Policy Manifest states, with AlgorithmId and Hash set, checked against the IBB ranges
    std::vector<PROTECTED_RANGE> ibbDigests;
    UINT64 protectedRegionsBase;
    UModelIndex dxeCore;
    // The ranges the second pass marked items in, so items the brute-force search finds get the same marking
    std::vector<PROTECTED_RANGE> markedProtectedRanges;

    bool nvramMeFitParsing;

    // Brute-force mode, and the search state parse() resets
    bool bruteForce;
    UINT32 bruteForceFound;
    std::vector<UModelIndex> bruteForceFinds;
    std::vector<UINT32> bruteForceWork;
    ParseProgressCallback progressCallback;
    void* progressContext;
    UINT8 progressPhase;
    UINT64 progressDone;
    UINT64 bruteForceSearched;
    UINT64 bruteForceQueued;
    bool bruteForceStopped;
    bool reportProgress(const UINT8 phase, const UINT64 done, const UINT64 total);
    void reportFirstPassProgress(const UModelIndex & index);
    // The paddings the search adds between its finds hold nothing it knows, so they aren't searched again
    std::set<const void*> bruteForceGaps;
    std::set<const void*> bruteForceImages;
    // Raw file and section bodies the normal parse saw, for the brute-force pass to try as images, and how many
    // of them it tried
    std::vector<UModelIndex> bruteForceImageBodies;
    size_t bruteForceImageBodiesTried;
    std::map<const void*, VOLUME_RECORD> bruteForceFileFacts;

    // First pass
    USTATUS performFirstPass(const UByteArray & imageFile, UModelIndex & index);

    USTATUS parseCapsule(const UByteArray & capsule, const UINT32 localOffset, const UModelIndex & parent,
                         UModelIndex & index);
    USTATUS parseImage(const UByteArray & buffer, const UINT32 localOffset, const UModelIndex & parent,
                       UModelIndex & index);
    USTATUS parseIntelImage(const UByteArray & intelImage, const UINT32 localOffset, const UModelIndex & parent,
                            UModelIndex & index);
    USTATUS parseGenericImage(const UByteArray & intelImage, const UINT32 localOffset, const UModelIndex & parent,
                              UModelIndex & index);

    UString getMeVersionFromPartition(const UByteArray & partition);
    // Leaves the parts of split partitions to a caller that passes a list for them, which joins them at its end
    USTATUS parseBpdtRegion(const UByteArray & region, const UINT32 localOffset, const UINT32 sbpdtOffsetFixup,
                            const UModelIndex & parent, UModelIndex & index, UString & meVersion,
                            std::vector<SPLIT_PARTITION_INFO>* splitPartitions = NULL);
    void parseSplitPartitions(const std::vector<SPLIT_PARTITION_INFO> & parts);
    // The region of a split partition is both its parts, and its items from firstPartSize on go into secondPart
    USTATUS parseCpdRegion(const UByteArray & region, const UINT32 localOffset, const UModelIndex & parent,
                           UModelIndex & index, const UINT32 firstPartSize = UINT32_MAX,
                           const UModelIndex & secondPart = UModelIndex());
    // A file holding one CSE partition, which starts with its CPD
    USTATUS parseCpdFile(const UByteArray & file, const UINT32 localOffset, const UModelIndex & parent,
                         UModelIndex & index);
    void addSplitItemRest(const UModelIndex & index, const UByteArray & whole, const UModelIndex & secondPart);
    USTATUS parseCpdExtensionsArea(const UModelIndex & index, const UINT32 localOffset);
    bool unpackCpdModule(const UModelIndex & index, const CPD_PARTITION_INFO & partition,
                         const CPD_MANIFEST_HEADER & manifest);
    UModelIndex addMeManifest(const UINT32 offset, const UINT8 type, const UINT8 subtype, const UString & name,
                              const UByteArray & header, const UByteArray & body, const UModelIndex & parent);
    bool addUnpackedMeModule(const UModelIndex & index, const UByteArray & unpacked, const UByteArray & hash);
    USTATUS parseCpdExtensionEntries(const UModelIndex & index, const UINT32 type, const bool inMetadata);

    bool nestedTooDeep(const UModelIndex & index);
    bool onlyFreeSpaceIsCutOff(const UByteArray & volume);
    bool volumeFacts(const UModelIndex & index, VOLUME_RECORD & facts) const;
    // Parses the body of the item, or only areaSize bytes of it from areaOffset on
    USTATUS parseRawArea(const UModelIndex & index, const UINT32 areaOffset = 0,
                         const UINT32 areaSize = UINT32_MAX);

    // Older Phoenix firmware, whose files are in volumes without a header. In phoenixvolume.cpp
    bool parsePhoenixFlash(const UModelIndex & index);
    void parsePhoenixVolume(const UModelIndex & index);
    UModelIndex parsePhoenixFileHeader(const UByteArray & volume, const UINT32 offset, const UModelIndex & parent);
    void parsePhoenixDirectory(const UModelIndex & file);
    void parsePhoenixVariables(const UByteArray & range, const UINT32 address, const UINT32 localOffset,
                               const UModelIndex & parent);
    void parsePhoenixBlocks(const UByteArray & range, const UINT32 localOffset, const UModelIndex & parent);
    USTATUS parseVolumeHeader(const UByteArray & volume, const UINT32 localOffset, const UModelIndex & parent,
                              UModelIndex & index);
    USTATUS parseVolumeBody(const UModelIndex & index, const bool probe = false);
    USTATUS parseMicrocodeVolumeBody(const UModelIndex & index);
    bool isZeroGuidMicrocodeVolume(const UByteArray & volume, const UINT16 headerLength);
    USTATUS parseFileHeader(const UByteArray & file, const UINT32 localOffset, const UModelIndex & parent,
                            UModelIndex & index);
    USTATUS parseFileBody(const UModelIndex & index);
    USTATUS parseSectionHeader(const UByteArray & section, const UINT32 localOffset, const UModelIndex & parent,
                               UModelIndex & index, const bool probe = false);
    USTATUS parseSectionBody(const UModelIndex & index);

    USTATUS parseGbeRegion(const UByteArray & gbe, const UINT32 localOffset, const UModelIndex & parent,
                           UModelIndex & index);
    USTATUS parseMeRegion(const UByteArray & me, const UINT32 localOffset, const UModelIndex & parent,
                          UModelIndex & index);
    USTATUS parseOsseRegion(const UByteArray & osse, const UINT32 localOffset, const UModelIndex & parent,
                            UModelIndex & index);
    USTATUS parseImdRegion(const UByteArray & imd, const UINT32 localOffset, const UModelIndex & parent,
                           UModelIndex & index);
    USTATUS parseBiosRegion(const UByteArray & bios, const UINT32 localOffset, const UModelIndex & parent,
                            UModelIndex & index);
    USTATUS parsePdrRegion(const UByteArray & pdr, const UINT32 localOffset, const UModelIndex & parent,
                           UModelIndex & index);
    USTATUS parseDevExp1Region(const UByteArray & devExp1, const UINT32 localOffset, const UModelIndex & parent,
                               UModelIndex & index);
    USTATUS parseGenericRegion(const UINT8 subtype, const UByteArray & region, const UINT32 localOffset,
                               const UModelIndex & parent, UModelIndex & index);

    USTATUS parsePadFileBody(const UModelIndex & index);
    USTATUS parseVolumeNonUefiData(const UByteArray & data, const UINT32 localOffset, const UModelIndex & index);

    USTATUS parseSections(const UByteArray & sections, const UModelIndex & index, const bool probe = false,
                          const UINT32 areaOffset = 0);
    USTATUS parseCommonSectionHeader(const UByteArray & section, const UINT32 localOffset,
                                     const UModelIndex & parent, UModelIndex & index, const bool probe = false);
    USTATUS parseCompressedSectionHeader(const UByteArray & section, const UINT32 localOffset,
                                         const UModelIndex & parent, UModelIndex & index,
                                         const bool probe = false);
    USTATUS parseGuidedSectionHeader(const UByteArray & section, const UINT32 localOffset,
                                     const UModelIndex & parent, UModelIndex & index, const bool probe = false);
    USTATUS parseFreeformGuidedSectionHeader(const UByteArray & section, const UINT32 localOffset,
                                             const UModelIndex & parent, UModelIndex & index,
                                             const bool probe = false);
    USTATUS parseVersionSectionHeader(const UByteArray & section, const UINT32 localOffset,
                                      const UModelIndex & parent, UModelIndex & index, const bool probe = false);
    USTATUS parsePostcodeSectionHeader(const UByteArray & section, const UINT32 localOffset,
                                       const UModelIndex & parent, UModelIndex & index, const bool probe = false);
    USTATUS parsePhoenixCodeReferenceHeader(const UByteArray & section, const UINT32 localOffset,
                                            const UModelIndex & parent, UModelIndex & index, const bool probe);

    USTATUS parseCompressedSectionBody(const UModelIndex & index);
    USTATUS parseGuidedSectionBody(const UModelIndex & index);
    USTATUS parseVersionSectionBody(const UModelIndex & index);
    USTATUS parseDepexSectionBody(const UModelIndex & index);
    USTATUS parseUiSectionBody(const UModelIndex & index);
    USTATUS parseRawSectionBody(const UModelIndex & index);
    USTATUS parseAcpiTableBody(const UModelIndex & index);
    USTATUS parseAcpiTable(const UByteArray & table, const UINT32 localOffset, const UModelIndex & parent,
                           UModelIndex & index);
    USTATUS parsePeImageSectionBody(const UModelIndex & index, const bool probe = false);
    USTATUS parseTeImageSectionBody(const UModelIndex & index, const bool probe = false);
    UModelIndex addExecutableImage(const UByteArray & image, const UINT32 localOffset, const UModelIndex & parent);
    void parseExecutableImage(const UModelIndex & index);
    void noteSecCoreMachine(const UModelIndex & index, const UINT16 machine);

    USTATUS parseAprioriRawSection(const UByteArray & body, UString & parsed);
    USTATUS parseLenvStore(const UByteArray & store, const UINT32 localOffset, const UModelIndex & parent);
    USTATUS parseNsdbStore(const UByteArray & store, const UINT32 localOffset, const UModelIndex & parent);
    USTATUS parseFitTable(const UByteArray & table, const UINT32 localOffset, const UModelIndex & parent);
    USTATUS parseIntelAcm(const UByteArray & acm, const UINT32 localOffset, const UModelIndex & parent);
    USTATUS parseBootGuardManifest(const UByteArray & manifest, const UINT32 localOffset,
                                   const UModelIndex & parent);
    void addControllerKey(const std::string & key, const UModelIndex & index);
    void checkEneSignatures();
    USTATUS parseHpRangeTable(const UByteArray & bytes, const UINT32 localOffset, const UModelIndex & parent);
    void checkHpRangeTables(const UModelIndex & index);
    UString checkHpRangeSignature(const UModelIndex & index, const UModelIndex & item, const HpRangeTable & table,
                                  const UByteArray & bytes, const UINT32 signature, const std::string & key,
                                  const UINT64 imageDiff);
    bool splitHpRange(std::vector<HP_RANGE> & ranges) const;
    bool findHpRangeTableKey(const std::string & signature, const UByteArray & data, const UINT32 version,
                             std::string & key, UString & place) const;
    void parseHpControllerPart(const UByteArray & data, const UModelIndex & part);
    USTATUS parseHpControllerFirmware(const UByteArray & firmware, const UINT32 localOffset,
                                      const UModelIndex & parent);
    USTATUS parsePfrBlock(const UByteArray & block, const UINT32 localOffset, const UModelIndex & parent);
    void parsePfrManifest(const UModelIndex & index);
    void checkPfrBlocks(const UModelIndex & index);
    void checkPfrSignatures(const UModelIndex & item, std::vector<std::pair<UString, UINT32>> & shownKeys);
    void checkPfrRanges(const UModelIndex & index, const UModelIndex & item, UINT64 & sizeLeft);
    USTATUS parseVendorData(const UByteArray & data, const UINT32 localOffset, const UModelIndex & parent);
    void checkVendorData(const UModelIndex & index);
    void checkDellSignature(const UModelIndex & item);
    void checkDellHashTable(const UModelIndex & index, const UModelIndex & item, UINT64 & sizeLeft);
    void checkHpCopies(const UModelIndex & item, UINT64 & sizeLeft);
    void checkInsydeFileHash(const UModelIndex & item, UINT64 & sizeLeft);
    UByteArray openHpSignature(const std::string & signature, UString & keyPlace) const;
    void checkHpSignaturePage(const UModelIndex & index, const UModelIndex & item,
                              std::vector<std::pair<UModelIndex, UByteArray>> & volumes);
    void checkHpBootBlock(const UModelIndex & index, const UModelIndex & item, UINT64 & sizeLeft);
    void addHpSignedRange(const UModelIndex & index, const UModelIndex & item, const UINT32 offset,
                          const UINT32 size, const bool valid);
    void parseInsydeDmiStore(const UByteArray & data, const UModelIndex & index);
    void parseFujitsuPacked(const UByteArray & data, const UModelIndex & index);
    void parseHpBootBlock(const UByteArray & data, const UModelIndex & index);
    bool canUnpackVendorData(const UModelIndex & index);
    bool parseHpBootBlockSection(const UModelIndex & index);
    void parseUnpackedVendorData(const UModelIndex & index);
    void checkFspManifests();
    UString checkFspHash(const UModelIndex & item, const FspComponent & component, const UINT64 itemAddress);
    USTATUS parseControllerFirmware(const UByteArray & firmware, const UINT32 localOffset,
                                    const UModelIndex & parent);
    USTATUS parseHpRomLayout(const UModelIndex & index);
    // The regions HP's ROM layout table names in the bank parsed, as offsets and sizes in it
    std::vector<std::pair<UINT32, UINT32>> hpBankRegions;
    void pspParseHpCopies(const UByteArray & amdImage, const std::vector<std::pair<UINT32, UINT32>> & regions,
                          const std::vector<std::pair<UINT32, UString>> & fetDirectories,
                          const UModelIndex & index);
    // With placeOnly set, the search is for the place of the item behind another one: it gives no messages, and
    // the size it finds can be too large. Searches that go on in the same data share coveredEnd, the end of what a
    // broken option ROM, picture or HP table covers, so they don't read it again
    USTATUS findNextRawAreaItem(const UModelIndex & index, const UByteArray & data, const UINT32 localOffset,
                                UINT8 & nextItemType, UINT32 & nextItemOffset, UINT32 & nextItemSize,
                                UINT32 & nextItemAlternativeSize, const bool placeOnly = false,
                                UINT32* coveredEnd = NULL);
    UINT32 getFileSize(const UByteArray & volume, const UINT32 fileOffset, const UINT8 ffsVersion,
                       const UINT8 revision);
    UINT32 getSectionSize(const UByteArray & file, const UINT32 sectionOffset, const UINT8 ffsVersion);

    USTATUS parseIntelMicrocodeHeader(const UByteArray & store, const UINT32 localOffset,
                                      const UModelIndex & parent, UModelIndex & index);
    bool intelMicrocodeHeaderValid(const INTEL_MICROCODE_HEADER* ucodeHeader);

    USTATUS searchForAmdMicrocode(const UModelIndex & index);
    USTATUS parseAmdMicrocodeHeader(const UByteArray & store, const UINT32 localOffset, const UModelIndex & parent,
                                    UModelIndex & index);
    bool amdMicrocodeHeaderValid(const AMD_MICROCODE_HEADER* ucodeHeader);

    USTATUS parseVendorHashFile(const UByteArray & fileGuid, const UModelIndex & index);

    // AMD specific
    UString pspFileName(const UINT8 type);
    UString biosFileName(const UINT8 type);
    UINT32 pspFileOffset(const UByteArray & amdImage, const UINT32 dirOffset, const UINT32 slotBase,
                         const UINT8 dirMode, const UINT32 size, const AMD_ADDRESS_ADDRESSMODE & location);
    UINT32 pspDirectoryOffset(const UByteArray & amdImage, const UINT32 address);
    USTATUS decompressBios(const UByteArray & fileImage, UByteArray & decompressed);
    USTATUS pspParseISHDirectory(const UByteArray & amdImage, const UINT32 offset, const UModelIndex & parent,
                                 UModelIndex & index, const bool probe = false);
    USTATUS pspParseComboEntries(const UByteArray & amdImage, const UINT32 offset, const UINT32 headerSize,
                                 const UINT32 numEntries, const UModelIndex & parent, const bool probe = false);
    USTATUS pspParseBIOSEntries(const UByteArray & amdImage, const UINT32 offset, const UINT32 headerSize,
                                const UINT32 numEntries, const UModelIndex & parent, const bool probe = false);
    USTATUS pspParsePSPEntries(const UByteArray & amdImage, const UINT32 offset, const UINT32 headerSize,
                               const UINT32 numEntries, const UModelIndex & parent, const bool probe = false);

    USTATUS pspParseDirectory(const UByteArray & amdImage, const UINT32 offset,
                              const Subtypes::DirectorySubtypes expected, const UModelIndex & parent,
                              UModelIndex & index, const bool probe = false);
    USTATUS pspParseEFStructure(const UByteArray & amdImage, const UINT32 offset, const UModelIndex & parent,
                                UModelIndex & index);
    USTATUS pspParseEFSDirectories(const UByteArray & amdImage, const UINT32 offset, const UModelIndex & parent,
                                   UModelIndex & index, AMD_EFS_ITEM & efs, const bool probe = false);
    void pspAddListedFiles(const UByteArray & amdImage, const UModelIndex & index);
    void pspAddEFSTable(const UByteArray & amdImage, const AMD_EFS_ITEM & efs, const UModelIndex & index);
    void pspParseUnnamedDirectories(const UByteArray & amdImage, const UModelIndex & index);
    USTATUS parseAmdFlashEnd(const UByteArray & image, const UINT32 localOffset, const UModelIndex & parent,
                             UModelIndex & index);
    USTATUS parseAMDImage(const UByteArray & amdImage, const UINT32 localOffset, const UModelIndex & parent,
                          UModelIndex & index, const bool wholeBody = false);
    bool amdRomAt(const UByteArray & image, const UINT32 efsOffset);
    static bool amdEfsMayPointToDirectory(const UByteArray & image, const UINT32 start, const UINT32 span,
                                          const UINT32 efsOffset, const bool validChecksum = false);
    // The offsets from the start of a ROM the PSP looks for an embedded firmware structure at
    static const UINT32 amdEfsOffsets[8];
    bool isAmdContainer(const UModelIndex & index) const;
    USTATUS parseAmdRawAreas(const UModelIndex & index, const bool recursive = true);
    void parseGaps(const UModelIndex & index, const bool rawArea, const bool recursive);
    void parseGap(const UModelIndex & index, const UINT32 areaOffset, const UINT32 areaSize,
                  const UModelIndex & before, const bool rawArea);
    void findAmdVolumes(const UByteArray & bankImage, const UModelIndex & bankIndex);
    bool inAmdVolume(const UINT32 offset, const UINT32 size) const;
    USTATUS pspAddFile(const UByteArray & amdImage, const PSP_FILE_ITEM & file, const UModelIndex & index,
                       UModelIndex & fileIndex);
    void pspAddDeferredFiles(const UByteArray & amdImage, const UModelIndex & index);
    void pspParseFile(const UByteArray & amdImage, const PSP_FILE_ITEM & file, const UModelIndex & fileIndex);
    void pspAddFileParts(const UByteArray & data, const PSP_FILE_ITEM & file, const UModelIndex & fileIndex);
    bool pspNextUnlistedFile(const UByteArray & data, const UINT32 dataOffset, const UINT32 start,
                             PSP_FILE_ITEM & file);
    void addRawAreaPadding(const UINT32 offset, const UByteArray & data, const UModelIndex & index);

    // Brute-force search, in ffsbruteforce.cpp
    enum BruteForceDetector {
        BfRawAreaItem,
        BfIntelImage,
        BfAmdImage,
        BfFptStore,
        BfCpdStore,
        BfNvarStore,
        BfAcpiTable,
        BfExecutable,
        BfFfsFiles,
        BfSections,
        BfDetectorCount
    };
    // A find cut short by the end of its leaf has the size that is there, and the bytes it lacks in cutSize
    struct BruteForceFind {
        UINT8 detector;
        UINT32 offset;
        UINT32 size;
        UINT32 cutSize;
    };
    // The next item the raw-area scanner finds in a leaf, which holds until the search gets past it
    struct BruteForceRawHit {
        bool valid;
        UINT8 type;
        UINT32 offset;
        UINT32 size;
        UINT32 altSize;
        UINT32 coveredEnd;
    };
    // The fixed flag and text of an item above a find, which the find leaves as the normal parse set them
    struct AncestorState {
        UModelIndex index;
        bool fixed;
        UString text;
    };
    USTATUS performBruteForcePass(const UModelIndex & root);
    void bruteForceSearch(const UModelIndex & root);
    void bruteForceJoinCutAreas(const UModelIndex & index);
    bool bruteForceSearchable(const UModelIndex & index) const;
    void collectBruteForceLeaves(const UModelIndex & index, std::vector<UModelIndex> & leaves) const;
    void bruteForceSearchLeaf(const UModelIndex & leaf, FfsParser & scanner, std::vector<UModelIndex> & found);
    // What the search reads from a leaf once: the kinds of candidate that may start at each offset, running byte
    // sums for the checksums of files, and the facts of the volume it is in. The search marks where no run of
    // sections starts, and counts down the bytes each detector may still parse candidates over
    struct BruteForceLeafIndex {
        bool ownImageAtStart;
        std::vector<UINT8> starts;
        std::vector<UINT8> sums;
        VOLUME_RECORD facts;
        std::vector<bool> noSections;
        UINT64 work[BfDetectorCount];
        UINT32 workOutAt[BfDetectorCount];
    };
    static void bruteForceIndexLeaf(const UByteArray & data, BruteForceLeafIndex & leafIndex);
    static bool bruteForceSpend(BruteForceLeafIndex & leafIndex, const UINT8 detector, const UINT32 offset,
                                const UINT64 bytes);
    static const char* bruteForceDetectorName(const UINT8 detector);
    bool bruteForceDetectAt(FfsParser & scanner, const UByteArray & data, const UINT32 offset,
                            BruteForceLeafIndex & leafIndex, BruteForceRawHit & rawHit, BruteForceFind & find);
    bool bruteForceRawAreaItemAt(FfsParser & scanner, const UByteArray & data, const UINT32 offset,
                                 BruteForceLeafIndex & leafIndex, BruteForceRawHit & rawHit,
                                 BruteForceFind & find);
    bool bruteForceIntelImageAt(const UByteArray & data, const UINT32 offset, BruteForceLeafIndex & leafIndex,
                                BruteForceFind & find);
    bool bruteForceAmdImageAt(const UByteArray & data, const UINT32 offset, BruteForceLeafIndex & leafIndex,
                              BruteForceFind & find);
    bool bruteForceMeStoreAt(const UINT8 detector, const UByteArray & data, const UINT32 offset,
                             BruteForceLeafIndex & leafIndex, BruteForceFind & find);
    bool bruteForceNvarStoreAt(const UByteArray & data, const UINT32 offset, BruteForceLeafIndex & leafIndex,
                               BruteForceFind & find);
    static bool bruteForceAcpiTableAt(const UByteArray & data, const std::vector<UINT8> & sums,
                                      const UINT32 offset, BruteForceFind & find);
    static bool bruteForceExecutableAt(const UByteArray & data, const UINT32 offset,
                                       BruteForceLeafIndex & leafIndex, BruteForceFind & find);
    void bruteForceAddExecutable(const UModelIndex & leaf, const BruteForceFind & find);
    static bool bruteForceSectionsAt(const UByteArray & data, const UINT32 offset, BruteForceLeafIndex & leafIndex,
                                     BruteForceFind & find);
    static bool bruteForceSectionValid(const UByteArray & data, const UINT32 offset, const UINT32 size,
                                       const UINT32 headerSize, BruteForceLeafIndex & leafIndex);
    bool bruteForceRawItemValid(FfsParser & scanner, const UByteArray & candidate, const BruteForceRawHit & hit);
    void bruteForceAddFind(const UModelIndex & leaf, const BruteForceFind & find,
                           std::vector<UModelIndex> & found);
    void bruteForceAddCutVolume(const UModelIndex & leaf, const BruteForceFind & find);
    void bruteForceAddFfsRun(const UModelIndex & leaf, const BruteForceFind & find);
    void bruteForceRecordFind(const UModelIndex & index);
    void bruteForceParseImageBodies();
    std::vector<AncestorState> saveAncestorStates(const UModelIndex & index) const;
    void restoreAncestorStates(const std::vector<AncestorState> & states);
    bool bruteForceRemoved(const UModelIndex & index) const;
    USTATUS bruteForceParseBodyAsImage(const UModelIndex & index, UModelIndex & imageIndex);
    enum NestedImageKind { NestedIntelImage, NestedAmdImage, NestedAmdFlashEnd };
    USTATUS parseNestedImage(const NestedImageKind kind, const UByteArray & image, const UINT32 localOffset,
                             const UModelIndex & parent, UModelIndex & imageIndex);

    // Second pass
    USTATUS performSecondPass(const UModelIndex & index);
    void verifyParserInvariants(const UByteArray & buffer);
    USTATUS addInfoRecursive(const UModelIndex & index, bool enableCpuAddresses = false,
                             bool cpuAddressesAllowed = true);
    USTATUS checkImageBases(const UModelIndex & index, const UINT64 diff);
    void findImagesWithBases(const UModelIndex & index, const UINT64 diff, std::vector<UModelIndex> & teImages);

    // Records why an item must stay at its address, once for each reason and detail; only on items with fixed
    // addresses
    void addPin(const UModelIndex & index, const UINT8 reason, const UINT8 detail = 0);
    // Records that an item is on a recovery path, once for each reason; never in an image found in a file
    void addRecoveryPath(const UModelIndex & index, const UINT8 reason);
    void addPlacementRecords(const UModelIndex & index);
    // Records which volumes with files are copies of each other, and says so in their info
    void findVolumeCopies(const UModelIndex & index);
    void addVolumeCopy(const UModelIndex & volume, const UINT32 base, const bool relocated);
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
    // Records a range of image bytes a check covers on the item holding its digest or signature; a digest in
    // decompressed data has no place in the image a builder could update, so it gets none and a message
    void addCoverage(const UModelIndex & source, const UINT8 check, const UINT16 algorithm, const UINT8 verdict,
                     const UINT32 group, const UINT32 offset, const UINT32 size);
    // The number of the last group of coverage records, and the sources in decompressed data already reported
    UINT32 coverageGroups;
    std::set<const void*> coverageRefusedSources;
    // Records a field of the source item that holds a reference, marked not found when it leads to no item
    bool addReference(const UModelIndex & source, const UINT32 field, const UINT8 width, const UINT64 value,
                      const UINT8 encoding);
    // References by address found in the first pass resolve only once the image's place in the address space is
    // known, so they are added after the second pass
    std::vector<std::pair<UModelIndex, REFERENCE_RECORD>> deferredReferences;
    void deferReference(const UModelIndex & source, const UINT32 field, const UINT8 width, const UINT64 value,
                        const UINT8 encoding);
    void addDeferredReferences();
    // Marks an item where decompressed data begins when it holds a BIOS image the PSP decompresses, before
    // anything in the data is parsed
    void addPspDecompression(const UModelIndex & index);

    USTATUS checkProtectedRanges(const UModelIndex & index);
    void checkUnmappedProtectedRanges(const UModelIndex & index);
    UINT64 protectedRangeAddressDiff(const PROTECTED_RANGE & range) const;
    void placeProtectedRange(PROTECTED_RANGE & range) const;
    void markProtectedRange(const UModelIndex & index, const PROTECTED_RANGE & range);
    USTATUS markProtectedRangeRecursive(const UModelIndex & index, const PROTECTED_RANGE & range);

    USTATUS parseResetVectorData(const UModelIndex & vtf);
    bool fitSignatureAt(const UINT32 address, const UINT64 diff) const;
    bool lastVtfLeadsToFit() const;
    void mapIbbLoader(const UModelIndex & partition, const UModelIndex & vtf);
    UINT64 itemAddress(const UModelIndex & index) const;

    UModelIndex imageIndex(const UModelIndex & index) const
    {
        return model->type(index) == Types::Image ? index : model->findParentOfType(index, Types::Image);
    }
    UString pspPlaceInfo(const UModelIndex & index, const UINT32 offset) const;
    UString pspLocationInfo(const UModelIndex & index, const UINT32 offset) const;
    UINT32 offsetToBase(const UModelIndex & index, const UINT32 offset) const
    {
        return model->base(imageIndex(index)) + offset;
    }
    USTATUS findByRange(const UINT32 offset, const UINT32 size, const UModelIndex & index, UModelIndex & found);
    USTATUS insertByRange(const UINT32 offset, const UINT8 type, const UINT8 subType, const UString name,
                          const UString text, const UString info, const UINT32 hdrSize, const UINT32 bodySize,
                          const UINT32 tailSize, const UModelIndex & parent, UModelIndex & index);

    friend class FitParser;   // Make FFS parsing routines accessible to FitParser
    friend class NvramParser; // Make FFS parsing routines accessible to NvramParser
    friend class MeParser;    // Make FFS parsing routines accessible to MeParser
};

#endif // FFSPARSER_H
