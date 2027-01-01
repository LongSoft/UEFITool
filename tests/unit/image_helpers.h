/* image_helpers.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The pieces that test images are built from, such as files, volumes and flash descriptors, and searches for what
 the parser makes of them. Every test of a parser can use them.
 */

#ifndef IMAGE_HELPERS_H
#define IMAGE_HELPERS_H

#include <string>
#include <utility>
#include <vector>

#include "../../common/basetypes.h"
#include "../../common/ffsparser.h"
#include "../../common/formats/intel/intel_fit.h"
#include "../../common/parsercontext.h"
#include "../../common/records.h"
#include "../../common/treemodel.h"
#include "../../common/ubytearray.h"
#include "unit_tests.h"

// Writes the lowest bytes of a value, little-endian
void put(std::string & bytes, const size_t offset, const UINT64 value, const size_t size);
UByteArray toBytes(const std::string & bytes);
// An element of DER, with its length in front of the value
std::string derElement(const UINT8 tag, const std::string & value);
std::string ffsSection(const UINT8 type, const std::string & body);
// A GUIDed section with the CRC32 of the section in it
std::string crc32Section(const std::string & section);

// An ACPI table of 24h header bytes and a body of zeros, with a valid checksum
std::string acpiTable(const std::string & signature, const size_t size, const UINT8 revision,
                      const std::string & oemIds, const std::string & oemRevision, const std::string & creatorId,
                      const std::string & creatorRevision);

// A file with the given 16 GUID bytes, a valid header checksum, no data checksum, and the state of a valid
// file for erase polarity 1. Its header has room for 24 bits of the size
std::string ffsFileWithGuid(const std::string & guid, const UINT8 type, const std::string & body,
                            const UINT8 attributes = 0);

// A file with a GUID of 16 copies of one byte. As above, a size of 16 MB or more loses its upper bits, and
// withSectionHeader() and the like give data of that size the header they need
std::string ffsFile(const UINT8 guidByte, const UINT8 type, const std::string & body, const UINT8 attributes = 0);

// An FFSv2 volume of erase polarity 1 with one block, holding the files at 8-byte steps, of the given size or
// with some free space
std::string ffsVolume(const std::vector<std::string> & files, const size_t volumeSize = 0);
// A volume of the file system GUID given, its body all FFh but for the data given at 100h
std::string volumeWithDataAt100h(const std::string & guid, const std::string & data);
// An NVRAM volume with the store given at 100h
std::string nvramVolume(const std::string & store);

// A flash map of Phoenix firmware with an entry for itself, one for a volume and one for a range of data. Each has
// its offset in the flash
std::string phoenixFlashMap(const UINT32 ownOffset, const UINT32 volumeOffset, const UINT32 volumeSize,
                            const UINT32 rangeOffset, const UINT32 rangeSize, const UINT16 volumeDataType = 0);
// An authenticated variable of a VSS or VSS2 store, without alignment bytes behind it
std::string vss2Variable(const std::string & name, const std::string & data);
// Changes the checksum of a volume's header to the one its fields add up to
void sumVolumeHeader(std::string & volume, const size_t headerSize = 0x48);
// Makes the header of a volume state that its flash erases to 00h
void stateErasePolarity0(std::string & volume);

// The physical address of an offset in a volume of the given size that ends at 4 GB
UINT32 topAddress(const size_t size, const size_t offset);

// A FIT: the header entry, then an entry of the given size for each (address, type)
std::string fitTable(const std::vector<std::pair<UINT64, UINT8>> & entries, const UINT32 size = 1);

// A volume of the given size meant to end at 4 GB: the files from 48h at 8-byte steps, a pad file filling the
// rest, and a volume top file of E8h body bytes at the end, holding the FIT's address 40h before its end
std::string topVolume(const std::vector<std::string> & files, const UINT32 fitAddress = 0,
                      const size_t size = 0x10000);

