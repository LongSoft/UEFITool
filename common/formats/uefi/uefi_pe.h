/* uefi_pe.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 Copyright (c) 2006 - 2010, Intel Corporation. All rights reserved.
 Portions copyright (c) 2008 - 2009, Apple Inc. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 PE32 and TE images, the executables of drivers and applications.
 */

#ifndef UEFI_PE_H
#define UEFI_PE_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ustring.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

//
// PE32+ Subsystem type for EFI images
//
#define EFI_IMAGE_SUBSYSTEM_EFI_APPLICATION         10
#define EFI_IMAGE_SUBSYSTEM_EFI_BOOT_SERVICE_DRIVER 11
#define EFI_IMAGE_SUBSYSTEM_EFI_RUNTIME_DRIVER      12
#define EFI_IMAGE_SUBSYSTEM_SAL_RUNTIME_DRIVER      13

//
// PE32+ Machine type for EFI images
//
#define EFI_IMAGE_FILE_MACHINE_I386        0x014c // x86
#define EFI_IMAGE_FILE_MACHINE_ARM         0x01c0 // ARM little endian
#define EFI_IMAGE_FILE_MACHINE_THUMB       0x01c2 // ARM or Thumb (interworking)
#define EFI_IMAGE_FILE_MACHINE_ARMNT       0x01c4 // ARMv7 (or higher) Thumb mode only
#define EFI_IMAGE_FILE_MACHINE_APPLE_ARM   0x01c6 // Apple ARM
#define EFI_IMAGE_FILE_MACHINE_POWERPC     0x01f0 // Power PC little endian
#define EFI_IMAGE_FILE_MACHINE_POWERPCFP   0x01f1 // Power PC with floating point support
#define EFI_IMAGE_FILE_MACHINE_IA64        0x0200 // Itanium
#define EFI_IMAGE_FILE_MACHINE_EBC         0x0ebc // EFI Byte Code
#define EFI_IMAGE_FILE_MACHINE_AMD64       0x8664 // x86-64
#define EFI_IMAGE_FILE_MACHINE_AARCH64     0xaa64 // ARMv8 in 64-bit mode
#define EFI_IMAGE_FILE_MACHINE_RISCV32     0x5032 // RISC-V 32-bit
#define EFI_IMAGE_FILE_MACHINE_RISCV64     0x5064 // RISC-V 64-bit
#define EFI_IMAGE_FILE_MACHINE_RISCV128    0x5128 // RISC-V 128-bit
#define EFI_IMAGE_FILE_MACHINE_LOONGARCH32 0x6232 // LoongArch 32-bit
#define EFI_IMAGE_FILE_MACHINE_LOONGARCH64 0x6264 // LoongArch 64-bit

//
// EXE file formats
//
#define EFI_IMAGE_DOS_SIGNATURE 0x5A4D     // MZ
#define EFI_IMAGE_PE_SIGNATURE  0x00004550 // PE

//
// PE images can start with an optional DOS header, so if an image is run
// under DOS it can print an error message.
//
typedef struct {
    LE_UINT16 e_magic;    // Magic number
    LE_UINT16 e_cblp;     // Bytes on last page of file
    LE_UINT16 e_cp;       // Pages in file
    LE_UINT16 e_crlc;     // Relocations
    LE_UINT16 e_cparhdr;  // Size of header in paragraphs
    LE_UINT16 e_minalloc; // Minimum extra paragraphs needed
    LE_UINT16 e_maxalloc; // Maximum extra paragraphs needed
    LE_UINT16 e_ss;       // Initial (relative) SS value
    LE_UINT16 e_sp;       // Initial SP value
    LE_UINT16 e_csum;     // Checksum
    LE_UINT16 e_ip;       // Initial IP value
    LE_UINT16 e_cs;       // Initial (relative) CS value
    LE_UINT16 e_lfarlc;   // File address of relocation table
    LE_UINT16 e_ovno;     // Overlay number
    LE_UINT16 e_res[4];   // Reserved words
    LE_UINT16 e_oemid;    // OEM identifier (for e_oeminfo)
    LE_UINT16 e_oeminfo;  // OEM information; e_oemid specific
    LE_UINT16 e_res2[10]; // Reserved words
    LE_UINT32 e_lfanew;   // File address of new header
} EFI_IMAGE_DOS_HEADER;

