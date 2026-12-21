/* fuzz_common.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Shared parts of the libFuzzer targets: the check every target runs on its image, and images that put the
 fuzz input where one parser looks for its data, so that fuzzing spends its time in that parser.
 */

#ifndef FUZZ_COMMON_H
#define FUZZ_COMMON_H

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "../../common/formats/amd/amd_efs.h"
#include "../../common/formats/amd/amd_psp_directory.h"
#include "../../common/formats/intel/intel_flash_descriptor.h"
#include "../../common/ffsparser.h"
#include "../../common/ffsreport.h"
#include "../../common/formats/intel/intel_fit.h"
#include "../../common/formats/uefi/uefi_fmp_capsule.h"
#include "../../common/nvramparser.h"
#include "../../common/parserinvariants.h"
#include "../../common/third-party/LZMA/LzmaCompress.h"
#include "../../common/third-party/LZMA/LzmaDecompress.h"
#include "../../common/utility.h"
#include "../../common/formats/uefi/uefi_capsule.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/formats/uefi/uefi_volume.h"
#include "../../common/formats/ami/ami_nvar.h"

// Parses the image, aborts on the first invariant violation, then builds the text report UEFIExtract writes.
// With UEFITOOL_FUZZ_IMAGE set, the image is saved there first, to turn an input into a regression image.
inline void parseAndCheck(const UByteArray & image, const bool bruteForce = false)
{
    if (const char* path = getenv("UEFITOOL_FUZZ_IMAGE")) {
        if (FILE* f = fopen(path, "wb")) {
            fwrite(image.constData(), 1, (size_t)image.size(), f);
            fclose(f);
        }
    }
    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(bruteForce);
    (void)parser.parse(image);

    ParserInvariants invariants(&model);
    const std::vector<InvariantViolation> violations = invariants.verify(image);
    if (!violations.empty()) {
        const InvariantViolation & v = violations[0];
        fprintf(stderr, "PARSER INVARIANT VIOLATED: %s [%s] %s\n", static_cast<const char*>(v.rule.toLocal8Bit()),
                static_cast<const char*>(ParserInvariants::itemPath(v.index).toLocal8Bit()),
                static_cast<const char*>(v.text.toLocal8Bit()));
        abort();
    }

    FfsReport report(&model);
    (void)report.generate(parser.getBruteForceFinds());
}