// A region of the descriptor below: its number, first and last 4 KB block
std::vector<UINT16> region(const UINT16 number, const UINT16 first, const UINT16 last);

// A v2 Intel descriptor of 4 KB with the given regions, as region number and first and last 4 KB block; the other
// regions are unused
std::string intelDescriptor(const std::vector<std::vector<UINT16>> & regions);

// An Intel image of the descriptor in block 0, the ME region in block 1, the BIOS region in blocks 2 and 3 with
// an empty volume, and a Reserved1 region in block 4 when asked for
std::string intelImage(const bool reserved);

// A signed block of Intel's platform firmware resilience: the header with the hash of the content, the tag of the
// block with the keys and signatures, and the content at 400h
std::string pfrBlock(const UINT32 type, const std::string & content);

// The pages of an update capsule for the flash, with a letter for each page: w writes it, e erases it, and any
// other one leaves it alone. The number of pages is a multiple of 8
std::string pfrUpdatePages(const std::string & flash, const std::string & pages);

// A Boot Guard v2 key signature: a 2048-bit RSA key of modulus bytes C3h and exponent 10001h, and a signature that
// doesn't verify
std::string keySignatureV2();

// A Boot Guard v2 Key Manifest with one hash, at 24h, and the key signature above behind it
std::string keyManifestV2();

// An image with the area as data in front of a volume
UByteArray imageWithControllerFirmware(const std::string & area);

// A volume with the block right behind its free space, and nothing but erased bytes behind the block
UByteArray volumeEndingWith(const std::string & block, const UINT32 blankSize);
std::string padTo(std::string data, const size_t size, const char fill);

// The bytes of a string of hex digits
std::string bytesOfHex(const char* hex);

// The modulus of a published 2048-bit RSA test key, and the two numbers of a published ECDSA P-256 one. The
// private keys are published too, so tests can have signatures made with them. Big-endian
extern const char* manifestKeyModulus;
extern const char* ecdsaTestKey;
// A PE32 image section with the given image base and characteristics, a base relocation directory of the given
// size, and some code after the headers
std::string pe32Section(const UINT32 imageBase, const UINT16 characteristics, const UINT32 relocationsSize);
// A PE32 image with its code and these data in a section of its own, so that it is known where the image ends
std::string peWithSection(const std::string & data = "");
// A TE image section with the given image base and stripped size, a base relocation directory of the given size,
// and some code after the header
std::string teSection(const UINT64 imageBase, const UINT16 strippedSize, const UINT32 relocationsSize,
                      const UINT32 relocationsAddress = 0);
// A TE image with such a section
std::string teWithSection(const std::string & data = "");
// A volume of 1000h bytes with one file, a raw one of these data or one with a raw section of them
std::string volumeWithRawData(const std::string & data, const bool isFile);
// A GUIDed section of LZMA compressed data that needs processing, its data right after its 24-byte header
std::string lzmaSection(const std::string & compressed);

// A GUIDed section with the data packed the way EDK2 does it, and bytes to spare behind the stream
std::string lzmaSectionOf(const std::string & data);
// A compressed section with a stream in it that unpacks to this size
std::string compressedSection(const UByteArray & stream, const UINT32 unpackedSize);

// LZMA data with the header EDK2 uses, decompressing to a firmware volume image section that holds an FFSv2
// volume of 1000h bytes with one raw file: GUID 51515151-5151-5151-5151-515151515151, attributes 04h (fixed),
// a body of 16 bytes of 'x'
std::string compressedFixedFile();

// Fletcher-32 over 16-bit words, the checksum of AMD directory tables
UINT32 fletcher32(const std::string & bytes);

// An AMD directory table with its entries, additional info and checksum
std::string amdDirectory(const UINT32 cookie, const std::vector<std::string> & entries,
                         const UINT32 additionalInfo = 0);

// A PSP directory entry of the type and size at the physical address
std::string pspEntry(const UINT8 type, const UINT32 size, const UINT64 address);