//
// COFF File Header (Object and Image)
//
typedef struct {
    LE_UINT16 Machine;
    LE_UINT16 NumberOfSections;
    LE_UINT32 TimeDateStamp;
    LE_UINT32 PointerToSymbolTable;
    LE_UINT32 NumberOfSymbols;
    LE_UINT16 SizeOfOptionalHeader;
    LE_UINT16 Characteristics;
} EFI_IMAGE_FILE_HEADER;

//
// Size of EFI_IMAGE_FILE_HEADER.
//
#define EFI_IMAGE_SIZEOF_FILE_HEADER 20

//
// Characteristics
//
#define EFI_IMAGE_FILE_RELOCS_STRIPPED     0x0001 // Relocation info stripped from file
#define EFI_IMAGE_FILE_EXECUTABLE_IMAGE    0x0002 // File is executable  (i.e. no unresolved external references)
#define EFI_IMAGE_FILE_LINE_NUMS_STRIPPED  0x0004 // Line numbers stripped from file
#define EFI_IMAGE_FILE_LOCAL_SYMS_STRIPPED 0x0008 // Local symbols stripped from file
#define EFI_IMAGE_FILE_BYTES_REVERSED_LO   0x0080 // Bytes of machine word are reversed
#define EFI_IMAGE_FILE_32BIT_MACHINE       0x0100 // 32 bit word machine
#define EFI_IMAGE_FILE_DEBUG_STRIPPED      0x0200 // Debugging info stripped from file in .DBG file
#define EFI_IMAGE_FILE_SYSTEM              0x1000 // System File
#define EFI_IMAGE_FILE_DLL                 0x2000 // File is a DLL
#define EFI_IMAGE_FILE_BYTES_REVERSED_HI   0x8000 // Bytes of machine word are reversed

//
// Header Data Directories.
//
typedef struct {
    LE_UINT32 VirtualAddress;
    LE_UINT32 Size;
} EFI_IMAGE_DATA_DIRECTORY;

//
// Directory Entries
//
#define EFI_IMAGE_DIRECTORY_ENTRY_EXPORT      0
#define EFI_IMAGE_DIRECTORY_ENTRY_IMPORT      1
#define EFI_IMAGE_DIRECTORY_ENTRY_RESOURCE    2
#define EFI_IMAGE_DIRECTORY_ENTRY_EXCEPTION   3
#define EFI_IMAGE_DIRECTORY_ENTRY_SECURITY    4
#define EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC   5
#define EFI_IMAGE_DIRECTORY_ENTRY_DEBUG       6
#define EFI_IMAGE_DIRECTORY_ENTRY_COPYRIGHT   7
#define EFI_IMAGE_DIRECTORY_ENTRY_GLOBALPTR   8
#define EFI_IMAGE_DIRECTORY_ENTRY_TLS         9
#define EFI_IMAGE_DIRECTORY_ENTRY_LOAD_CONFIG 10

#define EFI_IMAGE_NUMBER_OF_DIRECTORY_ENTRIES 16

//
// EFI_IMAGE_PE_OPTIONAL_HDR32_MAGIC means PE32 and
// EFI_IMAGE_OPTIONAL_HEADER32 must be used.
// The data structures only vary after NT additional fields
//
#define EFI_IMAGE_PE_OPTIONAL_HDR32_MAGIC 0x10b

//
// Optional Header Standard Fields for PE32
//
typedef struct {
    //
    // Standard fields.
    //
    LE_UINT16 Magic;
    UINT8 MajorLinkerVersion;
    UINT8 MinorLinkerVersion;
    LE_UINT32 SizeOfCode;
    LE_UINT32 SizeOfInitializedData;
    LE_UINT32 SizeOfUninitializedData;
    LE_UINT32 AddressOfEntryPoint;
    LE_UINT32 BaseOfCode;
    LE_UINT32 BaseOfData; // PE32 contains this additional field, which is absent in PE32+.
    //
    // Optional Header Windows-Specific Fields.
    //
    LE_UINT32 ImageBase;
    LE_UINT32 SectionAlignment;
    LE_UINT32 FileAlignment;
    LE_UINT16 MajorOperatingSystemVersion;
    LE_UINT16 MinorOperatingSystemVersion;
    LE_UINT16 MajorImageVersion;
    LE_UINT16 MinorImageVersion;
    LE_UINT16 MajorSubsystemVersion;
    LE_UINT16 MinorSubsystemVersion;
    LE_UINT32 Win32VersionValue;
    LE_UINT32 SizeOfImage;
    LE_UINT32 SizeOfHeaders;
    LE_UINT32 CheckSum;
    LE_UINT16 Subsystem;
    LE_UINT16 DllCharacteristics;
    LE_UINT32 SizeOfStackReserve;
    LE_UINT32 SizeOfStackCommit;
    LE_UINT32 SizeOfHeapReserve;
    LE_UINT32 SizeOfHeapCommit;
    LE_UINT32 LoaderFlags;
    LE_UINT32 NumberOfRvaAndSizes;
    EFI_IMAGE_DATA_DIRECTORY DataDirectory[EFI_IMAGE_NUMBER_OF_DIRECTORY_ENTRIES];
} EFI_IMAGE_OPTIONAL_HEADER32;

