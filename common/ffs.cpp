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
#include "guiddatabase.h"
#include "ubytearray.h"
#include "utility.h"

//
// GUIDs mentioned in by ffs.h
//
// Standard FMP capsule GUID
extern const UByteArray EFI_FMP_CAPSULE_GUID // 6DCBD5ED-E82D-4C44-BDA1-7194199AD92A
    ("\xED\xD5\xCB\x6D\x2D\xE8\x44\x4C\xBD\xA1\x71\x94\x19\x9A\xD9\x2A", 16);
// Standard EFI capsule GUID
extern const UByteArray EFI_CAPSULE_GUID // 3B6686BD-0D76-4030-B70E-B5519E2FC5A0
    ("\xBD\x86\x66\x3B\x76\x0D\x30\x40\xB7\x0E\xB5\x51\x9E\x2F\xC5\xA0", 16);
// Intel capsule GUID
extern const UByteArray INTEL_CAPSULE_GUID // 539182B9-ABB5-4391-B69A-E3A943F72FCC
    ("\xB9\x82\x91\x53\xB5\xAB\x91\x43\xB6\x9A\xE3\xA9\x43\xF7\x2F\xCC", 16);
// Lenovo capsule GUID
extern const UByteArray LENOVO_CAPSULE_GUID // E20BAFD3-9914-4F4F-9537-3129E090EB3C
    ("\xD3\xAF\x0B\xE2\x14\x99\x4F\x4F\x95\x37\x31\x29\xE0\x90\xEB\x3C", 16);
// Another Lenovo capsule GUID
extern const UByteArray LENOVO2_CAPSULE_GUID // 25B5FE76-8243-4A5C-A9BD-7EE3246198B5
    ("\x76\xFE\xB5\x25\x43\x82\x5C\x4A\xA9\xBD\x7E\xE3\x24\x61\x98\xB5", 16);
// Toshiba capsule GUID
extern const UByteArray TOSHIBA_CAPSULE_GUID // 3BE07062-1D51-45D2-832B-F093257ED461
    ("\x62\x70\xE0\x3B\x51\x1D\xD2\x45\x83\x2B\xF0\x93\x25\x7E\xD4\x61", 16);
// AMI Aptio signed extended capsule GUID
extern const UByteArray APTIO_SIGNED_CAPSULE_GUID // 4A3CA68B-7723-48FB-803D-578CC1FEC44D
    ("\x8B\xA6\x3C\x4A\x23\x77\xFB\x48\x80\x3D\x57\x8C\xC1\xFE\xC4\x4D", 16);
// AMI Aptio unsigned extended capsule GUID
extern const UByteArray APTIO_UNSIGNED_CAPSULE_GUID // 14EEBB90-890A-43DB-AED1-5D3C4588A418
    ("\x90\xBB\xEE\x14\x0A\x89\xDB\x43\xAE\xD1\x5D\x3C\x45\x88\xA4\x18", 16);
// AMI firmware key file GUID
extern const UByteArray AMI_FW_KEY_FILE_GUID // 3FEEC852-F14C-4E7F-97FD-4C3A8C5BBECC
    ("\x52\xC8\xEE\x3F\x4C\xF1\x7F\x4E\x97\xFD\x4C\x3A\x8C\x5B\xBE\xCC", 16);

extern const UByteArray MSI_FW_CAPSULE_HEADER_FILE_GUID // 414D94AD-998D-47D2-BFCD-4E882241DE32
    ("\xAD\x94\x4D\x41\x8D\x99\xD2\x47\xBF\xCD\x4E\x88\x22\x41\xDE\x32", 16);
// Standard file system GUIDs
extern const UByteArray EFI_FIRMWARE_FILE_SYSTEM_GUID // 7A9354D9-0468-444A-81CE-0BF617D890DF
    ("\xD9\x54\x93\x7A\x68\x04\x4A\x44\x81\xCE\x0B\xF6\x17\xD8\x90\xDF", 16);
extern const UByteArray EFI_FIRMWARE_FILE_SYSTEM2_GUID // 8C8CE578-8A3D-4F1C-9935-896185C32DD3
    ("\x78\xE5\x8C\x8C\x3D\x8A\x1C\x4F\x99\x35\x89\x61\x85\xC3\x2D\xD3", 16);
extern const UByteArray EFI_FIRMWARE_FILE_SYSTEM3_GUID // 5473C07A-3DCB-4DCA-BD6F-1E9689E7349A
    ("\x7A\xC0\x73\x54\xCB\x3D\xCA\x4D\xBD\x6F\x1E\x96\x89\xE7\x34\x9A", 16);
// Vendor-specific file system GUIDs
extern const UByteArray EFI_APPLE_IMMUTABLE_FV_GUID // 04ADEEAD-61FF-4D31-B6BA-64F8BF901F5A
    ("\xAD\xEE\xAD\x04\xFF\x61\x31\x4D\xB6\xBA\x64\xF8\xBF\x90\x1F\x5A", 16);
extern const UByteArray EFI_APPLE_AUTHENTICATION_FV_GUID // BD001B8C-6A71-487B-A14F-0C2A2DCF7A5D
    ("\x8C\x1B\x00\xBD\x71\x6A\x7B\x48\xA1\x4F\x0C\x2A\x2D\xCF\x7A\x5D", 16);
extern const UByteArray EFI_APPLE_MICROCODE_VOLUME_GUID // 153D2197-29BD-44DC-AC59-887F70E41A6B
    ("\x97\x21\x3D\x15\xBD\x29\xDC\x44\xAC\x59\x88\x7F\x70\xE4\x1A\x6B", 16);