// HP's backup of the boot block: a marker, the size of the block and a signature in front of the content
std::string hpBootBlock(const std::string & marker, const std::string & content, const size_t size);
// The table of 1000h bytes with its signature in front
std::string dellHashTable(const std::string & records);
// A volume of the name Dell uses for its tables, without files and with the data given at the offsets given
std::string dellVolume(const std::vector<std::pair<UINT32, std::string>> & blocks);
// A legacy option ROM of two blocks whose bytes sum up to 0
std::string optionRom(const UINT8 baseClass);

// Makes the byte at the given place bring the sum of all bytes to 0
void putChecksum8(std::string & data, const size_t offset);

// Intel's video BIOS table: a header with the platform's name, and the data with the text of the build
std::string videoBiosTable();
// The same table in the block of 1000h bytes that older Phoenix firmware keeps it in
std::string videoBiosTableBlock();
// A JPEG picture of 300 x 200 with stuffed bytes and a restart marker in its coded data
std::string jpegPicture();
// A record of an NSDB store for a SKU and a set of defaults, padded to 8 bytes
std::string nsdbRecord(const UINT64 skuId, const UINT16 defaultId, const std::string & data);

std::string nsdbStore(const std::string & records);

// The default settings of an NSDB store: a variable store of one variable with 5 bytes of data, at 42h for "Ab"
std::string nsdbSettings(const std::string & name = "Ab");

UByteArray nsdbImage(const std::string & body);
size_t pinCount(const TreeModel & model, const UModelIndex & index, const UINT8 reason, const UINT8 detail = 0);
// Puts an empty PSP directory at 21000h and a BIOS directory of the entries at 22000h into a 256 KB image at
// FFFC0000h, with the embedded firmware structure pointing at both
void placeAmdDirectories(std::string & image, const std::vector<std::string> & biosEntries,
                         const UINT32 biosDirectoryInfo = 0);

// The same image with these entries in its PSP directory, and an empty BIOS directory
std::string amdImageWithPspEntries(const std::vector<std::string> & entries, const UINT32 pspDirectoryInfo = 0);

// A boot partition of the named 4000h-byte code partitions from 1000h on, each a volume ending in a volume top
// file, as a version 2 CPD
std::string bootPartition(const std::vector<std::string> & names);

// A boot partition whose table lists one partition of type 6, an OBB, with the split flags and the data given
std::string splitBootPartition(const std::string & data, const UINT32 flags);

// An entry of HP's ROM layout table: the type, address and size of a flash region, and a reserved field
std::string hpLayoutEntry(const UINT32 type, const UINT32 address, const UINT32 size);

// HP's ROM layout file, GUID A2C45DA7-D068-48F7-8916-8D0573E7D850: a raw file holding the table's signature and
// the bytes given
std::string hpLayoutFile(const std::string & entries, const char* signature = "$HPROMLAYOUTDXE");

// A 256 KB AMD image at FFFC0000h whose structure names a PSP directory at 21000h and a BIOS directory at 22000h,
// with copies of both at 24000h and 25000h. A volume at 30000h holds HP's ROM layout file, naming the region at
// 21000h and one at 24000h of the given size
std::string amdImageWithHpCopy(const UINT32 copySize);

// The directory table item at the base, if there is one
UModelIndex directoryTableAt(const TreeModel & model, const UINT32 base);
// The PKCS#1 v1.5 signature with SHA-256 of the signed part of hpControllerFirmware, made with the published
// 2048-bit test key of manifestKeyModulus and the exponent 65537. Big-endian
extern const char* hpControllerSignature;

// A 2048-bit RSA key for signatures that a test makes when it runs. Its modulus is a product of small primes, so
// its private exponent is no secret. The public one is 65537. Big-endian
std::string weakTestKey();
// The PKCS#1 v1.5 signature of a SHA-1 or SHA-256 hash, made with this key. Big-endian
std::string weakKeySignature(const UINT16 algorithm, const std::string & hash);
// A volume of 2000h bytes like the one with the boot block in older firmware of HP, with this key at the distance
// from its end, lowest byte first, or without it for 0
std::string hpBootVolume(const UINT32 keyDistance);