//
// EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC means PE32+ and
// EFI_IMAGE_OPTIONAL_HEADER64 must be used.
// The data structures only vary after NT additional fields
//
#define EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC 0x20b

//
// Optional Header Standard Fields for PE32+.
//
typedef struct {
    //
    // Standard fields.
    //
    LE_UINT16 Magic;
    UINT8 MajorLinkerVersion;
    UINT8 MinorLinkerVersion;
    LE_UINT32 SizeOfCode;
    LE_UINT32 SizeOfInitializedData;
    LE_UINT32 SizeOfUninitializedData;
    LE_UINT32 AddressOfEntryPoint;
    LE_UINT32 BaseOfCode;
    //
    // Optional Header Windows-Specific Fields.
    //
    LE_UINT64 ImageBase;
    LE_UINT32 SectionAlignment;
    LE_UINT32 FileAlignment;
    LE_UINT16 MajorOperatingSystemVersion;
    LE_UINT16 MinorOperatingSystemVersion;
    LE_UINT16 MajorImageVersion;
    LE_UINT16 MinorImageVersion;
    LE_UINT16 MajorSubsystemVersion;
    LE_UINT16 MinorSubsystemVersion;
    LE_UINT32 Win32VersionValue;
    LE_UINT32 SizeOfImage;
    LE_UINT32 SizeOfHeaders;
    LE_UINT32 CheckSum;
    LE_UINT16 Subsystem;
    LE_UINT16 DllCharacteristics;
    LE_UINT64 SizeOfStackReserve;
    LE_UINT64 SizeOfStackCommit;
    LE_UINT64 SizeOfHeapReserve;
    LE_UINT64 SizeOfHeapCommit;
    LE_UINT32 LoaderFlags;
    LE_UINT32 NumberOfRvaAndSizes;
    EFI_IMAGE_DATA_DIRECTORY DataDirectory[EFI_IMAGE_NUMBER_OF_DIRECTORY_ENTRIES];
} EFI_IMAGE_OPTIONAL_HEADER64;

// Union for pointers to either PE32 or PE32+ headers
typedef union _EFI_IMAGE_OPTIONAL_HEADER_POINTERS_UNION {
    const EFI_IMAGE_OPTIONAL_HEADER32* H32;
    const EFI_IMAGE_OPTIONAL_HEADER64* H64;
} EFI_IMAGE_OPTIONAL_HEADER_POINTERS_UNION;

typedef struct {
    LE_UINT32 Signature;
    //EFI_IMAGE_FILE_HEADER FileHeader;
    //EFI_IMAGE_OPTIONAL_HEADER OptionalHeader;
} EFI_IMAGE_PE_HEADER;

//
// Other Windows Subsystem Values
//
#define EFI_IMAGE_SUBSYSTEM_UNKNOWN     0
#define EFI_IMAGE_SUBSYSTEM_NATIVE      1
#define EFI_IMAGE_SUBSYSTEM_WINDOWS_GUI 2
#define EFI_IMAGE_SUBSYSTEM_WINDOWS_CUI 3
#define EFI_IMAGE_SUBSYSTEM_OS2_CUI     5
#define EFI_IMAGE_SUBSYSTEM_POSIX_CUI   7

//
// Length of ShortName
//
#define EFI_IMAGE_SIZEOF_SHORT_NAME 8

//
// Section Table. This table immediately follows the optional header.
//
typedef struct {
    UINT8 Name[EFI_IMAGE_SIZEOF_SHORT_NAME];
    union {
        LE_UINT32 PhysicalAddress;
        LE_UINT32 VirtualSize;
    } Misc;
    LE_UINT32 VirtualAddress;
    LE_UINT32 SizeOfRawData;
    LE_UINT32 PointerToRawData;
    LE_UINT32 PointerToRelocations;
    LE_UINT32 PointerToLinenumbers;
    LE_UINT16 NumberOfRelocations;
    LE_UINT16 NumberOfLinenumbers;
    LE_UINT32 Characteristics;
} EFI_IMAGE_SECTION_HEADER;

