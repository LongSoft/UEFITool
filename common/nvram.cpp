/* nvram.cpp
 Copyright (c) 2016, Nikolaj Schlej. All rights reserved.

 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php.

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include "nvram.h"
#include "ubytearray.h"

//
// GUIDs mentioned in by nvram.h
//
extern const UByteArray ZERO_GUID // 00000000-0000-0000-0000-000000000000
    ("\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00", 16);
extern const UByteArray NVRAM_NVAR_STORE_FILE_GUID // CEF5B9A3-476D-497F-9FDC-E98143E0422C
    ("\xA3\xB9\xF5\xCE\x6D\x47\x7F\x49\x9F\xDC\xE9\x81\x43\xE0\x42\x2C", 16);
extern const UByteArray NVRAM_NVAR_EXTERNAL_DEFAULTS_FILE_GUID // 9221315B-30BB-46B5-813E-1B1BF4712BD3
    ("\x5B\x31\x21\x92\xBB\x30\xB5\x46\x81\x3E\x1B\x1B\xF4\x71\x2B\xD3", 16);
extern const UByteArray NVRAM_NVAR_PEI_EXTERNAL_DEFAULTS_FILE_GUID // 77D3DC50-D42B-4916-AC80-8F469035D150
    ("\x50\xDC\xD3\x77\x2B\xD4\x16\x49\xAC\x80\x8F\x46\x90\x35\xD1\x50", 16);
extern const UByteArray NVRAM_NVAR_BB_DEFAULTS_FILE_GUID // AF516361-B4C5-436E-A7E3-A149A31B1461
    ("\x61\x63\x51\xAF\xC5\xB4\x6E\x43\xA7\xE3\xA1\x49\xA3\x1B\x14\x61", 16);
extern const UByteArray NVRAM_MAIN_STORE_VOLUME_GUID // FFF12B8D-7696-4C8B-A985-2747075B4F50
    ("\x8D\x2B\xF1\xFF\x96\x76\x8B\x4C\xA9\x85\x27\x47\x07\x5B\x4F\x50", 16);
extern const UByteArray NVRAM_ADDITIONAL_STORE_VOLUME_GUID // 00504624-8A59-4EEB-BD0F-6B36E96128E0
    ("\x24\x46\x50\x00\x59\x8A\xEB\x4E\xBD\x0F\x6B\x36\xE9\x61\x28\xE0", 16);
extern const UByteArray NVRAM_SYSTEM_NV_DATA_VOLUME_GUID // D6E5092D-C7B2-4872-AF66-FDC0E6F95E78
    ("\x2D\x09\xE5\xD6\xB2\xC7\x72\x48\xAF\x66\xFD\xC0\xE6\xF9\x5E\x78", 16);
extern const UByteArray NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID // AAF32C78-947B-439A-A180-2E144EC37792
    ("\x78\x2C\xF3\xAA\x7B\x94\x9A\x43\xA1\x80\x2E\x14\x4E\xC3\x77\x92");
extern const UByteArray NVRAM_VSS2_STORE_GUID // DDCF3617-3275-4164-98B6-FE85707FFE7D
    ("\x17\x36\xCF\xDD\x75\x32\x64\x41\x98\xB6\xFE\x85\x70\x7F\xFE\x7D");
extern const UByteArray NVRAM_FDC_STORE_GUID // DDCF3616-3275-4164-98B6-FE85707FFE7D
    ("\x16\x36\xCF\xDD\x75\x32\x64\x41\x98\xB6\xFE\x85\x70\x7F\xFE\x7D");
extern const UByteArray EDKII_WORKING_BLOCK_SIGNATURE_GUID // 9E58292B-7C68-497D-0ACE6500FD9F1B95
    ("\x2B\x29\x58\x9E\x68\x7C\x7D\x49\x0A\xCE\x65\x00\xFD\x9F\x1B\x95", 16);
extern const UByteArray VSS2_WORKING_BLOCK_SIGNATURE_GUID // 9E58292B-7C68-497D-A0CE6500FD9F1B95
    ("\x2B\x29\x58\x9E\x68\x7C\x7D\x49\xA0\xCE\x65\x00\xFD\x9F\x1B\x95", 16);
extern const UByteArray FFS_PHOENIX_RAW_SECTION_EVSA_GUID // DAB78572-E8D1-4C3F-9A1E-F27E9CAF686D
    ("\x72\x85\xB7\xDA\xD1\xE8\x3F\x4C\x9A\x1E\xF2\x7E\x9C\xAF\x68\x6D", 16);


ItemInfo nvarAttributesInfo(const UINT8 attributes)
{
    static const std::vector<ItemInfo::BitName> names = {
        { NVRAM_NVAR_ENTRY_RUNTIME, "Runtime" },
        { NVRAM_NVAR_ENTRY_ASCII_NAME, "AsciiName" },
        { NVRAM_NVAR_ENTRY_GUID, "Guid" },
        { NVRAM_NVAR_ENTRY_DATA_ONLY, "DataOnly" },
        { NVRAM_NVAR_ENTRY_EXT_HEADER, "ExtHeader" },
        { NVRAM_NVAR_ENTRY_HW_ERROR_RECORD, "HwErrorRecord" },
        { NVRAM_NVAR_ENTRY_AUTH_WRITE, "AuthWrite" },
        { NVRAM_NVAR_ENTRY_VALID, "Valid" },
    };
    ItemInfo info;
    // All bits are the same in free space and in an erased entry, which says nothing about a variable
    if (attributes == 0 || attributes == NVRAM_NVAR_ENTRY_ERASED) {
        info.hex("Attributes", attributes, 2);
        return info;
    }
    info.bits("Attributes", attributes, names, 2);
    return info;
}

ItemInfo nvarExtendedAttributesInfo(const UINT8 attributes)
{
    static const std::vector<ItemInfo::BitName> names = {
        { NVRAM_NVAR_ENTRY_EXT_CHECKSUM, "Checksum" },
        { NVRAM_NVAR_ENTRY_EXT_AUTH_WRITE, "AuthWrite" },
        { NVRAM_NVAR_ENTRY_EXT_TIME_BASED, "TimeBasedAuthWrite" },
    };
    ItemInfo info;
    info.bits("Extended attributes", attributes, names, 2);
    return info;
}

ItemInfo vssAttributesInfo(const UINT32 attributes)
{
    static const std::vector<ItemInfo::BitName> names = {
        { NVRAM_VSS_VARIABLE_NON_VOLATILE, "NonVolatile" },
        { NVRAM_VSS_VARIABLE_BOOTSERVICE_ACCESS, "BootService" },
        { NVRAM_VSS_VARIABLE_RUNTIME_ACCESS, "Runtime" },
        { NVRAM_VSS_VARIABLE_HARDWARE_ERROR_RECORD, "HwErrorRecord" },
        { NVRAM_VSS_VARIABLE_AUTHENTICATED_WRITE_ACCESS, "AuthWrite" },
        { NVRAM_VSS_VARIABLE_TIME_BASED_AUTHENTICATED_WRITE_ACCESS, "TimeBasedAuthWrite" },
        { NVRAM_VSS_VARIABLE_APPEND_WRITE, "AppendWrite" },
        { NVRAM_VSS_VARIABLE_APPLE_DATA_CHECKSUM, "AppleChecksum" },
    };
    ItemInfo info;
    info.bits("Attributes", attributes, names, 8);
    return info;
}

UString efiTimeToUString(const EFI_TIME & time)
{
    return usprintf("%04u-%02u-%02uT%02u:%02u:%02u.%u", time.Year, time.Month, time.Day, time.Hour, time.Minute,
                    time.Second, time.Nanosecond);
}