// HP controller firmware of the first layout: an RSA-2048 key, the key's signature, the signature of all from the
// load table on, then the table, 100h bytes of code, a block of 1Ch bytes and 20h bytes of data
std::string hpControllerFirmware();

// The PKCS#1 v1.5 signature with SHA-256 of the payload of smscControllerFirmware, made with the published test
// key of manifestKeyModulus. Big-endian
extern const char smscControllerSignature[];

// SMSC controller firmware: a header with an RSA-2048 key and a signature of its own, 80h bytes of payload and the
// payload's signature. The key and the signatures are little-endian
std::string smscControllerFirmware();
// A GUIDed section of zlib compressed data, behind the 100h-byte header of AMD's zlib sections
std::string zlibSection(const std::string & payload);

// A section with a Brotli stream that states how much memory its unpacker gets
std::string brotliSection(const std::string & stream, const size_t unpackedSize, const UINT64 memory);

std::string brotliStream(const std::string & data, const int quality = 9);

// An entry of a vendor hash file: the SHA-256 hash, then the address and size of the bytes it covers
std::string hashEntry(const std::string & hash, const UINT32 base, const UINT32 size);
UINT32 sumOfBytes(const std::string & data, const size_t offset, const size_t size);
// An Intel microcode update of the given data and total size with a right checksum
std::string microcodeUpdate(const UINT32 dataSize, const UINT32 totalSize);
// One for a CPU, whose data fills all of its size
std::string microcodeFor(const UINT32 cpuId, const UINT32 size);
// Such a table as in the last 10h bytes of AMI's microcode files
std::string amiMicrocodeTable(const UINT32 alignment);
// A volume of 64 KB that ends at 4 GB. The body of its first file but one lies at 1000h and holds the parts given,
// an empty room behind them, and AMI's table if asked for. Then come room of 800h bytes, a file with the letter M,
// and the FIT, with a microcode entry for each offset in the body of the first one
const UINT32 MICROCODE_FILE_BODY = 0x1000;
std::string microcodeImage(const std::vector<std::string> & parts, const UINT32 room, const bool hasTable,
                           const std::vector<UINT32> & entryOffsets);
// The same with other files between the one with the updates and the FIT
std::string microcodeImageWith(const std::vector<std::string> & parts, const UINT32 room, const bool hasTable,
                               const std::vector<UINT32> & entryOffsets,
                               const std::vector<std::string> & filesBehind);
// The same with nothing behind the updates but the file with the bytes given, which begin with the FIT
std::string microcodeImageWithFit(const std::vector<std::string> & updates, const UINT32 room,
                                  const std::string & fit);
// An update at the start of an image, 800h empty bytes and unknown data behind it, or only empty bytes, and a FIT
// with entries for the update and for a part of the BIOS at the place given
std::string imageWithPointer(const std::string & update, const UINT32 place, const bool hasData = true);
// The data of a block with the configuration of Texas Instruments' USB-C controllers: a hash and what it covers
std::string tiConfiguration(const UINT16 vendorId, const UINT16 productId);

std::string tiBlockHeader(const UINT16 number, const UINT16 size);
// An image with a piece of controller firmware between other data, and its item when there is one
UModelIndex parseOneController(TreeModel & model, FfsParser & parser, const std::string & firmware,
                               const UINT8 type);
std::string sha2(const std::string & data, const bool large);

int countItems(const TreeModel & model, const UINT8 type, const UModelIndex & index = UModelIndex());

// The first item of a type in tree order, or an invalid index
UModelIndex firstItem(const TreeModel & model, const UINT8 type, const UModelIndex & index = UModelIndex());

UModelIndex firstOfSubtype(const TreeModel & model, const UINT8 type, const UINT8 subtype,
                           const UModelIndex & index = UModelIndex());

