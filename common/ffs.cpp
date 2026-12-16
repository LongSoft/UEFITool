/* ffs.cpp

 Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHWARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 */

#include <cstdio>

#include "ffs.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_section.h"
#include "guiddatabase.h"
#include "ubytearray.h"
#include "utility.h"

//
// GUIDs mentioned in by ffs.h
//

extern const UByteArray EFI_CERT_TYPE_RSA2048_SHA256_GUID // A7717414-C616-4977-9420-844712A735BF
    ("\x14\x74\x71\xA7\x16\xC6\x77\x49\x94\x20\x84\x47\x12\xA7\x35\xBF");
extern const UByteArray EFI_CERT_TYPE_RSA3072_SHA384_GUID // 2F1D5145-AC95-4706-95DD-05B76E0AF02C
    ("\x45\x51\x1D\x2F\x95\xAC\x06\x47\x95\xDD\x05\xB7\x6E\x0A\xF0\x2C", 16);
extern const UByteArray EFI_CERT_TYPE_RSA4096_SHA384_GUID // 455C098C-77AA-4FE2-A920-A8DC1239BBBA
    ("\x8C\x09\x5C\x45\xAA\x77\xE2\x4F\xA9\x20\xA8\xDC\x12\x39\xBB\xBA", 16);
extern const UByteArray EFI_CERT_TYPE_PKCS7_GUID // 4AAFD29D-68DF-49EE-8AA9-347D375665A7
    ("\x9D\xD2\xAF\x4A\xDF\x68\xEE\x49\x8A\xA9\x34\x7D\x37\x56\x65\xA7", 16);
extern const UByteArray EFI_HASH_ALGORITHM_SHA256_GUID // 51AA59DE-FDF2-4EA3-BC63-875FB7842EE9
    ("\xde\x59\xAA\x51\xF2\xFD\xA3\x4E\xBC\x63\x87\x5F\xB7\x84\x2E\xE9");

VOID uint32ToUint24(UINT32 size, UINT8* ffsSize)
{
    ffsSize[2] = (UINT8)((size) >> 16U);
    ffsSize[1] = (UINT8)((size) >> 8U);
    ffsSize[0] = (UINT8)((size));
}

UINT32 uint24ToUint32(const UINT8* ffsSize)
{
    return (UINT32)ffsSize[0] + ((UINT32)ffsSize[1] << 8U) + ((UINT32)ffsSize[2] << 16U);
}

UString guidToUString(const EFI_GUID guid, bool convertToString)
{
    if (convertToString) {
        UString readableName = guidDatabaseLookup(guid);
        if (!readableName.isEmpty())
            return readableName;
    }

    return usprintf("%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X", guid.Data1, guid.Data2, guid.Data3,
                    guid.Data4[0], guid.Data4[1], guid.Data4[2], guid.Data4[3], guid.Data4[4], guid.Data4[5],
                    guid.Data4[6], guid.Data4[7]);
}

bool ustringToGuid(const UString & str, EFI_GUID & guid)
{
    unsigned long p0;
    unsigned p1, p2, p3, p4, p5, p6, p7, p8, p9, p10;

    int err = std::sscanf(str.toLocal8Bit(), "%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X", &p0, &p1, &p2,
                          &p3, &p4, &p5, &p6, &p7, &p8, &p9, &p10);
    if (err == 0)
        return false;

    guid.Data1 = (UINT32)p0;
    guid.Data2 = (UINT16)p1;
    guid.Data3 = (UINT16)p2;
    guid.Data4[0] = (UINT8)p3;
    guid.Data4[1] = (UINT8)p4;
    guid.Data4[2] = (UINT8)p5;
    guid.Data4[3] = (UINT8)p6;
    guid.Data4[4] = (UINT8)p7;
    guid.Data4[5] = (UINT8)p8;
    guid.Data4[6] = (UINT8)p9;
    guid.Data4[7] = (UINT8)p10;

    return true;
}

UString fileTypeToUString(const UINT8 type)
{
    switch (type) {
        case EFI_FV_FILETYPE_RAW:                   return UString("Raw");
        case EFI_FV_FILETYPE_FREEFORM:              return UString("Freeform");
        case EFI_FV_FILETYPE_SECURITY_CORE:         return UString("SEC core");
        case EFI_FV_FILETYPE_PEI_CORE:              return UString("PEI core");
        case EFI_FV_FILETYPE_DXE_CORE:              return UString("DXE core");
        case EFI_FV_FILETYPE_PEIM:                  return UString("PEI module");
        case EFI_FV_FILETYPE_DRIVER:                return UString("DXE driver");
        case EFI_FV_FILETYPE_COMBINED_PEIM_DRIVER:  return UString("Combined PEI/DXE");
        case EFI_FV_FILETYPE_APPLICATION:           return UString("Application");
        case EFI_FV_FILETYPE_MM:                    return UString("SMM module");
        case EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE: return UString("Volume image");
        case EFI_FV_FILETYPE_COMBINED_MM_DXE:       return UString("Combined SMM/DXE");
        case EFI_FV_FILETYPE_MM_CORE:               return UString("SMM core");
        case EFI_FV_FILETYPE_MM_STANDALONE:         return UString("MM standalone module");
        case EFI_FV_FILETYPE_MM_CORE_STANDALONE:    return UString("MM standalone core");
        case EFI_FV_FILETYPE_PAD:                   return UString("Pad");
        case PHOENIX_FILETYPE_FLASH_CODE:           return UString("Phoenix flash code");
    };
    return usprintf("Unknown %02Xh", type);
}

UString sectionTypeToUString(const UINT8 type)
{
    switch (type) {
        case EFI_SECTION_COMPRESSION:           return UString("Compressed");
        case EFI_SECTION_GUID_DEFINED:          return UString("GUID defined");
        case EFI_SECTION_DISPOSABLE:            return UString("Disposable");
        case EFI_SECTION_PE32:                  return UString("PE32 image");
        case EFI_SECTION_PIC:                   return UString("PIC image");
        case EFI_SECTION_TE:                    return UString("TE image");
        case EFI_SECTION_DXE_DEPEX:             return UString("DXE dependency");
        case EFI_SECTION_VERSION:               return UString("Version");
        case EFI_SECTION_USER_INTERFACE:        return UString("UI");
        case EFI_SECTION_COMPATIBILITY16:       return UString("16-bit image");
        case EFI_SECTION_FIRMWARE_VOLUME_IMAGE: return UString("Volume image");
        case EFI_SECTION_FREEFORM_SUBTYPE_GUID: return UString("Freeform subtype GUID");
        case EFI_SECTION_RAW:                   return UString("Raw");
        case EFI_SECTION_PEI_DEPEX:             return UString("PEI dependency");
        case EFI_SECTION_MM_DEPEX:              return UString("MM dependency");
        case INSYDE_SECTION_POSTCODE:           return UString("Insyde postcode");
        case PHOENIX_SECTION_POSTCODE:          return UString("Phoenix postcode");
        case PHOENIX_SECTION_PE32:              return UString("Phoenix PE32 image");
        case PHOENIX_SECTION_CODE_REFERENCE:    return UString("Phoenix code reference");
    }
    return usprintf("Unknown %02Xh", type);
}