//
// Size of EFI_IMAGE_SECTION_HEADER
//
#define EFI_IMAGE_SIZEOF_SECTION_HEADER 40

//
// Section Flags Values
//
#define EFI_IMAGE_SCN_TYPE_NO_PAD            0x00000008 // Reserved
#define EFI_IMAGE_SCN_CNT_CODE               0x00000020
#define EFI_IMAGE_SCN_CNT_INITIALIZED_DATA   0x00000040
#define EFI_IMAGE_SCN_CNT_UNINITIALIZED_DATA 0x00000080

#define EFI_IMAGE_SCN_LNK_OTHER  0x00000100 // Reserved
#define EFI_IMAGE_SCN_LNK_INFO   0x00000200 // Section contains comments or some other type of information
#define EFI_IMAGE_SCN_LNK_REMOVE 0x00000800 // Section contents will not become part of image
#define EFI_IMAGE_SCN_LNK_COMDAT 0x00001000

#define EFI_IMAGE_SCN_ALIGN_1BYTES  0x00100000
#define EFI_IMAGE_SCN_ALIGN_2BYTES  0x00200000
#define EFI_IMAGE_SCN_ALIGN_4BYTES  0x00300000
#define EFI_IMAGE_SCN_ALIGN_8BYTES  0x00400000
#define EFI_IMAGE_SCN_ALIGN_16BYTES 0x00500000
#define EFI_IMAGE_SCN_ALIGN_32BYTES 0x00600000
#define EFI_IMAGE_SCN_ALIGN_64BYTES 0x00700000

#define EFI_IMAGE_SCN_MEM_DISCARDABLE 0x02000000
#define EFI_IMAGE_SCN_MEM_NOT_CACHED  0x04000000
#define EFI_IMAGE_SCN_MEM_NOT_PAGED   0x08000000
#define EFI_IMAGE_SCN_MEM_SHARED      0x10000000
#define EFI_IMAGE_SCN_MEM_EXECUTE     0x20000000
#define EFI_IMAGE_SCN_MEM_READ        0x40000000
#define EFI_IMAGE_SCN_MEM_WRITE       0x80000000

//
// Size of a Symbol Table Record
//
#define EFI_IMAGE_SIZEOF_SYMBOL 18

//
// Symbols have a section number of the section in which they are
// defined. Otherwise, section numbers have the following meanings:
//
#define EFI_IMAGE_SYM_UNDEFINED (UINT16)0    ///< Symbol is undefined or is common
#define EFI_IMAGE_SYM_ABSOLUTE  (UINT16) - 1 ///< Symbol is an absolute value
#define EFI_IMAGE_SYM_DEBUG     (UINT16) - 2 ///< Symbol is a special debug item

//
// Symbol Type (fundamental) values.
//
#define EFI_IMAGE_SYM_TYPE_NULL   0 // no type
#define EFI_IMAGE_SYM_TYPE_VOID   1 // no valid type
#define EFI_IMAGE_SYM_TYPE_CHAR   2 // type character
#define EFI_IMAGE_SYM_TYPE_SHORT  3 // type short integer
#define EFI_IMAGE_SYM_TYPE_INT    4
#define EFI_IMAGE_SYM_TYPE_LONG   5
#define EFI_IMAGE_SYM_TYPE_FLOAT  6
#define EFI_IMAGE_SYM_TYPE_DOUBLE 7
#define EFI_IMAGE_SYM_TYPE_STRUCT 8
#define EFI_IMAGE_SYM_TYPE_UNION  9
#define EFI_IMAGE_SYM_TYPE_ENUM   10 // enumeration
#define EFI_IMAGE_SYM_TYPE_MOE    11 // member of enumeration
#define EFI_IMAGE_SYM_TYPE_BYTE   12
#define EFI_IMAGE_SYM_TYPE_WORD   13
#define EFI_IMAGE_SYM_TYPE_UINT   14
#define EFI_IMAGE_SYM_TYPE_DWORD  15

//
// Symbol Type (derived) values
//
#define EFI_IMAGE_SYM_DTYPE_NULL     0 // no derived type
#define EFI_IMAGE_SYM_DTYPE_POINTER  1
#define EFI_IMAGE_SYM_DTYPE_FUNCTION 2
#define EFI_IMAGE_SYM_DTYPE_ARRAY    3

