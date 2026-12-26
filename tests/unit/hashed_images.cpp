/* hashed_images.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Images with vendor hashes that no signature covers, for the tests of builds with changes under them.
 */

#include "hashed_images.h"

#include <cstddef>
#include <functional>

#include "../../common/formats/ami/ami_hash_file.h"
#include "../../common/formats/dell/dell_volume_hash_table.h"
#include "../../common/formats/insyde/insyde_flash_device_map.h"
#include "../../common/formats/intel/intel_flash_descriptor.h"
#include "../../common/formats/lenovo/lenovo_obb_digest.h"
#include "../../common/formats/phoenix/phoenix_hash_file.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "image_helpers.h"
#include "unit_tests.h"

typedef std::vector<std::pair<UINT32, UINT32>> HashedRanges; // Each an offset in the image and a size

std::string amiHashFileOf(const std::string & body, const UByteArray & guid)
{
    return ffsFileWithGuid(textOf(guid), EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, body));
}

std::string withDataChecksum(std::string file)
{
    const size_t headerSize = sizeof(EFI_FFS_FILE_HEADER);
    const size_t attributes = offsetof(EFI_FFS_FILE_HEADER, Attributes);
    const size_t headerSum = offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck.Checksum.Header);
    file[attributes] = (char)(file[attributes] | FFS_ATTRIB_CHECKSUM);
    file[headerSum] = (char)(file[headerSum] - FFS_ATTRIB_CHECKSUM);
    const UINT32 sum = sumOfBytes(file, headerSize, file.size() - headerSize);
    file[offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck.Checksum.File)] = (char)(0x100 - sum % 0x100);
    return file;
}

// An image made around the body of a hash file that has the right hashes of its ranges. The hashes lie in none of
// them, so they can be calculated over the image with others in their place
static std::string withRightHashes(const HashedRanges & ranges, const UINT32 imageSize,
                                   const std::function<std::string(const std::string &)> & make)
{
    std::string image;
    for (int pass = 0; pass < 2; pass++) {
        std::string body;
        for (size_t i = 0; i < ranges.size(); i++) {
            std::string hash(SHA256_HASH_SIZE, 'h');
            if (pass != 0)
                hash = sha2(image.substr(ranges[i].first, ranges[i].second), false);
            body += hashEntry(hash, topAddress(imageSize, ranges[i].first), ranges[i].second);
        }
        image = make(body);
    }
    return image;
}

// The size of an image with some boot blocks behind the hashed volume
static UINT32 sizeWithBlocks(const size_t blocks)
{
    return (UINT32)(blocks + 1) * HASHED_VOLUME_SIZE;
}

// The range in the second volume is the one of its last copy, which all of them have
std::string HashedImage::make() const
{
    const UINT32 lastBlock = (UINT32)(blocks - 1) * HASHED_VOLUME_SIZE;
    const HashedRanges ranges = { std::make_pair(hashedStart, hashedSize),
                                  std::make_pair(range.first + lastBlock, range.second) };
    return withRightHashes(ranges, sizeWithBlocks(blocks), [this](const std::string & body) {
        std::vector<std::string> files(1, amiHashFileOf(body, AMI_HASH_FILE_GUID));
        if (isSummed)
            files[0] = withDataChecksum(files[0]);
        files.insert(files.end(), last.begin(), last.end());
        return ffsVolume(first, HASHED_VOLUME_SIZE) + repeated(topVolume(files), blocks);
    });
}

HashedImage imageWithThreeFiles()
{
    HashedImage image;
    image.first.push_back(fileWith('A', 0x100));
    image.first.push_back(fileWith('B', 0x100));
    image.last.push_back(fileWith('C', 0x100));
    return image;
}

// Version 3 has one hash over up to three areas and the nested volume, here the two halves of the volume
static std::string amiV3Image(const std::string & volume, const size_t blocks)
{
    const UINT32 imageSize = sizeWithBlocks(blocks);
    const UINT32 half = HASHED_VOLUME_SIZE / 2;
    std::string file(sizeof(AMI_HASH_FILE_V3), '\0');
    file.replace(0, SHA256_HASH_SIZE, sha2(volume.substr(half) + volume.substr(0, half), false));
    put(file, offsetof(AMI_HASH_FILE_V3, SegmentAddresses), topAddress(imageSize, half), sizeof(UINT32));
    put(file, offsetof(AMI_HASH_FILE_V3, SegmentSizes), half, sizeof(UINT32));
    put(file, offsetof(AMI_HASH_FILE_V3, NestedVolumeAddress), topAddress(imageSize, 0), sizeof(UINT32));
    put(file, offsetof(AMI_HASH_FILE_V3, NestedVolumeSize), half, sizeof(UINT32));
    return volume
        + repeated(topVolume(std::vector<std::string>(1, amiHashFileOf(file, AMI_HASH_FILE_GUID))), blocks);
}