std::vector<UModelIndex> childrenOf(const TreeModel & model, const UModelIndex & index);

bool hasMessage(const FfsParser & parser, const std::string & text);

// What a check adds to the info of an item when there is nothing left to hash. The item is in one of the ItemLists
std::string infoWithoutHashing(TreeModel & model, const UByteArray & image, const UINT8 list,
                               const UModelIndex & item, void (*verify)(ParserContext &));
// On any item, or on the one given
size_t countMessages(const FfsParser & parser, const std::string & text, const UModelIndex & index);
// Whether the data behind the files of a volume isn't known
bool unknownVolumeData(const FfsParser & parser);
size_t messageCount(const FfsParser & parser, const std::string & text);

// A header of the UEFI layout in front of the image
std::string uefiCapsule(const std::string & guid, const UINT32 flags, const std::string & image);

// The level of the first message with the text, or -1 when there is none
int messageLevel(const FfsParser & parser, const std::string & text);
// Where the first message with the number stands in the list, or -1
int messagePosition(const FfsParser & parser, const UINT32 number);
// The number and level of each message about the item, such as "FPT-005 error", one per line. For an invalid
// index, those of the messages about no item
std::string messagesAbout(const FfsParser & parser, const UModelIndex & index);
// The items that the messages with the number are about, in the order of the messages
std::vector<UModelIndex> itemsWithMessage(const FfsParser & parser, const UINT32 number);

std::vector<PIN_RECORD> pinsOf(const TreeModel & model, const UModelIndex & index);
size_t countPins(const TreeModel & model, const UModelIndex & index = UModelIndex());
std::vector<REFERENCE_RECORD> referencesOf(const TreeModel & model, const UModelIndex & index);
std::vector<INTEGRITY_RECORD> integrityOf(const TreeModel & model, const UModelIndex & index);
// What the hashes and signatures in an item cover and where they lie themselves, by offsets in the item, such as
// "SHA-256 hash valid 0h+44h own 44h+20h", one per line
std::string ownProtections(const TreeModel & model, const UModelIndex & item);
// The hash that a flash descriptor of the 16 KB layout has to have
std::string hashOfDescriptor(const std::string & descriptor);
// The hashes whose place in the item is known, such as "SHA-256 at 24h over 60h+10h: right", one per line. Whether
// the bytes there are the hash of what it covers in the image is calculated here
std::string storedHashes(const TreeModel & model, const UModelIndex & item, const UByteArray & image);
// Those of one mechanism
std::vector<INTEGRITY_RECORD> integrityOf(const TreeModel & model, const UModelIndex & index,
                                          const UINT8 mechanism);
// The result that all records of a mechanism on an item and below it have, or 0 without one or if they differ
UINT8 commonResult(const TreeModel & model, const UINT8 mechanism, const UModelIndex & index = UModelIndex());
// Whether the item has one signature block record for each of its signatures, at this offset from its start and of
// this size, and shows as covered in full with this result
bool isCoveredBySignature(const TreeModel & model, const UModelIndex & index, const UINT32 blockOffset,
                          const UINT32 blockSize, const UINT8 result);
size_t countIntegrity(const TreeModel & model, const UModelIndex & index);

// The item of an entry of the image's FIT, counted as in the table, whose header is entry 0
UModelIndex fitEntry(const TreeModel & model, const int number);
std::string fitEntryInfo(const TreeModel & model, const int number);
// The item a FIT entry points at
UModelIndex fitTarget(const TreeModel & model, const int number);

// An ACM header of version 3.0 and E1h dwords, which a 3072-bit key fills, of the module size given in dwords, and
// zeros after it up to the length given
const UINT32 ACM_V3_HEADER_DWORDS = 0xE1;
std::string acmV3(const UINT32 moduleDwords, const size_t length);

// A raw file that holds 8 bytes of other data, the component, and 8 bytes more, in a volume without a FIT
UByteArray componentImage(const std::string & component);