//
// Storage classes
//
#define EFI_IMAGE_SYM_CLASS_END_OF_FUNCTION  ((UINT8)0xFF)
#define EFI_IMAGE_SYM_CLASS_NULL             0
#define EFI_IMAGE_SYM_CLASS_AUTOMATIC        1
#define EFI_IMAGE_SYM_CLASS_EXTERNAL         2
#define EFI_IMAGE_SYM_CLASS_STATIC           3
#define EFI_IMAGE_SYM_CLASS_REGISTER         4
#define EFI_IMAGE_SYM_CLASS_EXTERNAL_DEF     5
#define EFI_IMAGE_SYM_CLASS_LABEL            6
#define EFI_IMAGE_SYM_CLASS_UNDEFINED_LABEL  7
#define EFI_IMAGE_SYM_CLASS_MEMBER_OF_STRUCT 8
#define EFI_IMAGE_SYM_CLASS_ARGUMENT         9
#define EFI_IMAGE_SYM_CLASS_STRUCT_TAG       10
#define EFI_IMAGE_SYM_CLASS_MEMBER_OF_UNION  11
#define EFI_IMAGE_SYM_CLASS_UNION_TAG        12
#define EFI_IMAGE_SYM_CLASS_TYPE_DEFINITION  13
#define EFI_IMAGE_SYM_CLASS_UNDEFINED_STATIC 14
#define EFI_IMAGE_SYM_CLASS_ENUM_TAG         15
#define EFI_IMAGE_SYM_CLASS_MEMBER_OF_ENUM   16
#define EFI_IMAGE_SYM_CLASS_REGISTER_PARAM   17
#define EFI_IMAGE_SYM_CLASS_BIT_FIELD        18
#define EFI_IMAGE_SYM_CLASS_BLOCK            100
#define EFI_IMAGE_SYM_CLASS_FUNCTION         101
#define EFI_IMAGE_SYM_CLASS_END_OF_STRUCT    102
#define EFI_IMAGE_SYM_CLASS_FILE             103
#define EFI_IMAGE_SYM_CLASS_SECTION          104
#define EFI_IMAGE_SYM_CLASS_WEAK_EXTERNAL    105

//
// Type packing constants
//
#define EFI_IMAGE_N_BTMASK 017
#define EFI_IMAGE_N_TMASK  060
#define EFI_IMAGE_N_TMASK1 0300
#define EFI_IMAGE_N_TMASK2 0360
#define EFI_IMAGE_N_BTSHFT 4
#define EFI_IMAGE_N_TSHIFT 2

//
// Communal selection types
//
#define EFI_IMAGE_COMDAT_SELECT_NODUPLICATES 1
#define EFI_IMAGE_COMDAT_SELECT_ANY          2
#define EFI_IMAGE_COMDAT_SELECT_SAME_SIZE    3
#define EFI_IMAGE_COMDAT_SELECT_EXACT_MATCH  4
#define EFI_IMAGE_COMDAT_SELECT_ASSOCIATIVE  5

//
// The following values only be referred in PeCoff, not defined in PECOFF
//
#define EFI_IMAGE_WEAK_EXTERN_SEARCH_NOLIBRARY 1
#define EFI_IMAGE_WEAK_EXTERN_SEARCH_LIBRARY   2
#define EFI_IMAGE_WEAK_EXTERN_SEARCH_ALIAS     3

//
// Relocation format
//
typedef struct {
    LE_UINT32 VirtualAddress;
    LE_UINT32 SymbolTableIndex;
    LE_UINT16 Type;
} EFI_IMAGE_RELOCATION;

//
// Size of EFI_IMAGE_RELOCATION
//
#define EFI_IMAGE_SIZEOF_RELOCATION 10

//
// I386 relocation types
//
#define EFI_IMAGE_REL_I386_ABSOLUTE 0x0000 // Reference is absolute, no relocation is necessary
#define EFI_IMAGE_REL_I386_DIR16    0x0001 // Direct 16-bit reference to the symbols virtual address
#define EFI_IMAGE_REL_I386_REL16    0x0002 // PC-relative 16-bit reference to the symbols virtual address
#define EFI_IMAGE_REL_I386_DIR32    0x0006 // Direct 32-bit reference to the symbols virtual address
#define EFI_IMAGE_REL_I386_DIR32NB                                                                                \
    0x0007 // Direct 32-bit reference to the symbols virtual address, base not included
#define EFI_IMAGE_REL_I386_SEG12                                                                                  \
    0x0009 // Direct 16-bit reference to the segment-selector bits of a 32-bit virtual address
#define EFI_IMAGE_REL_I386_SECTION 0x000A
#define EFI_IMAGE_REL_I386_SECREL  0x000B
#define EFI_IMAGE_REL_I386_REL32   0x0014 // PC-relative 32-bit reference to the symbols virtual address