// The table is a file without sections, whose checksum follows a new hash
static std::string phoenixImage(const std::string & volume, const size_t blocks)
{
    const size_t mapCount = 10; // In the header of the map
    const size_t mapHeaderSize = 16;
    const size_t mapEntrySize = 36;
    const size_t mapEntryArea = 28; // The size of an area, its offset behind it
    std::string map = padTo("_FLASH_MAP", mapHeaderSize + mapEntrySize, '\0');
    put(map, mapCount, 1, sizeof(UINT16));
    put(map, mapHeaderSize + mapEntryArea, sizeWithBlocks(blocks), sizeof(UINT32));
    std::string table = std::string("$HASHTBL") + std::string(sizeof(UINT32), '\0');
    put(table, table.size() - sizeof(UINT32), 1, sizeof(UINT32));
    table += hashEntry(sha2(volume, false), 0, HASHED_VOLUME_SIZE);
    std::vector<std::string> files;
    files.push_back(withDataChecksum(ffsFileWithGuid(textOf(PHOENIX_HASH_FILE_GUID), EFI_FV_FILETYPE_RAW, table)));
    files.push_back(ffsFile('m', EFI_FV_FILETYPE_RAW, map));
    return volume + repeated(topVolume(files), blocks);
}

// The map lies in front of the second volume, in 1000h bytes that are empty but for it
static std::string insydeImage(const std::string & volume, const size_t blocks)
{
    const UINT32 room = 0x1000;
    const UINT32 imageSize = sizeWithBlocks(blocks) + (UINT32)blocks * room;
    std::string entry(sizeof(INSYDE_FLASH_DEVICE_MAP_ENTRY), '\0');
    entry.replace(0, sizeof(EFI_GUID), std::string(sizeof(EFI_GUID), 'v'));
    put(entry, offsetof(INSYDE_FLASH_DEVICE_MAP_ENTRY, RegionSize), HASHED_VOLUME_SIZE, sizeof(UINT64));
    entry += sha2(volume, false);
    std::string map(sizeof(INSYDE_FLASH_DEVICE_MAP_HEADER), '\0');
    put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, Signature), INSYDE_FLASH_DEVICE_MAP_SIGNATURE,
        sizeof(UINT32));
    put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, Size), map.size() + entry.size(), sizeof(UINT32));
    put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, DataOffset), map.size(), sizeof(UINT32));
    put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, EntrySize), entry.size(), sizeof(UINT32));
    put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, Revision), INSYDE_FLASH_DEVICE_MAP_MAX_REVISION, 1);
    put(map, offsetof(INSYDE_FLASH_DEVICE_MAP_HEADER, FdBaseAddress), topAddress(imageSize, 0), sizeof(UINT64));
    const std::string block = padTo(map + entry, room, '\xFF') + topVolume(std::vector<std::string>());
    return volume + repeated(block, blocks);
}

static std::string joined(const std::vector<std::string> & volumes)
{
    std::string image;
    for (size_t i = 0; i < volumes.size(); i++)
        image += volumes[i];
    return image;
}

std::string dellImage(const std::vector<std::string> & volumes, const size_t tables)
{
    const UINT16 algorithms[] = { TCG_HASH_ALGORITHM_ID_SHA1, TCG_HASH_ALGORITHM_ID_SHA256,
                                  TCG_HASH_ALGORITHM_ID_SHA384, TCG_HASH_ALGORITHM_ID_SHA512 };
    std::string table = "__MHTS__";
    for (size_t i = 0; i < sizeof(algorithms) / sizeof(algorithms[0]); i++)
        table += textOf(hashOf(algorithms[i], toBytes(volumes[0])));
    table += std::string(sizeof(DELL_VOLUME_HASHES), '\xFF');
    std::vector<std::string> files;
    for (size_t i = 0; i < tables; i++)
        files.push_back(ffsFile((UINT8)('s' + i), EFI_FV_FILETYPE_RAW, table));
    return joined(volumes) + topVolume(files);
}