// A volume ending at 4 GB: a data file at 48h, a file for each manifest from 70h, then the FIT file, with an entry
// for each manifest number listed. The entries can be of another type, and of another size than the first manifest
UByteArray manifestImage(const std::vector<std::string> & manifests, const std::vector<size_t> & listed,
                         const UINT8 type = INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY, const UINT32 entrySize = 0);

// The PKCS#1 v1.5 signatures with SHA-256 of the signed bytes of keyManifestV1, made with its key and the
// exponents 17 and 65537. Big-endian
extern const char* const keyManifestSignature17;
extern const char* const keyManifestSignature65537;

// A Boot Guard v1 Key Manifest whose key states the exponent 10001h, with the given signature
std::string keyManifestV1(const char* signatureHex);

// Hashes by their algorithms, and ranges by their addresses and sizes
typedef std::vector<std::pair<UINT16, std::string>> HashList;
typedef std::vector<std::pair<UINT32, UINT32>> SegmentList;

// A Boot Guard v1 Boot Policy of one IBBS element, without a post-IBB hash and with the SHA-256 hash of the IBB
// and the IBB segments, and a key signature that doesn't verify
std::string bootPolicyV1(const std::string & ibbHash, const SegmentList & segments);

// A Boot Guard v2 Boot Policy of an IBBS element with the given post-IBB hash, IBB hashes and IBB segments, other
// elements, and a key signature that doesn't verify
std::string bootPolicyV2(const UINT16 postIbbAlgorithm, const std::string & postIbbHash,
                         const HashList & ibbHashes = HashList(), const SegmentList & segments = SegmentList(),
                         const std::string & elements = std::string());

// A Boot Policy whose IBB lists the 16 body bytes of the data file at 48h the given number of times, with the
// right hash of them or a wrong one
std::string ibbPolicy(const size_t listed, const bool right);

// Whether the item has one record of the hash without a range, and no other of its kind
bool hasUnplacedHash(const TreeModel & model, const UModelIndex & item, const UINT8 mechanism,
                     const UINT8 result = IntegrityResults::NotVerified);

// The records of the IBB on the policy that this entry of the FIT leads to
std::vector<INTEGRITY_RECORD> ibbRecords(const TreeModel & model, const int entry);

// A Boot Guard v2 PMDA element of version 3 that lists one range, by tag, address and size, with a SHA-256 hash
// that doesn't match it
std::string pmdaElement(const std::string & tag, const UINT32 address, const UINT32 size);

// Makes a key the only leaked one that the parser knows, by a file of this name, for as long as this object lives
class LeakedTestKey {
public:
    LeakedTestKey(const char* const fileName, const UByteArray & pem);
    ~LeakedTestKey();

private:
    const std::string path;
};

// The data the PKCS#7 test signatures sign
std::string pkcs7SignedData();
// A signature of pkcs7SignedData() with the test certificate of EDK2 (TestCert, issued by TestSub, serial number
// 1003h): with attributes and SHA-256 in a ContentInfo, or without them and with SHA-384 as a bare SignedData
std::string pkcs7TestSignature(const bool withAttributes);
// The test signature with attributes, or another one in a ContentInfo, with the data given inside it. It stays
// valid for the data it signed only
std::string pkcs7SignatureHolding(const std::string & data,
                                  const std::string & signature = pkcs7TestSignature(true));

std::vector<ADDRESS_MAPPING_RECORD> mappingsOf(const TreeModel & model, const UModelIndex & index);

size_t recoveryPathCount(const TreeModel & model, const UModelIndex & index, const UINT8 reason);

UModelIndex itemNamed(const TreeModel & model, const UString & name, const UModelIndex & index = UModelIndex());

// AMD flash images