//
// x64 relocation types
//
#define EFI_IMAGE_REL_AMD64_ABSOLUTE 0x0000
#define EFI_IMAGE_REL_AMD64_ADDR64   0x0001
#define EFI_IMAGE_REL_AMD64_ADDR32   0x0002
#define EFI_IMAGE_REL_AMD64_ADDR32NB 0x0003
#define EFI_IMAGE_REL_AMD64_REL32    0x0004
#define EFI_IMAGE_REL_AMD64_REL32_1  0x0005
#define EFI_IMAGE_REL_AMD64_REL32_2  0x0006
#define EFI_IMAGE_REL_AMD64_REL32_3  0x0007
#define EFI_IMAGE_REL_AMD64_REL32_4  0x0008
#define EFI_IMAGE_REL_AMD64_REL32_5  0x0009
#define EFI_IMAGE_REL_AMD64_SECTION  0x000A
#define EFI_IMAGE_REL_AMD64_SECREL   0x000B
#define EFI_IMAGE_REL_AMD64_SECREL7  0x000C
#define EFI_IMAGE_REL_AMD64_TOKEN    0x000D
#define EFI_IMAGE_REL_AMD64_SREL32   0x000E
#define EFI_IMAGE_REL_AMD64_PAIR     0x000F
#define EFI_IMAGE_REL_AMD64_SSPAN32  0x0010

//
// RISC-V relocation types
//
#define EFI_IMAGE_REL_BASED_RISCV_HI20  0x0005
#define EFI_IMAGE_REL_BASED_RISCV_LO12I 0x0007
#define EFI_IMAGE_REL_BASED_RISCV_LO12S 0x0008


//
// Based relocation format
//
typedef struct {
    LE_UINT32 VirtualAddress;
    LE_UINT32 SizeOfBlock;
} EFI_IMAGE_BASE_RELOCATION;

//
// Size of EFI_IMAGE_BASE_RELOCATION
//
#define EFI_IMAGE_SIZEOF_BASE_RELOCATION 8

//
// Based relocation types
//
#define EFI_IMAGE_REL_BASED_ABSOLUTE       0
#define EFI_IMAGE_REL_BASED_HIGH           1
#define EFI_IMAGE_REL_BASED_LOW            2
#define EFI_IMAGE_REL_BASED_HIGHLOW        3
#define EFI_IMAGE_REL_BASED_HIGHADJ        4
#define EFI_IMAGE_REL_BASED_MIPS_JMPADDR   5
#define EFI_IMAGE_REL_BASED_ARM_MOV32A     5
#define EFI_IMAGE_REL_BASED_ARM_MOV32T     7
#define EFI_IMAGE_REL_BASED_IA64_IMM64     9
#define EFI_IMAGE_REL_BASED_MIPS_JMPADDR16 9
#define EFI_IMAGE_REL_BASED_DIR64          10

//
// Line number format
//
typedef struct {
    union {
        LE_UINT32 SymbolTableIndex; // Symbol table index of function name if line number is 0
        LE_UINT32 VirtualAddress;   // Virtual address of line number
    } Type;
    LE_UINT16 Linenumber; // Line number
} EFI_IMAGE_LINENUMBER;

//
// Size of EFI_IMAGE_LINENUMBER
//
#define EFI_IMAGE_SIZEOF_LINENUMBER 6

//
// Archive format
//
#define EFI_IMAGE_ARCHIVE_START_SIZE       8
#define EFI_IMAGE_ARCHIVE_START            "!<arch>\n"
#define EFI_IMAGE_ARCHIVE_END              "`\n"
#define EFI_IMAGE_ARCHIVE_PAD              "\n"
#define EFI_IMAGE_ARCHIVE_LINKER_MEMBER    "/               "
#define EFI_IMAGE_ARCHIVE_LONGNAMES_MEMBER "//              "

//
// Archive Member Headers
//
typedef struct {
    UINT8 Name[16];     // File member name - `/' terminated
    UINT8 Date[12];     // File member date - decimal
    UINT8 UserID[6];    // File member user id - decimal
    UINT8 GroupID[6];   // File member group id - decimal
    UINT8 Mode[8];      // File member mode - octal
    UINT8 Size[10];     // File member size - decimal
    UINT8 EndHeader[2]; // String to end header. (0x60 0x0A)
} EFI_IMAGE_ARCHIVE_MEMBER_HEADER;

//
// Size of EFI_IMAGE_ARCHIVE_MEMBER_HEADER
//
#define EFI_IMAGE_SIZEOF_ARCHIVE_MEMBER_HDR 60