extern const UByteArray EFI_APPLE_E3B980A9_FV_GUID // E3B980A9-5FE3-48E5-9B92-2798385A9027
    ("\xA9\x80\xB9\xE3\xE3\x5F\xE5\x48\x9B\x92\x27\x98\x38\x5A\x90\x27", 16);
extern const UByteArray EFI_APPLE_ROM_INFO_FILE_GUID // B535ABF6-967D-43F2-B494-A1EB8E21A28E
    ("\xF6\xAB\x35\xB5\x7D\x96\xF2\x43\xB4\x94\xA1\xEB\x8E\x21\xA2\x8E", 16);
extern const UByteArray EFI_INTEL_FILE_SYSTEM_GUID // AD3FFFFF-D28B-44C4-9F13-9EA98A97F9F0
    ("\xFF\xFF\x3F\xAD\x8B\xD2\xC4\x44\x9F\x13\x9E\xA9\x8A\x97\xF9\xF0", 16);
extern const UByteArray EFI_INTEL_FILE_SYSTEM2_GUID // D6A1CD70-4B33-4994-A6EA-375F2CCC5437
    ("\x70\xCD\xA1\xD6\x33\x4B\x94\x49\xA6\xEA\x37\x5F\x2C\xCC\x54\x37", 16);
extern const UByteArray EFI_SONY_FILE_SYSTEM_GUID // 4F494156-AED6-4D64-A537-B8A5557BCEEC
    ("\x56\x41\x49\x4F\xD6\xAE\x64\x4D\xA5\x37\xB8\xA5\x55\x7B\xCE\xEC", 16);
extern const UByteArray EFI_HP_FILE_SYSTEM_GUID // 372B56DF-CC9F-4817-AB97-0A10A92CEAA5
    ("\xDF\x56\x2B\x37\x9F\xCC\x17\x48\xAB\x97\x0A\x10\xA9\x2C\xEA\xA5", 16);
extern const UByteArray EFI_LENOVO_IA32_FILE_SYSTEM_GUID // 16B45DA2-7D70-4AEA-A58D-760E9ECB841D
    ("\xA2\x5D\xB4\x16\x70\x7D\xEA\x4A\xA5\x8D\x76\x0E\x9E\xCB\x84\x1D", 16);
extern const UByteArray EFI_LENOVO_X64_FILE_SYSTEM_GUID // E360BDBA-C3CE-46BE-8F37-B231E5CB9F35
    ("\xBA\xBD\x60\xE3\xCE\xC3\xBE\x46\x8F\x37\xB2\x31\xE5\xCB\x9F\x35", 16);
// PEI apriori file
extern const UByteArray EFI_PEI_APRIORI_FILE_GUID // 1B45CC0A-156A-428A-AF62-49864DA0E6E6
    ("\x0A\xCC\x45\x1B\x6A\x15\x8A\x42\xAF\x62\x49\x86\x4D\xA0\xE6\xE6", 16);
// DXE apriori file
extern const UByteArray EFI_DXE_APRIORI_FILE_GUID // FC510EE7-FFDC-11D4-BD41-0080C73C8881
    ("\xE7\x0E\x51\xFC\xDC\xFF\xD4\x11\xBD\x41\x00\x80\xC7\x3C\x88\x81", 16);
// Volume top file
extern const UByteArray EFI_FFS_VOLUME_TOP_FILE_GUID // 1BA0062E-C779-4582-8566-336AE8F78F09
    ("\x2E\x06\xA0\x1B\x79\xC7\x82\x45\x85\x66\x33\x6A\xE8\xF7\x8F\x09", 16);
// Padding file GUID
extern const UByteArray EFI_FFS_PAD_FILE_GUID // E4536585-7909-4A60-B5C6-ECDEA6EBFB5
    ("\x85\x65\x53\xE4\x09\x79\x60\x4A\xB5\xC6\xEC\xDE\xA6\xEB\xFB\x54", 16);
// AMI DXE core file
extern const UByteArray AMI_CORE_DXE_GUID // 5AE3F37E-4EAE-41AE-8240-35465B5E81EB
    ("\x7E\xF3\xE3\x5A\xAE\x4E\xAE\x41\x82\x40\x35\x46\x5B\x5E\x81\xEB", 16);
// EDK2 DXE core file
extern const UByteArray EFI_DXE_CORE_GUID // D6A2CB7F-6A18-4E2F-B43B-9920A733700A
    ("\x7F\xCB\xA2\xD6\x18\x6A\x2F\x4E\xB4\x3B\x99\x20\xA7\x33\x70\x0A", 16);
// AMD compressed raw file
extern const UByteArray AMD_COMPRESSED_RAW_FILE_GUID // 20BC8AC9-94D1-4208-AB28-5D673FD73487
    ("\xC9\x8A\xBC\x20\xD1\x94\x08\x42\xAB\x28\x5D\x67\x3F\xD7\x34\x87", 16);

// TE/PE files containing AMD microcode
extern const UByteArray AMD_MICROCODE_FILE_GUID // DE3E049C-A218-4891-8658-5FC0FA84C788
    ("\x9C\x04\x3E\xDE\x18\xA2\x91\x48\x86\x58\x5F\xC0\xFA\x84\xC7\x88", 16);