// A 256 KB AMD image whose BIOS directory names one BIOS image that the PSP decompresses to the destination:
// the zlib data of a volume with a file of the fixed attribute, behind a header of 100h bytes. The data is a
// file of its own, or the body of an AMD zlib GUIDed section in a volume of the image. Like a real BIOS image,
// the volume is larger than its compressed form. The BIOS directory's header holds the additional info given.
std::string amdImageWithCompressedBios(const UINT64 destination, const bool inVolume,
                                       const UINT32 biosDirectoryInfo = 0);

// The header of a PSP file and its signed data, with a signature of 100h bytes. The size can be left out of the
// header, as some files do
std::string pspFileWithHeader(const std::string & signedData, const bool withMark, const bool withSize);

// A 256 KB AMD image whose PSP directory names the file at 24000h as the first stage of AMD's boot loader
std::string amdImageWithPspFile(const std::string & file, const UINT32 entrySize);
// The same with another type of the file
std::string amdImageWithPspFile(const std::string & file, const UINT32 entrySize, const UINT8 type);

// A 40 MB AMD image with its structure at 20000h, its PSP directory at 21000h and a BIOS directory at 22000h
// whose entries are flash offsets, with an APCB of 1000h bytes at the offset given
std::string amdImageWithApcbAt(const UINT32 apcbOffset);

// Intel ME regions and CSE partitions

// An ME region file of 2000h bytes: the ROM bypass vector given, then a partition table of one code partition,
// FTPR at 1000h and 1000h long, with a header of the length given and a checksum making its bytes add up to 0
std::string meRegionFile(const std::string & vector, const UINT8 headerLength);

UINT8 rootSubtype(const std::string & file);

// The manifest an ME 6 or 7 code partition starts with: the header, version 6.2.50.1062, the partition name and
// 8 bytes, no module entries, then the extensions given, with the manifest's size covering them
std::string meManifest(const std::string & name, const std::string & extensions);

// An update partition's entry naming a code partition at the offset given from the entry, with the partition's
// SHA-256 stored byte-reversed
std::string udcEntry(const std::string & name, const UINT32 offset, const std::string & partition);

// An update partition's entry giving the glue partition's place from the entry, or offset and size 0 for none
std::string gltExtension(const UINT32 offset, const UINT32 size);

std::string mcpExtension(const UINT32 codeSize, const UINT32 manifestSize);

// An ME 6 update image: the update partition at 0, whose entries name FTPR at 1000h and NFTP at 2000h, and
// with glue, an 800h-byte GLUT partition at 3000h
std::string me6UpdateImage(const bool glue = false);

// Such an image with the partitions given, FTPR and NFTP of 1000h bytes each, and without a glue partition when it
// is empty
std::string me6UpdateImageOf(const std::string & ftpr, const std::string & nftp, const std::string & glut);

// Makes the checksum of the CPD at the start of a partition right: a CRC32 in version 2, a checksum8 in version 1
void putCpdChecksum(std::string & partition);

// Makes the checksum of a BPDT of version 2 right, which is at the offset given
void putBpdtChecksum(std::string & data, const size_t table);

// A file holding one CSE partition: a version 2 CPD named TEST with one entry of 100h bytes at 40h, then FFh
std::string cpdFile(const UINT8 headerVersion, const UINT32 entries);

// A code partition of the size given, as a CPD with the header version given and a manifest only, whose extension
// of the type given holds partitionLength, after an extension of another type
std::string codePartition(const char* name, const UINT8 headerVersion, const UINT32 extensionType,
                          const UINT32 partitionLength, const size_t size);

// An ME update file whose only listed partition ends at 1F40h, with the bytes given behind it
std::string meUpdateFileWith(const std::string & unlisted);

// The name, offset and size of each item in an ME region file's root
std::vector<std::string> regionItems(const std::string & file, TreeModel & model);

// A BPDT with one entry, for a code partition of the size given at 1000h
std::string bpdtPartition(const std::string & partition);

// An Intel image whose ME region at 1000h is an IFWI 1.7 layout with the flags given. Its data partition starts
// with a partition table of two entries, FTPR at 2000h and RSTR behind the table, and has a copy of the table
// 1000h behind it when asked for
std::string ifwi17Image(const UINT8 flags, const bool copy);