//
// DLL Support
//

//
// Export Directory Table
//
typedef struct {
    LE_UINT32 Characteristics;
    LE_UINT32 TimeDateStamp;
    LE_UINT16 MajorVersion;
    LE_UINT16 MinorVersion;
    LE_UINT32 Name;
    LE_UINT32 Base;
    LE_UINT32 NumberOfFunctions;
    LE_UINT32 NumberOfNames;
    LE_UINT32 AddressOfFunctions;
    LE_UINT32 AddressOfNames;
    LE_UINT32 AddressOfNameOrdinals;
} EFI_IMAGE_EXPORT_DIRECTORY;

//
// Hint/Name Table
//
typedef struct {
    LE_UINT16 Hint;
    UINT8 Name[1];
} EFI_IMAGE_IMPORT_BY_NAME;

//
// Import Address Table RVA (Thunk Table)
//
typedef struct {
    union {
        LE_UINT32 Function;
        LE_UINT32 Ordinal;
        EFI_IMAGE_IMPORT_BY_NAME* AddressOfData;
    } u1;
} EFI_IMAGE_THUNK_DATA;

#define EFI_IMAGE_ORDINAL_FLAG             0x80000000 // Flag for PE32.
#define EFI_IMAGE_SNAP_BY_ORDINAL(Ordinal) (((Ordinal) & EFI_IMAGE_ORDINAL_FLAG) != 0)
#define EFI_IMAGE_ORDINAL(Ordinal)         ((Ordinal) & 0xffff)

//
// Import Directory Table
//
typedef struct {
    LE_UINT32 Characteristics;
    LE_UINT32 TimeDateStamp;
    LE_UINT32 ForwarderChain;
    LE_UINT32 Name;
    EFI_IMAGE_THUNK_DATA* FirstThunk;
} EFI_IMAGE_IMPORT_DESCRIPTOR;

//
// Debug Directory Format
//
typedef struct {
    LE_UINT32 Characteristics;
    LE_UINT32 TimeDateStamp;
    LE_UINT16 MajorVersion;
    LE_UINT16 MinorVersion;
    LE_UINT32 Type;
    LE_UINT32 SizeOfData;
    LE_UINT32 RVA;        // The address of the debug data when loaded, relative to the image base
    LE_UINT32 FileOffset; // The file pointer to the debug data
} EFI_IMAGE_DEBUG_DIRECTORY_ENTRY;

#define EFI_IMAGE_DEBUG_TYPE_CODEVIEW 2 // The Visual C++ debug information.

//
// Debug Data Structure defined in Microsoft C++
//
#define CODEVIEW_SIGNATURE_NB10 0x3031424E // NB10
typedef struct {
    LE_UINT32 Signature;
    LE_UINT32 Unknown;
    LE_UINT32 Unknown2;
    LE_UINT32 Unknown3;
    //
    // Filename of .PDB goes here
    //
} EFI_IMAGE_DEBUG_CODEVIEW_NB10_ENTRY;

//
// Debug Data Structure defined in Microsoft C++
//
#define CODEVIEW_SIGNATURE_RSDS 0x53445352 // RSDS
typedef struct {
    LE_UINT32 Signature;
    LE_UINT32 Unknown;
    LE_UINT32 Unknown2;
    LE_UINT32 Unknown3;
    LE_UINT32 Unknown4;
    LE_UINT32 Unknown5;
    //
    // Filename of .PDB goes here
    //
} EFI_IMAGE_DEBUG_CODEVIEW_RSDS_ENTRY;

//
// Debug Data Structure defined by Apple Mach-O to COFF utility.
//
#define CODEVIEW_SIGNATURE_MTOC 0x434F544D // MTOC
typedef struct {
    LE_UINT32 Signature;
    UINT8 MachOUuid[16];
    //
    //  Filename of .DLL (Mach-O with debug info) goes here
    //
} EFI_IMAGE_DEBUG_CODEVIEW_MTOC_ENTRY;

//
// Resource format
//
typedef struct {
    LE_UINT32 Characteristics;
    LE_UINT32 TimeDateStamp;
    LE_UINT16 MajorVersion;
    LE_UINT16 MinorVersion;
    LE_UINT16 NumberOfNamedEntries;
    LE_UINT16 NumberOfIdEntries;
    //
    // Array of EFI_IMAGE_RESOURCE_DIRECTORY_ENTRY entries goes here
    //
} EFI_IMAGE_RESOURCE_DIRECTORY;

