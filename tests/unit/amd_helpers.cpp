/* amd_helpers.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Builders of AMD flash images for the tests.
 */

#include "amd_helpers.h"

#include <cstddef>
#include <string>
#include <vector>

#include "../../common/formats/amd/amd_efs.h"
#include "../../common/formats/amd/amd_psp_directory.h"
#include "../../common/formats/amd/amd_psp_file.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/third-party/zlib/zlib.h"
#include "image_helpers.h"

// A 256 KB AMD image whose BIOS directory names one BIOS image that the PSP decompresses to the destination:
// the zlib data of a volume with a file of the fixed attribute, behind a header of 100h bytes. The data is a
// file of its own, or the body of an AMD zlib GUIDed section in a volume of the image. Like a real BIOS image,
// the volume is larger than its compressed form. The BIOS directory's header holds the additional info given.
std::string amdImageWithCompressedBios(const UINT64 destination, const bool inVolume,
                                       const UINT32 biosDirectoryInfo)
{
    const UINT32 imageAddress = 0xFFFC0000;
    const UINT32 volumeOffset = 0x30000;
    const std::string innerVolume = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, std::string(0x1000, 'x'), FFS_ATTRIB_FIXED)));
    const std::string payload =
        inVolume ? ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, innerVolume) : innerVolume;
    uLongf streamSize = compressBound((uLong)payload.size());
    std::string stream(streamSize, '\0');
    if (compress2(reinterpret_cast<Bytef*>(&stream[0]), &streamSize,
                  reinterpret_cast<const Bytef*>(payload.data()), (uLong)payload.size(), 9)
        != Z_OK)
        return std::string();
    stream.resize(streamSize);
    std::string bios(0x100, '\0');
    put(bios, 0x14, stream.size(), 4);
    bios += stream;

    std::string image(0x40000, '\xFF');
    UINT32 biosOffset = 0x23000;
    if (inVolume) {
        std::string guided(20, '\0');
        guided.replace(0, 16, std::string(EFI_GUIDED_SECTION_ZLIB_AMD.constData(), 16));
        put(guided, 16, 0x18, 2);
        put(guided, 18, EFI_GUIDED_SECTION_PROCESSING_REQUIRED, 2);
        const std::string section = ffsSection(EFI_SECTION_GUID_DEFINED, guided + bios);
        const std::string volume =
            ffsVolume(std::vector<std::string>(1, ffsFile(0x52, EFI_FV_FILETYPE_FREEFORM, section)));
        image.replace(volumeOffset, volume.size(), volume);
        // The PSP reads the data from the header on: past the volume, file and section headers
        biosOffset = volumeOffset + 0x48 + 0x18 + 0x18;
    }
    else {
        image.replace(biosOffset, bios.size(), bios);
    }

    std::string entry(24, '\0');
    entry[0] = (char)AMD_BIOS_BIN;
    put(entry, 2, 0x000B, 2); // reset image, copy image, compressed
    put(entry, 4, bios.size(), 4);
    put(entry, 8, imageAddress + biosOffset, 8);
    put(entry, 16, destination, 8);
    placeAmdDirectories(image, std::vector<std::string>(1, entry), biosDirectoryInfo);
    return image;
}

// The header of a PSP file and its signed data, with a signature of 100h bytes. The size can be left out of the
// header, as some files do
std::string pspFileWithHeader(const std::string & signedData, const bool withMark, const bool withSize)
{
    std::string file(0x100, '\0');
    if (withMark)
        put(file, 0x10, AMD_PSP_FILE_HEADER_SIGNATURE, 4);
    put(file, 0x14, signedData.size(), 4);
    put(file, 0x30, 1, 4);
    if (withSize)
        put(file, 0x6C, 0x200 + signedData.size(), 4);
    return file + signedData + std::string(0x100, '\x5A');
}

// A 256 KB AMD image whose PSP directory names the file at 24000h as the first stage of AMD's boot loader
std::string amdImageWithPspFile(const std::string & file, const UINT32 entrySize)
{
    const UINT32 imageAddress = 0xFFFC0000;
    std::string bytes(0x40000, '\xFF');
    const std::string directory =
        amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE,
                     std::vector<std::string>(1, pspEntry(AMD_ABL0, entrySize, imageAddress + 0x24000)));
    bytes.replace(0x21000, directory.size(), directory);
    bytes.replace(0x24000, file.size(), file);
    put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory),
        imageAddress + 0x21000, 4);
    return bytes;
}

// A 40 MB AMD image with its structure at 20000h, its PSP directory at 21000h and a BIOS directory at 22000h
// whose entries are flash offsets, with an APCB of 1000h bytes at the offset given
std::string amdImageWithApcbAt(const UINT32 apcbOffset)
{
    std::string bytes(0x2800000, '\xFF');
    bytes.replace(apcbOffset, 0x1000, std::string(0x1000, 'a'));
    std::string entry(24, '\0');
    entry[0] = (char)AMD_BIOS_APCB;
    put(entry, 4, 0x1000, 4);
    put(entry, 8, apcbOffset, 8);
    put(entry, 16, 0xFFFFFFFFFFFFFFFFULL, 8);
    const std::string pspDirectory = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>());
    const std::string biosDirectory =
        amdDirectory(AMD_BIOS_HEADER_SIGNATURE, std::vector<std::string>(1, entry), 1u << 29);
    bytes.replace(0x21000, pspDirectory.size(), pspDirectory);
    bytes.replace(0x22000, biosDirectory.size(), biosDirectory);
    const UINT32 efs = 0x20000;
    put(bytes, efs, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(bytes, efs + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), 0xFF021000, 4);
    put(bytes, efs + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS1_Entry), 0xFF022000, 4);
    return bytes;
}