std::string cseModule();

std::string unpackedCseModule();

// A hash of the size given, in the reversed byte order module metadata keeps it in
std::string reversedHash(const std::string & data, const size_t size);

// A file holding one CSE partition of a manifest, the metadata of a module and the module itself at 200h. The
// metadata holds the module attributes given, with an uncompressed size of 300h
std::string cseModuleFile(const std::string & module, const UINT8 compression, const UINT8 encryption,
                          const std::string & hash);

// Parses such a file and returns the module's item and the messages
UModelIndex parseCseModule(const std::string & file, TreeModel & model, std::vector<std::string> & messages);

// An entry of an ME 6 to 10 manifest describing a module, whose flags hold its compression in bits 4 to 6
std::string meModuleEntry(const std::string & name, const std::string & unpacked, const UINT32 offset,
                          const size_t packedSize, const UINT8 compression, const size_t entrySize);

// 400h bytes packed with the codes of ME 6 for code or for data, and what they unpack to
std::string me6Chunk(const bool isData);
std::string unpackedMe6Chunk(const bool isData);

// An entry of a chunk table
UINT32 meChunkEntry(const UINT32 kind, const size_t place);

// A table of chunks of 400h bytes, whose first one belongs to memory address 10040000h
std::string meChunkTable(const std::string & signature, const std::vector<UINT32> & entries,
                         const size_t dataOffset, const size_t dataSize);

// The code partition of meRegionFile with the modules of ME 6 to 10: two Huffman ones with their chunk table at
// 600h and data at 650h, an LZMA one at 750h and a stored one at 900h. The first Huffman one, BUP, is a chunk of
// code. The other, KERNEL, is a chunk of data and an empty one. In TXE, entries are longer, LZMA streams have
// three more zero bytes, and no module is a Huffman one
std::string meCodePartition(const bool txe);

// How many items an image gets whose tree may have no more than a limit. They still cover all bytes of it
size_t itemsWithLimit(const std::string & image, const size_t limit);

// Parses an ME region with that partition and returns the partition's item and the messages
UModelIndex parseMeCodePartition(const std::string & partition, TreeModel & model,
                                 std::vector<std::string> & messages);

// The name, offset and size of each child of an item
std::vector<std::string> childItems(const TreeModel & model, const UModelIndex & index);

// Huffman codewords, given as digits, as bytes with the highest bit first
std::string packBits(const std::string & bits);

std::string repeated(const std::string & codeword, const size_t count);

// A Huffman module of two 1000h-byte pages, the first packed as code and the second as data, with the codes of
// ME 11 or ME 12: some symbols, among them those of the longest codewords, then zeros
std::string huffmanModule(const bool me11);

std::string unpackedHuffmanModule(const bool me11);

// A CSE partition file of the version given, holding a Huffman module with the codes of ME 11 or ME 12 that
// unpacks to the size given. Without metadata, its item runs past its data into FFh bytes
std::string cseHuffmanFile(const std::string & module, const bool me11, const UINT16 major, const UINT16 minor,
                           const bool metadata, const UINT32 size = 0x2000, const UINT8 encryption = 0);

static const UINT32 splitFirstPart = 1;

static const UINT32 splitSecondPart = 2;

// An OBB partition of 5000h bytes: volumes named IBBR at 1000h, OBB at 1800h and NvStorage at 4800h. The files of
// the second one lie at 48h, 460h and 1C78h
std::string obbPartition();

// An $IMD record of the given name, version 5.9.69.0 and value, followed by its properties
std::string imdRecord(const std::string & name, const UINT16 value, const std::string & properties = "");

std::string imdProperty(const std::string & key, const std::string & value);

// An $IMD directory of the given records with its CRC-32, at the start of region 2 of the Intel image above
std::string imdImage(const std::vector<std::string> & records);

#endif // IMAGE_HELPERS_H