//
// Resource directory entry format
//
typedef struct {
    union {
        union {
            LittleEndianBits<UINT32, 0, 31> NameOffset;
            LittleEndianBits<UINT32, 31, 1> NameIsString;
        } s;
        LE_UINT32 Id;
    } u1;
    union {
        LE_UINT32 OffsetToData;
        union {
            LittleEndianBits<UINT32, 0, 31> OffsetToDirectory;
            LittleEndianBits<UINT32, 31, 1> DataIsDirectory;
        } s;
    } u2;
} EFI_IMAGE_RESOURCE_DIRECTORY_ENTRY;

//
// Resource directory entry for string
//
typedef struct {
    LE_UINT16 Length;
    LE_CHAR16 String[1];
} EFI_IMAGE_RESOURCE_DIRECTORY_STRING;

//
// Resource directory entry for data array
//
typedef struct {
    LE_UINT32 OffsetToData;
    LE_UINT32 Size;
    LE_UINT32 CodePage;
    LE_UINT32 Reserved;
} EFI_IMAGE_RESOURCE_DATA_ENTRY;

//
// Header format for TE images, defined in the PI Specification 1.0.
//
typedef struct {
    LE_UINT16 Signature;                       // The signature for TE format = "VZ"
    LE_UINT16 Machine;                         // From original file header
    UINT8 NumberOfSections;                    // From original file header
    UINT8 Subsystem;                           // From original optional header
    LE_UINT16 StrippedSize;                    // Number of bytes we removed from header
    LE_UINT32 AddressOfEntryPoint;             // Offset to entry point -- from original optional header
    LE_UINT32 BaseOfCode;                      // From original image -- required for ITP debug
    LE_UINT64 ImageBase;                       // From original file header
    EFI_IMAGE_DATA_DIRECTORY DataDirectory[2]; // Only base relocation and debug directory
} EFI_IMAGE_TE_HEADER;

#define EFI_IMAGE_TE_SIGNATURE 0x5A56 // VZ

// Image base types
#define EFI_IMAGE_TE_BASE_OTHER    0
#define EFI_IMAGE_TE_BASE_ORIGINAL 1
#define EFI_IMAGE_TE_BASE_ADJUSTED 2

//
// Data directory indexes in our TE image header
//
#define EFI_IMAGE_TE_DIRECTORY_ENTRY_BASERELOC 0
#define EFI_IMAGE_TE_DIRECTORY_ENTRY_DEBUG     1

// Restore previous packing rules
#pragma pack(pop)

// Some vendors scramble a PE image to hide it: they erase its DOS signature, then invert each byte and swap its
// nibbles, except for these values, which stay as they are
static const UINT8 PE_SCRAMBLE_KEPT_BYTES[] = { 0x33, 0x55, 0xAA, 0xCC };

namespace PeMessages {
enum PeMessage {
    SmallerThanDosHeader = MessageFormats::Pe + 1,
    LegacyOptionRom = MessageFormats::Pe + 2,
    DosSignatureInvalid = MessageFormats::Pe + 3,
    DosHeaderInvalid = MessageFormats::Pe + 4,
    PeSignatureInvalid = MessageFormats::Pe + 5,
    PeHeaderInvalid = MessageFormats::Pe + 6,
    OptionalHeaderInvalid = MessageFormats::Pe + 7,
    OptionalHeaderSignatureInvalid = MessageFormats::Pe + 8,
    SmallerThanTeHeader = MessageFormats::Pe + 9,
    TeSignatureInvalid = MessageFormats::Pe + 10,
    TrustedKeyLeaked = MessageFormats::Pe + 11,
    ImageCutShort = MessageFormats::Pe + 12,
};
}

// Shows the headers of the PE32 image an item holds. A probe only says whether it is one, without messages
USTATUS parsePeImageSectionBody(ParserContext & context, const UModelIndex & index, const bool probe = false);
// The same for a TE image
USTATUS parseTeImageSectionBody(ParserContext & context, const UModelIndex & index, const bool probe = false);

// The size of the PE image at an offset by its headers, with the signature behind its sections, or 0 if there is
// none. It can be more than the data has. The size of the headers alone is set for an image only
UINT64 peImageEnd(const UByteArray & data, const UINT32 offset, UINT64 & headersEnd);
// The same for a TE image
UINT64 teImageEnd(const UByteArray & data, const UINT32 offset, UINT64 & headersEnd);

// The name of the machine a PE or TE image is built for
extern UString machineTypeToUString(UINT16 machineType);

#endif // UEFI_PE_H