// Insyde Flash Device Map GUIDs
extern const UByteArray INSYDE_FLASH_MAP_REGION_AUX_FV_GUID // 8CC7CC2D-C926-473B-B9D7-B297BB0FCA5F
    ("\x2D\xCC\xC7\x8C\x26\xC9\x3B\x47\xB9\xD7\xB2\x97\xBB\x0F\xCA\x5F", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_BOOT_FV_GUID // E3D76D56-988A-4D6B-8913-64F2DF1DF6A6
    ("\x56\x6D\xD7\xE3\x8A\x98\x6B\x4D\x89\x13\x64\xF2\xDF\x1D\xF6\xA6", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_BVDT_GUID // 32415DFC-D106-48C7-9EB5-806C114DD107
    ("\xFC\x5D\x41\x32\x06\xD1\xC7\x48\x9E\xB5\x80\x6C\x11\x4D\xD1\x07", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_EC_GUID // A73EF3BF-33CC-43A9-B39C-A912C7489A57
    ("\xBF\xF3\x3E\xA7\xCC\x33\xA9\x43\xB3\x9C\xA9\x12\xC7\x48\x9A\x57", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_FTW_BACKUP_GUID // B78E15D3-F0A5-4248-8E2F-D3157AEF8836
    ("\xD3\x15\x8E\xB7\xA5\xF0\x48\x42\x8E\x2F\xD3\x15\x7A\xEF\x88\x36", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_FTW_STATE_GUID // C8416E04-9934-4079-BE9A-39F8D6028498
    ("\x04\x6E\x41\xC8\x34\x99\x79\x40\xBE\x9A\x39\xF8\xD6\x02\x84\x98", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_FV_GUID // B5E8E758-A7E6-4C8B-AB85-FF2A959B99BA
    ("\x58\xE7\xE8\xB5\xE6\xA7\x8B\x4C\xAB\x85\xFF\x2A\x95\x9B\x99\xBA", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_FV_OTHER_GUID // A36CBFED-0A2F-4A9D-823C-3C498C06DDD1
    ("\xED\xBF\x6C\xA3\x2F\x0A\x9D\x4A\x82\x3C\x3C\x49\x8C\x06\xDD\xD1", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_FLASH_DEVICE_MAP_GUID // F078C1A0-FC52-4C3F-BE1F-D688815A62C0
    ("\xA0\xC1\x78\xF0\x52\xFC\x3F\x4C\xBE\x1F\xD6\x88\x81\x5A\x62\xC0", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_GPNV_GUID // 29280631-623B-43E4-BCA1-005214C483A6
    ("\x31\x06\x28\x29\x3B\x62\xE4\x43\xBC\xA1\x00\x52\x14\xC4\x83\xA6", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_LICENSE_GUID // 1AB43FAF-4988-47B9-969B-3E31587A75DE
    ("\xAF\x3F\xB4\x1A\x88\x49\xB9\x47\x96\x9B\x3E\x31\x58\x7A\x75\xDE", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_LOGO_GUID // DACFAB69-F977-4784-8AD8-7724A6F4B440
    ("\x69\xAB\xCF\xDA\x77\xF9\x84\x47\x8A\xD8\x77\x24\xA6\xF4\xB4\x40", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_MICROCODE_GUID // B49866F8-8CD2-49E4-A16D-B60FBEC31C4B
    ("\xF8\x66\x98\xB4\xD2\x8C\xE4\x49\xA1\x6D\xB6\x0F\xBE\xC3\x1C\x4B", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_MSDM_TABLE_GUID // B344EB1A-F97E-4F14-A1E1-7E63BC40C8CE
    ("\x1A\xEB\x44\xB3\x7E\xF9\x14\x4F\xA1\xE1\x7E\x63\xBC\x40\xC8\xCE", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_MULTI_CONFIG_GUID // 5994B592-2F14-48D5-BB40-BD27969C7780
    ("\x92\xB5\x94\x59\x14\x2F\xD5\x48\xBB\x40\xBD\x27\x96\x9C\x77\x80", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_ODM_GUID // A42C1051-73B5-41A9-B635-0CC51C8272F8
    ("\x51\x10\x2C\xA4\xB5\x73\xA9\x41\xB6\x35\x0C\xC5\x1C\x82\x72\xF8", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_OEM_GUID // 2FD91AD6-D8E3-4FD6-B679-3030E86AE57A
    ("\xD6\x1A\xD9\x2F\xE3\xD8\xD6\x4F\xB6\x79\x30\x30\xE8\x6A\xE5\x7A", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_PASSWORD_GUID // C0027E32-8EE5-4D17-9B28-BA50166C4CB4
    ("\x32\x7E\x02\xC0\xE5\x8E\x17\x4D\x9B\x28\xBA\x50\x16\x6C\x4C\xB4", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_SMBIOS_EVENT_LOG_GUID // B95D2198-8E70-4CDC-937D-9A3F795F9905
    ("\x98\x21\x5D\xB9\x70\x8E\xDC\x4C\x93\x7D\x9A\x3F\x79\x5F\x99\x05", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_SMBIOS_UPDATE_GUID // 8964FEDC-6FE7-4E1E-A55E-FF821D71FFCF
    ("\xDC\xFE\x64\x89\xE7\x6F\x1E\x4E\xA5\x5E\xFF\x82\x1D\x71\xFF\xCF", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_VAR_GUID // 773C5374-81D1-4D43-B293-F3D74F181D6B
    ("\x74\x53\x3C\x77\xD1\x81\x43\x4D\xB2\x93\xF3\xD7\x4F\x18\x1D\x6B", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_VAR_DEFAULT_GUID // D9DDACA2-0816-48F3-ADED-6B71656B248A
    ("\xA2\xAC\xDD\xD9\x16\x08\xF3\x48\xAD\xED\x6B\x71\x65\x6B\x24\x8A", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_UNKNOWN_GUID // 201D65E5-BE23-4875-80F8-B1D4795E7E08
    ("\xE5\x65\x1D\x20\x23\xBE\x75\x48\x80\xF8\xB1\xD4\x79\x5E\x7E\x08", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_UNUSED_GUID // 13C8B020-4F27-453B-8F80-1BFCA187380F
    ("\x20\xB0\xC8\x13\x27\x4F\x3B\x45\x8F\x80\x1B\xFC\xA1\x87\x38\x0F", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_USB_OPTION_ROM_GUID // 607BF30F-5F2B-4DA2-AEED-56F9BDCD2D21
    ("\x0F\xF3\x7B\x60\x2B\x5F\xA2\x4D\xAE\xED\x56\xF9\xBD\xCD\x2D\x21", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_DXE_FV_GUID // 1FD0BACE-6F0A-4085-901E-F6210385CB6F
    ("\xCE\xBA\xD0\x1F\x0A\x6F\x85\x40\x90\x1E\xF6\x21\x03\x85\xCB\x6F", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_PEI_FV_GUID // CF1406C5-3FEC-47EB-A6C3-B71A3EE00B95
    ("\xC5\x06\x14\xCF\xEC\x3F\xEB\x47\xA6\xC3\xB7\x1A\x3E\xE0\x0B\x95", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_UNSIGNED_FV_GUID // F2A016B6-E814-402E-A395-46D3CF75264A
    ("\xB6\x16\xA0\xF2\x14\xE8\x2E\x40\xA3\x95\x46\xD3\xCF\x75\x26\x4A", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_FACTORY_COPY_GUID // 00000C00-0000-0000-0000-000000000000
    ("\x00\x0C\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_OPTION_ROM_GUID // 244A24AF-C124-49A3-B286-ACE1AB31FD25
    ("\xAF\x24\x4A\x24\x24\xC1\xA3\x49\xB2\x86\xAC\xE1\xAB\x31\xFD\x25", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_BDF_OPTION_ROM_GUID // 8C493122-CE49-4504-9250-1B296C49A5C3
    ("\x22\x31\x49\x8C\x49\xCE\x04\x45\x92\x50\x1B\x29\x6C\x49\xA5\xC3", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_VERB_TABLE_GUID // 1A6047F6-7B12-45E1-A26F-E8DDA55D7256
    ("\xF6\x47\x60\x1A\x12\x7B\xE1\x45\xA2\x6F\xE8\xDD\xA5\x5D\x72\x56", 16);
// Lenovo-specific
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_VARIABLE1_GUID // AD38B3FD-5C53-49FE-A4B3-28EE079D2495
    ("\xFD\xB3\x38\xAD\x53\x5C\xFE\x49\xA4\xB3\x28\xEE\x07\x9D\x24\x95", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_VARIABLE2_GUID // A63E8136-6933-46A0-B74A-3618A5F7EF04
    ("\x36\x81\x3E\xA6\x33\x69\xA0\x46\xB7\x4A\x36\x18\xA5\xF7\xEF\x04", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_EEPROM_GUID // 3E2DA81C-E401-4B6B-B8A4-5095DA690DDD
    ("\x1C\xA8\x2D\x3E\x01\xE4\x6B\x4B\xB8\xA4\x50\x95\xDA\x69\x0D\xDD", 16);
extern const UByteArray
    INSYDE_FLASH_MAP_REGION_LENOVO_SUPERVISOR_PASSWORD_GUID // F392B582-1F08-4E95-B51D-598B19F6993F
    ("\x82\xB5\x92\xF3\x08\x1F\x95\x4E\xB5\x1D\x59\x8B\x19\xF6\x99\x3F", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_USER_PASSWORD_GUID // FA01652A-4942-417A-AE1C-B8FA2BD31A84
    ("\x2A\x65\x01\xFA\x42\x49\x7A\x41\xAE\x1C\xB8\xFA\x2B\xD3\x1A\x84", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_SLP20_GUID // D1877CDF-4573-4273-A11C-97428E03A734
    ("\xDF\x7C\x87\xD1\x73\x45\x73\x42\xA1\x1C\x97\x42\x8E\x03\xA7\x34", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_COMPUTRACE_GUID // CD1C653D-D25D-44D2-BF94-37D9633DE22F
    ("\x3D\x65\x1C\xCD\x5D\xD2\xD2\x44\xBF\x94\x37\xD9\x63\x3D\xE2\x2F", 16);
extern const UByteArray
    INSYDE_FLASH_MAP_REGION_LENOVO_CUSTOM_MULTI_LOGO_GUID // 45C3433E-E013-4F0C-AE37-A9AA0B47C42E
    ("\x3E\x43\xC3\x45\x13\xE0\x0C\x4F\xAE\x37\xA9\xAA\x0B\x47\xC4\x2E", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_RESERVED_GUID // 0669D988-1C2C-455F-8BDD-6DA303F4AAC1
    ("\x88\xD9\x69\x06\x2C\x1C\x5F\x45\x88\xDD\x6D\xA3\x03\xF4\xAA\x1C", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_COMPUTRACE_FV_GUID // 06BFC909-BCEF-4E32-8E64-E909D9F6BBE4
    ("\x09\xC9\xBF\x06\xEF\xBC\x32\x4E\x8E\x64\xE9\x09\xD9\xF6\xBB\xE4", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_BACKUP_IBB_GUID // 0978798D-98FA-4A38-BBC5-96F0B4DEC485
    ("\x8D\x79\x78\x09\xFA\x98\x38\x4A\xBB\xC5\x96\xF0\xB4\xDE\xC4\x85", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_VARIABLE_DEBUG_GUID // C2C749AF-12D6-484A-A39A-81D1C1F04E01
    ("\xAF\x49\xC7\xC2\xD6\x12\x4A\x48\xA3\x9A\x81\xD1\xC1\xF0\x4E\x01", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_VARIABLE_SUB1_GUID // C2C749AF-12D6-484A-A39A-81D1C1F04E02
    ("\xAF\x49\xC7\xC2\xD6\x12\x4A\x48\xA3\x9A\x81\xD1\xC1\xF0\x4E\x02", 16);
extern const UByteArray INSYDE_FLASH_MAP_REGION_LENOVO_VARIABLE_SUB2_GUID // C2C749AF-12D6-484A-A39A-81D1C1F04E03
    ("\xAF\x49\xC7\xC2\xD6\x12\x4A\x48\xA3\x9A\x81\xD1\xC1\xF0\x4E\x03", 16);

// GUIDs of GUID-defined sections
extern const UByteArray EFI_GUIDED_SECTION_CRC32 // FC1BCDB0-7D31-49AA-936A-A4600D9DD083
    ("\xB0\xCD\x1B\xFC\x31\x7D\xAA\x49\x93\x6A\xA4\x60\x0D\x9D\xD0\x83", 16);
extern const UByteArray EFI_GUIDED_SECTION_TIANO // A31280AD-481E-41B6-95E8-127F4C984779
    ("\xAD\x80\x12\xA3\x1E\x48\xB6\x41\x95\xE8\x12\x7F\x4C\x98\x47\x79", 16);
extern const UByteArray EFI_GUIDED_SECTION_LZMA // EE4E5898-3914-4259-9D6E-DC7BD79403CF
    ("\x98\x58\x4E\xEE\x14\x39\x59\x42\x9D\x6E\xDC\x7B\xD7\x94\x03\xCF", 16);
extern const UByteArray EFI_GUIDED_SECTION_LZMA_HP // 0ED85E23-F253-413F-A03C-901987B04397
    ("\x23\x5E\xD8\x0E\x53\xF2\x3F\x41\xA0\x3C\x90\x19\x87\xB0\x43\x97", 16);
extern const UByteArray EFI_GUIDED_SECTION_LZMA_MS // BD9921EA-ED91-404A-8B2F-B4D724747C8C
    ("\xEA\x21\x99\xBD\x91\xED\x4A\x40\x8B\x2F\xB4\xD7\x24\x74\x7C\x8C", 16);
extern const UByteArray EFI_GUIDED_SECTION_LZMAF86 // D42AE6BD-1352-4BFB-909A-CA72A6EAE889
    ("\xBD\xE6\x2A\xD4\x52\x13\xFB\x4B\x90\x9A\xCA\x72\xA6\xEA\xE8\x89", 16);
extern const UByteArray EFI_GUIDED_SECTION_GZIP // 1D301FE9-BE79-4353-91C2-D23BC959AE0C
    ("\xE9\x1F\x30\x1D\x79\xBE\x53\x43\x91\xC2\xD2\x3B\xC9\x59\xAE\x0C", 16);
extern const UByteArray EFI_GUIDED_SECTION_ZLIB_AMD // CE3233F5-2CD6-4D87-9152-4A238BB6D1C4
    ("\xF5\x33\x32\xCE\xD6\x2C\x87\x4D\x91\x52\x4A\x23\x8B\xB6\xD1\xC4", 16);
extern const UByteArray EFI_GUIDED_SECTION_ZLIB_AMD2 // 991EFAC0-E260-416B-A4B8-3B153072B804
    ("\xC0\xFA\x1E\x99\x60\xE2\x6B\x41\xA4\xB8\x3B\x15\x30\x72\xB8\x04", 16);
extern const UByteArray EFI_GUIDED_SECTION_BROTLI // 3D532050-5CDA-4FD0-879E-0F7F630D5AFB
    ("\x50\x20\x53\x3d\xDA\x5C\xD0\x4F\x87\x9E\x0F\x7F\x63\x0D\x5A\xFB", 16);
extern const UByteArray EFI_FIRMWARE_CONTENTS_SIGNED_GUID // 0F9D89E8-9259-4F76-A5AF-0C89E34023DF
    ("\xE8\x89\x9D\x0F\x59\x92\x76\x4F\xA5\xAF\x0C\x89\xE3\x40\x23\xDF", 16);
extern const UByteArray EFI_CERT_TYPE_RSA2048_SHA256_GUID // A7717414-C616-4977-9420-844712A735BF
    ("\x14\x74\x71\xA7\x16\xC6\x77\x49\x94\x20\x84\x47\x12\xA7\x35\xBF");
extern const UByteArray EFI_HASH_ALGORITHM_SHA256_GUID // 51AA59DE-FDF2-4EA3-BC63-875FB7842EE9
    ("\xde\x59\xAA\x51\xF2\xFD\xA3\x4E\xBC\x63\x87\x5F\xB7\x84\x2E\xE9");

// Protected range files
extern const UByteArray PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_PHOENIX // 389CC6F2-1EA8-467B-AB8A-78E769AE2A15
    ("\xF2\xC6\x9C\x38\xA8\x1E\x7B\x46\xAB\x8A\x78\xE7\x69\xAE\x2A\x15", 16);
extern const UByteArray PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_AMI // CBC91F44-A4BC-4A5B-8696-703451D0B053
    ("\x44\x1F\xC9\xCB\xBC\xA4\x5B\x4A\x86\x96\x70\x34\x51\xD0\xB0\x53", 16);
extern const UByteArray PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_AMI_VOLUMES // 98DB68E0-5AB6-4A48-80C8-EAC6C51180FC
    ("\xE0\x68\xDB\x98\xB6\x5A\x48\x4A\x80\xC8\xEA\xC6\xC5\x11\x80\xFC", 16);
extern const UByteArray PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_AMI_VOLUMES2 // E869E15D-9A95-433E-88AA-ECF0962D21D2
    ("\x5D\xE1\x69\xE8\x95\x9A\x3E\x43\x88\xAA\xEC\xF0\x96\x2D\x21\xD2", 16);

// HP ROM layout file
extern const UByteArray HP_ROM_LAYOUT_FILE_GUID // A2C45DA7-D068-48F7-8916-8D0573E7D850
    ("\xA7\x5D\xC4\xA2\x68\xD0\xF7\x48\x89\x16\x8D\x05\x73\xE7\xD8\x50", 16);

// File with the end of the flash in HP's backup of the boot block
extern const UByteArray HP_BOOT_BLOCK_BIOS_FILE_GUID // 6C2625BF-FCEF-4F5E-A3A0-7AB20086C4FB
    ("\xBF\x25\x26\x6C\xEF\xFC\x5E\x4F\xA3\xA0\x7A\xB2\x00\x86\xC4\xFB", 16);

// File with the RSA-2048 public key of HP's signatures
extern const UByteArray HP_PUBLIC_KEY_FILE_GUID // D1500A61-B121-4468-819C-FA54D7513E51
    ("\x61\x0A\x50\xD1\x21\xB1\x68\x44\x81\x9C\xFA\x54\xD7\x51\x3E\x51", 16);

// Dell's volume of hash tables
extern const UByteArray DELL_HASH_TABLE_VOLUME_GUID // 41218296-CE80-41FC-BDF3-001CBD0395C7
    ("\x96\x82\x21\x41\x80\xCE\xFC\x41\xBD\xF3\x00\x1C\xBD\x03\x95\xC7", 16);

// AMI ROM Hole files
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_0 // 05CA01FC-0FC1-11DC-9011-00173153EBA8
    ("\xFC\x01\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_1 // 05CA01FD-0FC1-11DC-9011-00173153EBA8
    ("\xFD\x01\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_2 // 05CA01FE-0FC1-11DC-9011-00173153EBA8
    ("\xFE\x01\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_3 // 05CA01FF-0FC1-11DC-9011-00173153EBA8
    ("\xFF\x01\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_4 // 05CA0200-0FC1-11DC-9011-00173153EBA8
    ("\x00\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_5 // 05CA0201-0FC1-11DC-9011-00173153EBA8
    ("\x01\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_6 // 05CA0202-0FC1-11DC-9011-00173153EBA8
    ("\x02\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_7 // 05CA0203-0FC1-11DC-9011-00173153EBA8
    ("\x03\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_8 // 05CA0204-0FC1-11DC-9011-00173153EBA8
    ("\x04\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_9 // 05CA0205-0FC1-11DC-9011-00173153EBA8
    ("\x05\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_10 // 05CA0206-0FC1-11DC-9011-00173153EBA8
    ("\x06\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_11 // 05CA0207-0FC1-11DC-9011-00173153EBA8
    ("\x07\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_12 // 05CA0208-0FC1-11DC-9011-00173153EBA8
    ("\x08\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_13 // 05CA0209-0FC1-11DC-9011-00173153EBA8
    ("\x09\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_14 // 05CA020A-0FC1-11DC-9011-00173153EBA8
    ("\x0A\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);
extern const UByteArray AMI_ROM_HOLE_FILE_GUID_15 // 05CA020B-0FC1-11DC-9011-00173153EBA8
    ("\x0B\x02\xCA\x05\xC1\x0F\xDC\x11\x90\x11\x00\x17\x31\x53\xEB\xA8", 16);

const std::vector<UByteArray>
    FFSv2Volumes({ EFI_FIRMWARE_FILE_SYSTEM_GUID, EFI_FIRMWARE_FILE_SYSTEM2_GUID, EFI_APPLE_AUTHENTICATION_FV_GUID,
                   EFI_APPLE_IMMUTABLE_FV_GUID, EFI_APPLE_E3B980A9_FV_GUID, EFI_INTEL_FILE_SYSTEM_GUID,
                   EFI_INTEL_FILE_SYSTEM2_GUID, EFI_SONY_FILE_SYSTEM_GUID, EFI_HP_FILE_SYSTEM_GUID,
                   EFI_LENOVO_IA32_FILE_SYSTEM_GUID, EFI_LENOVO_X64_FILE_SYSTEM_GUID });

const std::vector<UByteArray> FFSv3Volumes({ EFI_FIRMWARE_FILE_SYSTEM3_GUID });

const UINT8 ffsAlignmentTable[] = { 0, 4, 7, 9, 10, 12, 15, 16 };

const UINT8 ffsAlignment2Table[] = { 17, 18, 19, 20, 21, 22, 23, 24 };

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

// Reads the header of a file that fits into the data and has a right header checksum
bool readValidFileHeader(const ByteReader & reader, const UINT64 offset, EFI_FFS_FILE_HEADER & header)
{
    if (!reader.read(offset, header))
        return false;
    const UINT32 fileSize = uint24ToUint32(header.Size);
    if (fileSize < sizeof(header) || !reader.fits(offset, fileSize))
        return false;
    // The checksum leaves out the one of the body and the state
    EFI_FFS_FILE_HEADER summed = header;
    summed.IntegrityCheck.Checksum.File = 0;
    summed.State = 0;
    return calculateSum8(reinterpret_cast<const UINT8*>(&summed), sizeof(summed)) == 0;
}

bool isBodyOfRawFile(const ByteReader & reader, const UINT32 offset, const UINT32 size)
{
    EFI_FFS_FILE_HEADER header;
    return offset >= sizeof(header)
        && readValidFileHeader(reader, offset - sizeof(header), header)
        && header.Type == EFI_FV_FILETYPE_RAW
        && uint24ToUint32(header.Size) >= sizeof(header) + (UINT64)size;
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

UString bpdtEntryTypeToUString(const UINT16 type)
{
    switch (type) {
        case BPDT_ENTRY_TYPE_SMIP:        return UString("OEM SMIP");
        case BPDT_ENTRY_TYPE_RBEP:        return UString("ROM Boot Extensions");
        case BPDT_ENTRY_TYPE_FTPR:        return UString("Bring Up");
        case BPDT_ENTRY_TYPE_UCOD:        return UString("Microcode");
        case BPDT_ENTRY_TYPE_IBBP:        return UString("IBB");
        case BPDT_ENTRY_TYPE_S_BPDT:      return UString("Secondary BPDT");
        case BPDT_ENTRY_TYPE_OBBP:        return UString("OBB");
        case BPDT_ENTRY_TYPE_NFTP:        return UString("Main");
        case BPDT_ENTRY_TYPE_ISHC:        return UString("ISH");
        case BPDT_ENTRY_TYPE_DLMP:        return UString("Debug Launch Module");
        case BPDT_ENTRY_TYPE_UEBP:        return UString("IFP Bypass");
        case BPDT_ENTRY_TYPE_UTOK:        return UString("Debug Tokens");
        case BPDT_ENTRY_TYPE_UFS_PHY:     return UString("UFS PHY Config");
        case BPDT_ENTRY_TYPE_UFS_GPP_LUN: return UString("UFS GPP LUN");
        case BPDT_ENTRY_TYPE_PMCP:        return UString("PMC");
        case BPDT_ENTRY_TYPE_IUNP:        return UString("iUnit");
        case BPDT_ENTRY_TYPE_NVMC:        return UString("NVM Config");
        case BPDT_ENTRY_TYPE_UEP:         return UString("Unified Emulation");
        case BPDT_ENTRY_TYPE_WCOD:        return UString("WLAN Microcode");
        case BPDT_ENTRY_TYPE_LOCL:        return UString("LOCL Sprites");
        case BPDT_ENTRY_TYPE_OEMP:        return UString("OEM Key Manifest");
        case BPDT_ENTRY_TYPE_FITC:        return UString("fitc.cfg");
        case BPDT_ENTRY_TYPE_PAVP:        return UString("PAVP");
        case BPDT_ENTRY_TYPE_IOMP:        return UString("TCSS FW IOM");
        case BPDT_ENTRY_TYPE_XPHY:        return UString("TCSS FW PHY");
        case BPDT_ENTRY_TYPE_TBTP:        return UString("TCSS TBT");
        case BPDT_ENTRY_TYPE_PLTS:        return UString("Platform Settings");
        case BPDT_ENTRY_TYPE_RES27:       return UString("Reserved 27");
        case BPDT_ENTRY_TYPE_RES28:       return UString("Reserved 28");
        case BPDT_ENTRY_TYPE_RES29:       return UString("Reserved 29");
        case BPDT_ENTRY_TYPE_RES30:       return UString("Reserved 30");
        case BPDT_ENTRY_TYPE_DPHY:        return UString("Dekel PHY");
        case BPDT_ENTRY_TYPE_PCHC:        return UString("PCH Config");
        case BPDT_ENTRY_TYPE_ISIF:        return UString("ISI FW");
        case BPDT_ENTRY_TYPE_ISIC:        return UString("ISI Config");
        case BPDT_ENTRY_TYPE_HBMI:        return UString("HBM IO");
        case BPDT_ENTRY_TYPE_OMSM:        return UString("OOB MSM");
        case BPDT_ENTRY_TYPE_GTGP:        return UString("GT-GPU");
        case BPDT_ENTRY_TYPE_MDFI:        return UString("MDF IO");
        case BPDT_ENTRY_TYPE_PUNP:        return UString("PUnit");
        case BPDT_ENTRY_TYPE_PHYP:        return UString("GSC PHY");
        case BPDT_ENTRY_TYPE_SAMF:        return UString("SAM FW");
        case BPDT_ENTRY_TYPE_PPHY:        return UString("PPHY");
        case BPDT_ENTRY_TYPE_GBST:        return UString("GBST");
        case BPDT_ENTRY_TYPE_TCCP:        return UString("TCC");
        case BPDT_ENTRY_TYPE_PSEP:        return UString("PSE");
        case BPDT_ENTRY_TYPE_EFW:         return UString("EFW");
        case BPDT_ENTRY_TYPE_SOC_ESE:     return UString("SOC ESE Package");
        // Named after the CPD partitions they hold, as found in Intel images
        case BPDT_ENTRY_TYPE_EFWP: return UString("EFWP");
        case BPDT_ENTRY_TYPE_DCOD: return UString("DCOD");
        case BPDT_ENTRY_TYPE_PCOD: return UString("PCOD");
        case BPDT_ENTRY_TYPE_ADSP: return UString("ADSP");
        case BPDT_ENTRY_TYPE_SOCC: return UString("SOCC");
        case BPDT_ENTRY_TYPE_EFWS: return UString("EFWS");
        case BPDT_ENTRY_TYPE_SSPH: return UString("SSPH");
        case BPDT_ENTRY_TYPE_PMCS: return UString("PMCS");
        case BPDT_ENTRY_TYPE_ACOD: return UString("ACOD");
        case BPDT_ENTRY_TYPE_CNVI: return UString("CNVI");
        case BPDT_ENTRY_TYPE_OSSR: return UString("OSSR");
        case BPDT_ENTRY_TYPE_OSKM: return UString("OSKM");
        case BPDT_ENTRY_TYPE_OSRT: return UString("OSRT");
    }
    return usprintf("Unknown %04Xh", type);
}

// An empty name means the type is unknown
UString cpdExtensionTypeToUstring(const UINT32 type, const bool inMetadata)
{
    if (type == CPD_EXT_TYPE_IV_METADATA) {
        return inMetadata ? UString("IV Metadata") : UString("Key Revocation");
    }
    if (type == CPD_EXT_TYPE_IPL_METADATA) {
        return inMetadata ? UString("IPL Metadata") : UString("Sub-binary Info");
    }
    switch (type) {
        case CPD_EXT_TYPE_SYSTEM_INFO:             return UString("System Info");
        case CPD_EXT_TYPE_INIT_SCRIPT:             return UString("Init Script");
        case CPD_EXT_TYPE_FEATURE_PERMISSIONS:     return UString("Feature Permissions");
        case CPD_EXT_TYPE_PARTITION_INFO:          return UString("Partition Info");
        case CPD_EXT_TYPE_SHARED_LIB_ATTRIBUTES:   return UString("Shared Lib Attributes");
        case CPD_EXT_TYPE_PROCESS_ATTRIBUTES:      return UString("Process Attributes");
        case CPD_EXT_TYPE_THREAD_ATTRIBUTES:       return UString("Thread Attributes");
        case CPD_EXT_TYPE_DEVICE_TYPE:             return UString("Device Type");
        case CPD_EXT_TYPE_MMIO_RANGE:              return UString("MMIO Range");
        case CPD_EXT_TYPE_SPEC_FILE_PRODUCER:      return UString("Spec File Producer");
        case CPD_EXT_TYPE_MODULE_ATTRIBUTES:       return UString("Module Attributes");
        case CPD_EXT_TYPE_LOCKED_RANGES:           return UString("Locked Ranges");
        case CPD_EXT_TYPE_CLIENT_SYSTEM_INFO:      return UString("Client System Info");
        case CPD_EXT_TYPE_USER_INFO:               return UString("User Info");
        case CPD_EXT_TYPE_KEY_MANIFEST:            return UString("Key Manifest");
        case CPD_EXT_TYPE_SIGNED_PACKAGE_INFO:     return UString("Signed Package Info");
        case CPD_EXT_TYPE_ANTI_CLONING_SKU_ID:     return UString("Anti-cloning SKU ID");
        case CPD_EXT_TYPE_CAVS:                    return UString("cAVS");
        case CPD_EXT_TYPE_IMR_INFO:                return UString("IMR Info");
        case CPD_EXT_TYPE_RCIP_INFO:               return UString("RCIP Info");
        case CPD_EXT_TYPE_BOOT_POLICY:             return UString("Boot Policy");
        case CPD_EXT_TYPE_SECURE_TOKEN:            return UString("Secure Token");
        case CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST: return UString("IFWI Partition Manifest");
        case CPD_EXT_TYPE_FD_HASH:                 return UString("FD Hash");
        case CPD_EXT_TYPE_IOM_METADATA:            return UString("IOM Metadata");
        case CPD_EXT_TYPE_MGP_METADATA:            return UString("MGP Metadata");
        case CPD_EXT_TYPE_TBT_METADATA:            return UString("TBT Metadata");
        case CPD_EXT_TYPE_RID_METADATA:            return UString("RID Metadata");
        case CPD_EXT_TYPE_GMF_CERTIFICATE:         return UString("Golden Measurement File Certificate");
        case CPD_EXT_TYPE_GMF_BODY:                return UString("Golden Measurement File Body");
        case CPD_EXT_TYPE_KEY_MANIFEST_EXT:        return UString("Extended Key Manifest");
        case CPD_EXT_TYPE_SIGNED_PACKAGE_INFO_EXT: return UString("Extended Signed Package Info");
        case CPD_EXT_TYPE_PID_BINDING:             return UString("PID Binding");
        case CPD_EXT_TYPE_TARGET_PLATFORM_LIST:    return UString("Target Platform List");
        case CPD_EXT_TYPE_PARTITION_ENCRYPTION:    return UString("Partition Encryption Info");
        case CPD_EXT_TYPE_ENCRYPTION_KEYS_LIST:    return UString("Encryption Keys List");
        case CPD_EXT_TYPE_SPS_PLATFORM_ID:         return UString("SPS Platform ID");
        case CPD_EXT_TYPE_SE_SVN:                  return UString("SE SVN");
    }
    return UString();
}