namespace FuzzImage {

inline void put(UByteArray & b, UINT32 offset, UINT64 value, UINT32 size)
{
    char* p = b.data() + offset;
    for (UINT32 i = 0; i < size; i++)
        p[i] = (char)(value >> (8 * i));
}

inline void putBytes(UByteArray & b, UINT32 offset, const UByteArray & bytes)
{
    std::copy(bytes.constData(), bytes.constData() + bytes.size(), b.data() + offset);
}

// FFSv2-style volume with the given file system GUID around the body, erase polarity 1, valid checksum
inline UByteArray volume(const UByteArray & fileSystemGuid, const UByteArray & body)
{
    // The block map has one entry and the terminating zero entry
    UByteArray header(sizeof(EFI_FIRMWARE_VOLUME_HEADER) + 2 * sizeof(EFI_FV_BLOCK_MAP_ENTRY), '\0');
    const UINT32 length = (UINT32)ALIGN8(header.size() + body.size());
    UByteArray v(length, '\xFF');
    putBytes(header, 0x10, fileSystemGuid);
    put(header, 0x20, length, 8);
    put(header, 0x28, EFI_FV_SIGNATURE, 4);
    put(header, 0x2C, 0x0004FEFF, 4);
    put(header, 0x30, header.size(), 2);
    put(header, 0x37, 2, 1);
    put(header, 0x38, length / 8, 4);
    put(header, 0x3C, 8, 4);
    put(header, 0x32, calculateChecksum16(reinterpret_cast<const UINT16*>(header.constData()), header.size()), 2);
    putBytes(v, 0, header);
    putBytes(v, header.size(), body);
    return v;
}

// FFS file with a valid header checksum and no data checksum
inline UByteArray file(const UByteArray & guid, UINT8 type, const UByteArray & body)
{
    UByteArray f = guid + UByteArray(sizeof(EFI_FFS_FILE_HEADER) - guid.size(), '\0') + body;
    put(f, 0x12, type, 1);
    put(f, 0x14, f.size(), 3);
    const UINT8 headerChecksum =
        calculateChecksum8(reinterpret_cast<const UINT8*>(f.constData()), sizeof(EFI_FFS_FILE_HEADER));
    put(f, 0x10, headerChecksum, 1);
    put(f, 0x11, FFS_FIXED_CHECKSUM2, 1);
    put(f, 0x17, (UINT8) ~(EFI_FILE_HEADER_CONSTRUCTION | EFI_FILE_HEADER_VALID | EFI_FILE_DATA_VALID), 1);
    return f;
}

// The body of an NVRAM volume, where VSS, VSS2, FTW, FDC, EVSA, Apple and Phoenix stores are found
inline UByteArray nvramVolume(const UByteArray & body)
{
    return volume(NVRAM_MAIN_STORE_VOLUME_GUID, body);
}

// The body of an AMI NVAR store file
inline UByteArray nvarStoreVolume(const UByteArray & body)
{
    return volume(EFI_FIRMWARE_FILE_SYSTEM2_GUID, file(NVRAM_NVAR_STORE_FILE_GUID, EFI_FV_FILETYPE_RAW, body));
}

// The ME region of a v1 descriptor image, padded to whole 4 KB blocks, then a BIOS region with an empty volume
inline UByteArray meImage(const UByteArray & me)
{
    const UINT32 meBlocks = (UINT32)(me.size() + 0xFFF) / 0x1000 + (me.isEmpty() ? 1 : 0);
    UByteArray image((1 + meBlocks + 1) * 0x1000, '\xFF');
    const UByteArray bios = volume(EFI_FIRMWARE_FILE_SYSTEM2_GUID, UByteArray(0x1000 - 0x48, '\xFF'));
    putBytes(image, (1 + meBlocks) * 0x1000, bios);
    UByteArray descriptor(0x1000 - 0x10, '\0');
    put(descriptor, 0x00, FLASH_DESCRIPTOR_SIGNATURE, 4);
    put(descriptor, 0x04, 0x02040003, 4);   // components at 30h, regions at 40h, 3 regions
    put(descriptor, 0x08, 0x00000006, 4);   // masters at 60h
    put(descriptor, 0x34, 1 + meBlocks, 2); // BIOS base and limit
    put(descriptor, 0x36, 1 + meBlocks, 2);
    put(descriptor, 0x38, 1, 2); // ME base and limit
    put(descriptor, 0x3A, meBlocks, 2);
    putBytes(image, 0x10, descriptor);
    putBytes(image, 0x1000, me);
    return image;
}

// A volume that ends at 4 GB, with the input at a fixed address and the FIT pointer of the VTF pointing at it.
// The first 8 bytes of the input become the FIT signature, the rest is the FIT and the structures it points to.
const UINT32 FIT_VOLUME_SIZE = 0x80000;
const UINT32 FIT_INPUT_OFFSET = 0x60;
const UINT32 FIT_INPUT_MAX_SIZE = FIT_VOLUME_SIZE - 2 * FIT_INPUT_OFFSET;
const UINT32 FIT_INPUT_ADDRESS = (UINT32)(0x100000000ULL - FIT_VOLUME_SIZE + FIT_INPUT_OFFSET);

inline UByteArray fitVolume(const UByteArray & fit)
{
    UByteArray body(FIT_INPUT_MAX_SIZE, '\xFF');
    putBytes(body, 0, fit.left(FIT_INPUT_MAX_SIZE));
    put(body, 0, INTEL_FIT_SIGNATURE, 8);
    UByteArray vtfBody(FIT_INPUT_OFFSET - sizeof(EFI_FFS_FILE_HEADER), '\xFF');
    put(vtfBody, vtfBody.size() - INTEL_FIT_POINTER_OFFSET, FIT_INPUT_ADDRESS, 8);
    const UByteArray rawFileGuid(16, '\x46');
    return volume(EFI_FIRMWARE_FILE_SYSTEM2_GUID,
                  file(rawFileGuid, EFI_FV_FILETYPE_RAW, body)
                      + file(EFI_FFS_VOLUME_TOP_FILE_GUID, EFI_FV_FILETYPE_RAW, vtfBody));
}

// A 256 KB AMD image with the input where the PSP looks for its embedded firmware structure. The first 4 bytes
// of the input become its signature, and physical addresses from FFFE0000h on point into the input.
const UINT32 AMD_IMAGE_SIZE = 0x40000;
const UINT32 AMD_INPUT_MAX_SIZE = AMD_IMAGE_SIZE - AMD_EMBEDDED_FIRMWARE_OFFSET;

inline UByteArray amdImage(const UByteArray & input)
{
    UByteArray image(AMD_IMAGE_SIZE, '\xFF');
    putBytes(image, AMD_EMBEDDED_FIRMWARE_OFFSET, input.left(AMD_INPUT_MAX_SIZE));
    put(image, AMD_EMBEDDED_FIRMWARE_OFFSET, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    return image;
}

// The largest container of split code the split-code target takes. The joiner reads it whole on every run, so
// larger ones slow the runs down without reaching more of the code
const UINT32 SPLIT_CODE_INPUT_MAX_SIZE = 0x10000;

inline UByteArray section(UINT8 type, const UByteArray & body)
{
    UByteArray s(sizeof(EFI_COMMON_SECTION_HEADER), '\0');
    put(s, 0, s.size() + body.size(), sizeof(EFI_COMMON_SECTION_HEADER::Size));
    put(s, offsetof(EFI_COMMON_SECTION_HEADER, Type), type, 1);
    return s + body;
}

// A volume with a file that holds the input packed as older Intel firmware packs split code: LZMA in a compressed
// section, behind 4 bytes that the parser skips. An input the compressor refuses gives an empty volume
inline UByteArray splitCodeVolume(const UByteArray & container)
{
    // The compressor wants room for the worst case of the data behind the LZMA header
    const UINT32 room = (UINT32)(container.size() + container.size() / 3 + 128 + LZMA_HEADER_SIZE);
    UByteArray packed(room, '\0');
    UINT32 packedSize = room;
    const USTATUS result =
        LzmaCompress(reinterpret_cast<const UINT8*>(container.constData()), (UINT32)container.size(),
                     reinterpret_cast<UINT8*>(packed.data()), &packedSize, SPLIT_CODE_INPUT_MAX_SIZE);
    if (result != U_SUCCESS)
        return volume(EFI_FIRMWARE_FILE_SYSTEM2_GUID, UByteArray());

    UByteArray body(sizeof(EFI_COMPRESSION_SECTION), '\0');
    put(body, 0, container.size(), 4);
    put(body, 4, EFI_CUSTOMIZED_COMPRESSION, 1);
    body += UByteArray(sizeof(UINT32), '\0') + packed.left((int32_t)packedSize);
    const UByteArray fileGuid(16, '\x53');
    return volume(EFI_FIRMWARE_FILE_SYSTEM2_GUID,
                  file(fileGuid, EFI_FV_FILETYPE_FREEFORM, section(EFI_SECTION_COMPRESSION, body)));
}

// The largest signature the PKCS#7 target takes. Real ones, with their certificates, are a few kilobytes
const UINT32 PKCS7_INPUT_MAX_SIZE = 0x4000;

// The data the PKCS#7 target verifies its input against: what the test signatures of the unit tests sign, a text
// and then a monotonic count of 1, so seeds made from them reach a valid signature
inline UByteArray pkcs7SignedText()
{
    static const char text[] = "Payload of an update image signed for a test";
    return UByteArray(text, sizeof(text) - 1);
}

// An FMP capsule with a payload whose PKCS#7 signature is the input, in front of the text it signs
inline UByteArray fmpCapsule(const UByteArray & signature)
{
    // 4AAFD29D-68DF-49EE-8AA9-347D375665A7
    const UByteArray pkcs7Type("\x9D\xD2\xAF\x4A\xDF\x68\xEE\x49\x8A\xA9\x34\x7D\x37\x56\x65\xA7", 16);
    const UINT32 countSize = sizeof(UEFI_FMP_AUTHENTICATION::MonotonicCount);
    UByteArray authentication(sizeof(UEFI_FMP_AUTHENTICATION), '\0');
    put(authentication, 0, 1, countSize);
    put(authentication, countSize, authentication.size() - countSize + signature.size(), 4);
    put(authentication, offsetof(UEFI_FMP_AUTHENTICATION, Revision), 0x0200, 2); // Revision of the certificate
    put(authentication, offsetof(UEFI_FMP_AUTHENTICATION, CertificateType), WIN_CERT_TYPE_EFI_GUID, 2);
    putBytes(authentication, offsetof(UEFI_FMP_AUTHENTICATION, CertificateGuid), pkcs7Type);
    const UByteArray image = authentication + signature + pkcs7SignedText();

    UByteArray payload(UEFI_FMP_IMAGE_VERSION_2_SIZE, '\0');
    put(payload, 0, UEFI_FMP_IMAGE_VERSION_2, 4);
    put(payload, offsetof(UEFI_FMP_IMAGE_HEADER, UpdateImageIndex), 1, 1);
    put(payload, offsetof(UEFI_FMP_IMAGE_HEADER, UpdateImageSize), image.size(), 4);
    UByteArray list(sizeof(UEFI_FMP_CAPSULE_HEADER) + sizeof(UINT64), '\0');
    put(list, 0, UEFI_FMP_CAPSULE_VERSION, 4);
    put(list, offsetof(UEFI_FMP_CAPSULE_HEADER, PayloadItemCount), 1, 2);
    put(list, sizeof(UEFI_FMP_CAPSULE_HEADER), list.size(), sizeof(UINT64));
    UByteArray header(sizeof(EFI_CAPSULE_HEADER), '\0');
    putBytes(header, 0, EFI_FMP_CAPSULE_GUID);
    put(header, offsetof(EFI_CAPSULE_HEADER, HeaderSize), header.size(), 4);
    put(header, offsetof(EFI_CAPSULE_HEADER, CapsuleImageSize),
        header.size() + list.size() + payload.size() + image.size(), 4);
    return header + list + payload + image;
}

} // namespace FuzzImage

#endif // FUZZ_COMMON_H