static std::string digestFileOf(const std::string & volume)
{
    const std::string digest = ffsSection(EFI_SECTION_RAW, sha2(volume, false));
    return ffsFileWithGuid(textOf(LENOVO_OBB_DIGEST_FILE_GUID), EFI_FV_FILETYPE_FREEFORM, digest);
}

std::string lenovoImage(const std::vector<std::string> & volumes)
{
    return joined(volumes) + topVolume(std::vector<std::string>(1, digestFileOf(volumes[0])));
}

std::string imageHashedTwice(const std::string & first, const std::string & second)
{
    const HashedRanges ranges = { std::make_pair(0u, HASHED_VOLUME_SIZE),
                                  std::make_pair(HASHED_VOLUME_SIZE, HASHED_VOLUME_SIZE) };
    const std::string volumes = first + second;
    return withRightHashes(ranges, HASHED_IMAGE_SIZE + HASHED_VOLUME_SIZE, [&](const std::string & body) {
        std::vector<std::string> files(1, amiHashFileOf(body, AMI_HASH_FILE_GUID));
        files.push_back(digestFileOf(second));
        return volumes + topVolume(files);
    });
}

size_t hashesOfFormat(const size_t format)
{
    return format == HASHED_BY_DELL ? 4 : 1;
}

std::string imageHashedBy(const size_t format, const std::vector<std::string> & files, const size_t blocks)
{
    const std::string volume = ffsVolume(files, HASHED_VOLUME_SIZE);
    if (format == HASHED_BY_PHOENIX)
        return phoenixImage(volume, blocks);
    if (format == HASHED_BY_INSYDE)
        return insydeImage(volume, blocks);
    if (format == HASHED_BY_AMI_V3)
        return amiV3Image(volume, blocks);
    if (format == HASHED_BY_DELL)
        return dellImage(std::vector<std::string>(1, volume));
    if (format == HASHED_BY_LENOVO)
        return lenovoImage(std::vector<std::string>(1, volume));
    HashedImage image;
    image.first = files;
    image.blocks = blocks;
    return image.make();
}

std::string hashedDescriptor(const char unused)
{
    const size_t unusedPlace = 0xD00;
    const UINT16 biosBlock = FLASH_DESCRIPTOR_RESILIENT_REGION_SIZE / FLASH_DESCRIPTOR_SIZE;
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(Subtypes::DescriptorRegion, 0, biosBlock - 1));
    regions.push_back(region(Subtypes::BiosRegion, biosBlock, biosBlock + 1));
    std::string descriptor = intelDescriptor(regions);
    descriptor[unusedPlace] = unused;
    return descriptor.replace(FLASH_DESCRIPTOR_HASH_OFFSET, FLASH_DESCRIPTOR_HASH_SIZE,
                              hashOfDescriptor(descriptor));
}

std::string imageWithDescriptor(const std::string & descriptor, const std::string & backup)
{
    return descriptor
        + backup
        + std::string(2 * FLASH_DESCRIPTOR_SIZE, '\xFF')
        + ffsVolume(std::vector<std::string>(), 2 * FLASH_DESCRIPTOR_SIZE);
}

static size_t countRightHashesIn(const Parsed & parsed, const UModelIndex & index)
{
    const std::string right = ": right\n";
    const std::string lines = storedHashes(parsed.model, index, parsed.bytes);
    size_t count = 0;
    for (size_t at = lines.find(right); at != std::string::npos; at = lines.find(right, at + 1))
        count++;
    for (int i = 0; i < parsed.model.rowCount(index); i++)
        count += countRightHashesIn(parsed, parsed.model.index(i, 0, index));
    return count;
}

size_t countRightHashes(const Parsed & parsed)
{
    return countRightHashesIn(parsed, parsed.model.index(0, 0));
}

std::string builtWithNewHashes(const Parsed & before, const ItemChanges & changes, std::vector<BuildLogEntry>* log)
{
    std::string image;
    const ReplaceResult result = built(before, changes, image, log);
    REQUIRE(result.error == ReplaceErrors::None);
    REQUIRE(image.size() == (size_t)before.bytes.size());
    const Parsed after(image);
    CHECK(after.messages == before.messages);
    CHECK(countRightHashes(before) != 0);
    CHECK(countRightHashes(after) == countRightHashes(before));
    return image;
}

std::vector<BuildLogEntry> entriesOf(const std::vector<BuildLogEntry> & log, const UINT8 result)
{
    std::vector<BuildLogEntry> entries;
    for (size_t i = 0; i < log.size(); i++) {
        if (log[i].result == result)
            entries.push_back(log[i]);
    }
    return entries;
}
