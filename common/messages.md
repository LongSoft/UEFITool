# Messages and their numbers

Every message has a number, so that programs which read the output can act on it. The text of a message may change at
any time, its number doesn't.

```
error PFR-001 at 80040h: Content hash of the Intel PFR block is invalid
```

- **Level:** `info`, `warning` or `error`. It isn't part of the number, as a message can get another level later.
- **Number:** the letters stand for the format, the three digits for the place in the code that adds the message. Two
  places with the same text have two numbers.
- **Place:** the offset in the image of the item the message is about, the same as `Base` in the report. An item in
  unpacked data has none there, so the line says `inside` and the offset of the item that holds this data. A message
  about the whole image has neither.

The GUI shows the level and the number, and a double click leads to the item.

## Rules

- A new message gets the next number of its format. Numbers aren't moved to bring them into an order.
- From version 1.0.0 on, the number of a message that was removed isn't used again, and its line stays in the list.
- The numbers are constants in the header of the format, and in `messagenumbers.h` for the formats that have no folder
  in `common/formats` yet. Their letters are in `messages.cpp`.
- Every number is used in one place of the code and listed in one table: here, or in the document of its format.

| Letters | Format | Listed |
|---|---|---|
| IMG | The image as a whole, and limits of the parser | below |
| RAW | Data found by searching raw areas | below |
| BRUTE | The brute-force search | below |
| BUILD | The image builder, not used yet | below |
| RANGE | Ranges of the flash with stored hashes | below |
| ADDR | Addresses of the image and the copies of volumes | below |
| CAP | UEFI, Toshiba and AMI capsules | below |
| VOL | Firmware volumes | below |
| FILE | Files of firmware volumes | below |
| SEC | Sections of files | below |
| DEPEX | Dependency expressions | below |
| PE | PE32 and TE executables | below |
| NSDB | NSDB stores of default settings | below |
| NVRAM | NVRAM volumes | below |
| VSS | VSS and VSS2 stores | below |
| FTW | Fault tolerant write stores | below |
| SLIC | SLIC public keys and markers | below |
| IFD | Intel images and their flash descriptor | below |
| IMD | $IMD directories | below |
| UCODE | Intel microcode | below |
| FIT | The firmware interface table | below |
| ACM | Intel authenticated code modules | below |
| BG | What Boot Guard's ACM and manifests share | below |
| KM | Boot Guard key manifests | below |
| BP | Boot Guard boot policies | below |
| PBP | Platform boot policies | below |
| FASR | FASR manifests | below |
| FSP | Intel FSP boot manifests | below |
| PFR | Intel PFR blocks | [intel_pfr.md](formats/intel/intel_pfr.md) |
| ME | Intel ME regions | below |
| FPT | The partition table of ME regions | below |
| IFWI | IFWI layouts of ME regions | below |
| BPDT | Boot partition descriptor tables | below |
| CPD | Code partition directories | below |
| MECODE | Code partitions of ME 6 to 10 | below |
| AMD | AMD images and their embedded firmware structure | below |
| PSP | AMD PSP and BIOS directories | below |
| AMI | AMI's keys and hash files | below |
| NVAR | AMI's NVAR stores | below |
| INS | Insyde's smaller formats | below |
| FDC | Insyde FDC stores | below |
| FDM | Insyde flash device maps | below |
| PHX | Phoenix flash maps and hash files | below |
| EVSA | Phoenix EVSA stores | below |
| CMDB | Phoenix CMDB stores | below |
| DELL | Dell hash tables and signatures | below |
| DVAR | Dell DVAR stores | below |
| HP | HP tables, signatures and the backup of the boot block | below |
| LENV | Lenovo LENV stores | below |
| SYSF | Apple SysF stores | below |
| SONY | Sony pictures | below |
| FUJ | Fujitsu's packed data | below |
| CTRL | Firmware of controllers | below |
| MCHP | Manifests of Microchip controllers | [microchip_manifest.md](formats/controllers/microchip_manifest.md) |

## IMG: the image as a whole, and limits of the parser

| Number | Level | Message |
|---|---|---|
| IMG-001 | warning | Items are nested more than ... levels deep, contents are not parsed |
| IMG-002 | error | Not a single Volume Top File is found, the image may be corrupted |
| IMG-003 | error | Image parsing failed with error ..., the brute-force search found items in it |
| IMG-004 | error | Parser invariant violated (...): ... |
| IMG-005 | error | ... parser invariant violation(s) found. This is a bug in UEFITool, please report it ... |
| IMG-006 | warning | Tree item of zero size |
| IMG-007 | warning | Too many records for one item, the rest are left out and the item stays where it is |
| IMG-008 | info | The ... hash is held in decompressed data, the bytes it covers are not recorded |

## RAW: data found by searching raw areas

| Number | Level | Message | Where |
|---|---|---|---|
| RAW-001 | error | ... at offset ... with size ... overlaps the end of data, only ... bytes are left |  |
| RAW-002 | error | Volume header parsing failed with error ... |  |
| RAW-003 | error | Intel microcode header parsing failed with error ... |  |
| RAW-004 | error | AMD microcode header parsing failed with error ... |  |
| RAW-005 | error | BPDT store parsing failed with error ... |  |
| RAW-006 | error | ... parsing failed with error ... | FIT, NSDB, LENV stores and HP signed range tables |
| RAW-007 | warning | Too many blocks of packed vendor data, the rest isn't searched |  |

## BRUTE: the brute-force search

| Number | Level | Message | Where |
|---|---|---|---|
| BRUTE-001 | info | Brute-force search found ... items |  |
| BRUTE-002 | warning | Brute-force search was stopped before it searched all data |  |
| BRUTE-003 | warning | Brute-force search stopped looking for ... at offset ..., after parsing candidates over ... times the size of the data |  |
| BRUTE-004 | error | Volume size stored in header ... is cut short by ... bytes at the end of the data searched |  |
| BRUTE-005 | error | Image parsing failed with error ... after the image was added |  |
| BRUTE-006 | error | Image size ... is cut short by ... bytes ... | PE32 and TE images |

## BUILD: the image builder, not used yet

| Number | Level | Message | Where |
|---|---|---|---|
| BUILD-001 | error | Building of capsules with ... items is not yet supported |  |
| BUILD-002 | error | Unexpected item subtype ... | capsule |
| BUILD-003 | error | Building of ... failed with error ... | capsule |
| BUILD-004 | error | Unexpected item type ... | capsule |
| BUILD-005 | error | New capsule size ... (...) is bigger than the original ... (...) |  |
| BUILD-006 | error | New capsule size ... (...) is smaller than the original ... (...) |  |
| BUILD-007 | error | Unexpected action ... | capsule |
| BUILD-008 | error | Building of region ... failed with error ... |  |
| BUILD-009 | error | Unknown region type |  |
| BUILD-010 | error | New image size ... (...) is bigger than the original ... (...) | Intel image |
| BUILD-011 | error | New image size ... (...) is smaller than the original ... (...) | Intel image |
| BUILD-012 | error | Unexpected action ... | Intel image |
| BUILD-013 | error | Unexpected item type ... | raw area |
| BUILD-014 | error | Building of ... failed with error ... | raw area |
| BUILD-015 | error | New area size ... (...) is bigger than the original ... (...) | raw area |
| BUILD-016 | error | New area size ... (...) is smaller than the original ... (...) | raw area |
| BUILD-017 | error | Unexpected action ... | raw area |
| BUILD-018 | error | Unexpected action ... | padding |
| BUILD-019 | error | Unexpected action ... | non-UEFI data |

## RANGE: ranges of the flash with stored hashes

| Number | Level | Message | Where |
|---|---|---|---|
| RANGE-001 | warning | ... protected range [...:...] is outside of the opened image, its hash can't be verified |  |
| RANGE-002 | warning | Suspicious protected range offset |  |
| RANGE-003 | error | Boot Guard IBB ... hash mismatch, opened image may refuse to boot |  |
| RANGE-004 | warning | Can't determine DXE volume offset, post-IBB protected range hash can't be verified | no DXE core in the image |
| RANGE-005 | warning | Can't determine DXE volume offset, post-IBB protected range hash can't be verified | the DXE core is in no volume |
| RANGE-006 | warning | Post-IBB protected range [...:...] uses unknown hash algorithm ... |  |
| RANGE-007 | error | Post-IBB protected range [...:...] hash mismatch, opened image may refuse to boot |  |
| RANGE-008 | warning | Can't determine DXE volume offset, AMI v1 protected range hash can't be verified | no DXE core in the image |
| RANGE-009 | warning | Can't determine DXE volume offset, AMI v1 protected range hash can't be verified | the DXE core is in no volume |
| RANGE-010 | error | AMI v1 protected range [...:...] hash mismatch, opened image may refuse to boot |  |
| RANGE-011 | error | AMI v2 protected range [...:...] hash mismatch, opened image may refuse to boot |  |
| RANGE-012 | error | AMI v3 protected ranges hash mismatch, opened image may refuse to boot |  |
| RANGE-013 | error | Phoenix protected range [...] hash mismatch, opened image may refuse to boot |  |
| RANGE-014 | warning | Microsoft PMDA protected range [...:...] uses unknown hash algorithm ... |  |
| RANGE-015 | error | Microsoft PMDA protected range [...:...] hash mismatch, opened image may refuse to boot |  |
| RANGE-016 | error | Insyde protected range [...:...] hash mismatch, opened image may refuse to boot |  |
| RANGE-017 | warning | Protected ranges given by address (...) can't be verified, as no volume top file maps the image |  |

## ADDR: addresses of the image and the copies of volumes

| Number | Level | Message |
|---|---|---|
| ADDR-001 | info | The last VTF appears inside compressed item |
| ADDR-002 | warning | The FIT pointer of the last VTF leads nowhere, but the one at the end of the image does, so the image ends at 4 GB |
| ADDR-003 | info | The image holds copies of ... volumes, ... bytes apart |
| ADDR-004 | warning | TE image is linked at 0, but has relocations |
| ADDR-005 | warning | ... TE images of the volume are linked for it to lie at ..., not ... |
| ADDR-006 | warning | TE image is linked where it lies, but others of its volume aren't |
| ADDR-007 | warning | TE image is linked to lie at ..., not ... |

## CAP: UEFI, Toshiba and AMI capsules

| Number | Level | Message |
|---|---|---|
| CAP-001 | error | UEFI capsule header size of ... (...) bytes is invalid |
| CAP-002 | error | UEFI capsule image size of ... (...) bytes is invalid |
| CAP-003 | error | Toshiba capsule header size of ... (...) bytes is invalid |
| CAP-004 | error | Toshiba capsule full size of ... (...) bytes is invalid |
| CAP-005 | error | AMI capsule image file is smaller than minimum size of 20h (32) bytes |
| CAP-006 | error | AMI capsule image offset of ... (...) bytes is invalid |
| CAP-007 | error | AMI capsule image size of ... (...) bytes is invalid |
| CAP-008 | info | Aptio capsule signature may become invalid after image modifications |
| CAP-009 | warning | Aptio capsule is signed with a leaked key (...), anyone can sign a modified one |
| CAP-010 | warning | Aptio capsule root key is leaked (...), anyone can sign capsules for firmware that trusts it |

## VOL: firmware volumes

| Number | Level | Message |
|---|---|---|
| VOL-001 | error | Volume size stored in header ... is cut short by ... bytes of free space |
| VOL-002 | error | Volume size stored in header ... runs into the next volume, taken as ... |
| VOL-003 | error | Volume size stored in header ... differs from calculated using block map ... |
| VOL-004 | error | Input volume size ... (...) is smaller than volume header size 40h (64) |
| VOL-005 | error | Volume header overlaps the end of data |
| VOL-006 | error | Extended volume header overlaps the end of data |
| VOL-007 | error | Input volume header length ... is smaller than volume header size |
| VOL-008 | error | Input volume header length ... is not a multiple of 2 |
| VOL-009 | warning | Unknown file system ... |
| VOL-010 | error | Volume header checksum is invalid |
| VOL-011 | warning | Alignment bits set on volume without alignment capability |
| VOL-012 | warning | Unaligned volume |
| VOL-013 | warning | Unknown volume revision ... |
| VOL-014 | warning | Non-UEFI data found in volume free space |
| VOL-015 | warning | Unknown FFS version ... |

## FILE: files of firmware volumes

| Number | Level | Message |
|---|---|---|
| FILE-001 | error | File header parsing failed with invalid size |
| FILE-002 | error | File header parsing failed with error ... |
| FILE-003 | warning | Files follow each other without alignment to 8 bytes |
| FILE-004 | warning | Unexpected bytes found in file alignment area, should all be ... |
| FILE-005 | warning | File with duplicate GUID ... |
| FILE-006 | warning | Too many pad file GUIDs to keep, the rest are left out |
| FILE-007 | warning | Unaligned file |
| FILE-008 | warning | File alignment ... is greater than parent volume alignment ... |
| FILE-009 | error | Invalid file header checksum ..., should be ... |
| FILE-010 | error | Invalid file data checksum ..., should be ... |
| FILE-011 | error | Invalid file tail value ... |
| FILE-012 | warning | Unknown file type ... |
| FILE-013 | error | File with a tail is too small |
| FILE-014 | error | Data checksum attribute set for empty file |
| FILE-015 | warning | Non-UEFI data found in padding file |

## SEC: sections of files

| Number | Level | Message | Where |
|---|---|---|---|
| SEC-001 | warning | Non-UEFI data found in sections area |  |
| SEC-002 | error | Section header parsing failed with error ... |  |
| SEC-003 | warning | Unexpected bytes found in section alignment area, should all be 00h |  |
| SEC-004 | warning | Section with unknown type ... |  |
| SEC-005 | info | GUIDed section signature may become invalid after modification |  |
| SEC-006 | warning | GUIDed section is signed with a leaked key (...), anyone can sign a modified one |  |
| SEC-007 | warning | CRC32 GUIDed section without AuthStatusValid attribute |  |
| SEC-008 | warning | Compressed GUIDed section without ProcessingRequired attribute |  |
| SEC-009 | warning | Signed GUIDed section without ProcessingRequired attribute |  |
| SEC-010 | error | Signed GUIDed section data offset ... points neither to its certificate nor past it |  |
| SEC-011 | error | CRC32 GUIDed section with invalid checksum |  |
| SEC-012 | warning | Signed GUIDed section with unknown certificate type |  |
| SEC-013 | warning | Signed GUIDed section with unknown certificate subtype |  |
| SEC-014 | warning | Processing required bit set for GUIDed section with unknown GUID |  |
| SEC-015 | error | AMD Zlib-compressed section with invalid compressed size |  |
| SEC-016 | error | Decompression failed with error ... | compressed section |
| SEC-017 | error | Decompressed size stored in header ... (...) differs from actual ... (...) | compressed section |
| SEC-018 | error | Can't guess the correct decompression algorithm, both preparse steps are failed | compressed section |
| SEC-019 | error | Decompressed data is empty | compressed section |
| SEC-020 | error | Decompression failed with error ... | GUIDed section, Tiano |
| SEC-021 | error | Can't guess the correct decompression algorithm, both preparse steps are failed | GUIDed section, Tiano |
| SEC-022 | error | Decompression failed with error ... | GUIDed section, LZMA |
| SEC-023 | error | Decompression failed with error ... | GUIDed section, LZMA with the x86 filter |
| SEC-024 | error | Decompression failed with error ... | GUIDed section, GZip |
| SEC-025 | error | Decompression failed with error ... | GUIDed section, Zlib |
| SEC-026 | error | Decompression failed with error ... | GUIDed section, Brotli |
| SEC-027 | error | Decompressed data is empty | GUIDed section |
| SEC-028 | error | GUID defined section can not be processed |  |
| SEC-029 | error | Apriori file has size that is not a multiple of 16 |  |

## DEPEX: dependency expressions

| Number | Level | Message | Where |
|---|---|---|---|
| DEPEX-001 | error | DEPEX section too short |  |
| DEPEX-002 | error | DEPEX section too long for a section starting with BEFORE opcode |  |
| DEPEX-003 | error | DEPEX section ends with non-END opcode | after BEFORE |
| DEPEX-004 | error | DEPEX section too long for a section starting with AFTER opcode |  |
| DEPEX-005 | error | DEPEX section ends with non-END opcode | after AFTER |
| DEPEX-006 | error | DEPEX section too short for a section starting with SOR opcode |  |
| DEPEX-007 | error | DEPEX section with a misplaced BEFORE opcode |  |
| DEPEX-008 | error | DEPEX section with a misplaced AFTER opcode |  |
| DEPEX-009 | error | DEPEX section with a misplaced SOR opcode |  |
| DEPEX-010 | error | The rest of DEPEX section too short for PUSH opcode |  |
| DEPEX-011 | error | DEPEX section has opcodes after END opcode |  |
| DEPEX-012 | warning | DEPEX section with unknown opcode ... |  |

## PE: PE32 and TE executables

| Number | Level | Message |
|---|---|---|
| PE-001 | error | Section body size is smaller than DOS header size |
| PE-002 | warning | PE32 image section holds a legacy option ROM |
| PE-003 | error | PE32 image with invalid DOS signature |
| PE-004 | error | PE32 image with invalid DOS header |
| PE-005 | error | PE32 image with invalid PE signature |
| PE-006 | error | PE32 image with invalid PE header |
| PE-007 | error | PE32 image with invalid PE optional header |
| PE-008 | error | PE32 image with invalid optional PE header signature |
| PE-009 | error | Section body size is smaller than TE header size |
| PE-010 | error | TE image with invalid TE signature |

## NSDB: NSDB stores of default settings

| Number | Level | Message |
|---|---|---|
| NSDB-001 | error | NSDB record at ... is invalid |

## NVRAM: NVRAM volumes

| Number | Level | Message |
|---|---|---|
| NVRAM-001 | error | Microcode candidate at offset ... can't be parsed: ... |
| NVRAM-002 | error | Volume size stored in header ... is cut short by ... bytes at the end of the data |
| NVRAM-003 | error | Volume candidate at offset ... can't be parsed: ... |

## VSS: VSS and VSS2 stores

| Number | Level | Message |
|---|---|---|
| VSS-001 | error | VSS store candidate at offset ... has invalid size ..., skipped |
| VSS-002 | error | VSS store candidate at offset ... can't be parsed: ... |
| VSS-003 | error | VSS2 store candidate at offset ... has invalid size ..., skipped |
| VSS-004 | error | VSS2 store candidate at offset ... can't be parsed: ... |

## FTW: fault tolerant write stores

| Number | Level | Message |
|---|---|---|
| FTW-001 | error | Can not determine FTW store size for candidate at offset ... |
| FTW-002 | error | FTW store candidate at offset ... can't be parsed: it runs past the end of the volume, and its header checksum is invalid |
| FTW-003 | error | FTW store at offset ... is cut at the end of the volume: its write queue is ... bytes, ... fit |
| FTW-004 | error | FTW store candidate at offset ... can't be parsed: ... |

## SLIC: SLIC public keys and markers

| Number | Level | Message |
|---|---|---|
| SLIC-001 | error | SLIC pubkey candidate at offset ... can't be parsed: ... |
| SLIC-002 | error | SLIC marker candidate at offset ... can't be parsed: ... |

## IFD: Intel images and their flash descriptor

| Number | Level | Message |
|---|---|---|
| IFD-001 | error | Input file is smaller than minimum descriptor size of ... (...) bytes |
| IFD-002 | error | Invalid descriptor master base ... |
| IFD-003 | error | Invalid descriptor region base ... |
| IFD-004 | error | Invalid descriptor component base ... |
| IFD-005 | warning | ... region is located outside of the opened image |
| IFD-006 | warning | Can't determine BIOS region start from Gigabyte-specific descriptor |
| IFD-007 | error | Descriptor parsing failed, BIOS region not found in descriptor |
| IFD-008 | error | ... region has intersection with flash descriptor |
| IFD-009 | error | ... region has intersection with ... region |
| IFD-010 | warning | BIOS region is empty, as the Gigabyte-specific descriptor puts it after the ME region, which ends at the end of the image |
| IFD-011 | warning | The top swap block size of ... leads to an empty block, the copy of the startup code is ... below the end of the BIOS region |
| IFD-012 | error | Descriptor backup copy at ... differs from the descriptor |
| IFD-013 | error | Descriptor hash at ... doesn't match the descriptor |
| IFD-014 | warning | Unknown flash descriptor version ... |
| IFD-015 | error | VSCC table at ..., ... bytes, runs past the descriptor |
| IFD-016 | warning | SPI flash with unknown JEDEC ID ... found in VSCC table |
| IFD-017 | warning | Region of unknown type found |

## IMD: $IMD directories

| Number | Level | Message |
|---|---|---|
| IMD-001 | error | Properties of $IMD record at ... run past it |
| IMD-002 | error | $IMD record at ... doesn't fit in the directory |

## UCODE: Intel microcode

| Number | Level | Message |
|---|---|---|
| UCODE-001 | error | Invalid microcode checksum ..., should be ... |
| UCODE-002 | error | Extended header of size ... (...) found, but it's damaged or has unknown format |

## FIT: the firmware interface table

| Number | Level | Message | Where |
|---|---|---|---|
| FIT-001 | warning | ... area at base ... is empty (...) | what an entry points to |
| FIT-002 | error | Not enough space to contain the whole FIT table |  |
| FIT-003 | error | FIT header size is 0 |  |
| FIT-004 | error | Invalid FIT table checksum ..., should be ..., it was calculated with the ChecksumValid bit clear |  |
| FIT-005 | error | Invalid FIT table checksum ..., should be ... |  |
| FIT-006 | error | Invalid FIT header type |  |
| FIT-007 | error | The FIT lists ... Key Manifests where one is allowed |  |
| FIT-008 | error | The FIT lists ... Boot Policies where one is allowed |  |
| FIT-009 | error | Second FIT header found, the table is damaged |  |
| FIT-010 | error | FIT entry #... not found in the image |  |
| FIT-011 | error | FIT entry #... of type ... points to ..., outside of the opened image |  |
| FIT-012 | info | FIT table candidate found, too small to contain real FIT |  |
| FIT-013 | info | FIT table candidate found, but not referenced from the last VTF |  |

## ACM: Intel authenticated code modules

| Number | Level | Message |
|---|---|---|
| ACM-001 | warning | Intel ACM with unknown header version ... found |
| ACM-002 | warning | Intel ACM with unknown subtype ... found |
| ACM-003 | error | Unable to parse the lists of the ACM information table |
| ACM-004 | error | Intel ACM header of version ... is too small for its XMSS key and signature |
| ACM-005 | error | Unable to parse ACM |

## BG: what Boot Guard's ACM and manifests share

| Number | Level | Message |
|---|---|---|
| BG-001 | info | Startup ACM found, but KeyManifest is not |
| BG-002 | warning | Startup ACM and Key Manifest found, Boot Policy is not |
| BG-003 | error | Boot Guard ... signature is invalid, opened image may refuse to boot |
| BG-004 | error | Boot Policy key hash stored in Key Manifest differs from the hash of the public key stored in Boot Policy |
| BG-005 | warning | Opened image uses a leaked Boot Guard ... key (...), rendering its Boot Guard useless |

## KM: Boot Guard key manifests

| Number | Level | Message |
|---|---|---|
| KM-001 | error | Key Manifest without KM hashes |
| KM-002 | error | Unable to parse Key Manifest |

## BP: Boot Guard boot policies

| Number | Level | Message | Where |
|---|---|---|---|
| BP-001 | error | Boot Policy without IBB segments | version 1 |
| BP-002 | error | Boot Policy without IBB hashes | version 2 |
| BP-003 | error | Boot Policy without IBB segments | version 2 |
| BP-004 | error | Unable to parse Boot Policy |  |

## PBP: platform boot policies

| Number | Level | Message |
|---|---|---|
| PBP-001 | error | Platform Boot Policy key hash differs from the Key Manifest's public key hash |
| PBP-002 | error | Platform Boot Policy doesn't fit in its item |
| PBP-003 | error | Platform Boot Policy element at ... runs past the policy |

## FASR: FASR manifests

| Number | Level | Message | Where |
|---|---|---|---|
| FASR-001 | error | FASR manifest at ... doesn't fit in its item |  |
| FASR-002 | error | Event ... of the FASR manifest at ... doesn't fit in it | its header and hash |
| FASR-003 | error | Event ... of the FASR manifest at ... has hashes other than one SHA-256 |  |
| FASR-004 | error | Event ... of the FASR manifest at ... doesn't fit in it | its data |
| FASR-005 | error | PCR value ... of the FASR manifest at ... doesn't fit in it |  |
| FASR-006 | error | PCR value ... of the FASR manifest at ... has hashes other than one SHA-256 |  |
| FASR-007 | error | PCR... of the FASR manifest at ... differs from the value its events give |  |

## FSP: Intel FSP boot manifests

| Number | Level | Message |
|---|---|---|
| FSP-001 | error | FSP-T has an invalid hash in the Intel FSP boot manifest |
| FSP-002 | error | Intel FSP boot manifest signature is invalid |

## ME: Intel ME regions

| Number | Level | Message | Where |
|---|---|---|---|
| ME-001 | warning | ME region is empty |  |
| ME-002 | warning | Manifest is signed with a leaked key (...), anyone can sign a modified one | ME 6 to 10 |
| ME-003 | error | ME region too small to fit ROM bypass vector |  |
| ME-004 | error | ME region too small to fit IFWI 1.6 layout header | when looking for the layout |
| ME-005 | error | ME region too small to fit IFWI 1.7 layout header | when looking for the layout |
| ME-006 | warning | Unknown ME region format |  |

## FPT: the partition table of ME regions

| Number | Level | Message |
|---|---|---|
| FPT-001 | error | Region too small to fit the FPT partition table header |
| FPT-002 | error | Too many FPT partition table entries |
| FPT-003 | error | ME region too small to fit the FPT partition table |
| FPT-004 | error | Corrupted ME region, too many header entries |
| FPT-005 | error | ME partition has intersection with ME partition table, skipped |
| FPT-006 | error | FPT partition is located outside of the opened image, skipped |
| FPT-007 | error | FPT partition can't fit into the region, truncated |
| FPT-008 | error | FPT partition crosses the end of the one it starts in, truncated |
| FPT-009 | info | FPT partition is located inside another FPT partition, skipped |
| FPT-010 | error | FPT partition intersects with previous one, skipped |

## IFWI: IFWI layouts of ME regions

| Number | Level | Message | Where |
|---|---|---|---|
| IFWI-001 | error | ME region too small to fit IFWI 1.6 layout header | when parsing it |
| IFWI-002 | error | IFWI partition has intersection with IFWI layout header, skipped | IFWI 1.6 |
| IFWI-003 | error | IFWI partition is located outside of the opened image, skipped | IFWI 1.6 |
| IFWI-004 | error | IFWI partition can't fit into the region, truncated | IFWI 1.6 |
| IFWI-005 | warning | IFWI partition is located inside another IFWI partition, skipped | IFWI 1.6 |
| IFWI-006 | error | IFWI partition intersects with previous one, skipped | IFWI 1.6 |
| IFWI-007 | error | ME region too small to fit IFWI 1.7 layout header | when parsing it |
| IFWI-008 | error | IFWI partition has intersection with IFWI layout header, skipped | IFWI 1.7 |
| IFWI-009 | error | IFWI partition is located outside of the opened image, skipped | IFWI 1.7 |
| IFWI-010 | error | IFWI partition can't fit into the region, truncated | IFWI 1.7 |
| IFWI-011 | warning | IFWI partition is located inside another IFWI partition, skipped | IFWI 1.7 |
| IFWI-012 | error | IFWI partition intersects with previous one, skipped | IFWI 1.7 |

## BPDT: boot partition descriptor tables

| Number | Level | Message |
|---|---|---|
| BPDT-001 | error | Invalid BpdtStore size (sizeCandidate = ..., restSize = ...) |
| BPDT-002 | error | BPDT region too small to fit BPDT partition table header |
| BPDT-003 | error | Too many BPDT partition table entries |
| BPDT-004 | error | BPDT region too small to fit BPDT partition table |
| BPDT-005 | error | BPDT partition has intersection with BPDT partition table, skipped |
| BPDT-006 | error | BPDT partition is located outside of the opened image, skipped |
| BPDT-007 | error | BPDT partition can't fit into its region, truncated |
| BPDT-008 | warning | BPDT partition is located inside another BPDT partition, skipped |
| BPDT-009 | error | BPDT partition intersects with previous one, skipped |
| BPDT-010 | warning | BPDT entry of unknown type found |

## CPD: code partition directories

| Number | Level | Message | Where |
|---|---|---|---|
| CPD-001 | error | CPD too small to fit rev1 partition table header |  |
| CPD-002 | error | CPD too small to fit rev2 partition table header |  |
| CPD-003 | warning | Unknown CPD partition table header version ... |  |
| CPD-004 | error | CPD too small to fit the whole partition table |  |
| CPD-005 | error | Partition size mismatch between partition table (...) and partition metadata (...) |  |
| CPD-006 | warning | CPD metadata without a code partition |  |
| CPD-007 | error | CPD partition has intersection with CPD partition table, skipped |  |
| CPD-008 | error | CPD partition is located outside of the opened image, skipped |  |
| CPD-009 | error | CPD partition is compressed but doesn't have metadata and can't fit into its region, length adjusted |  |
| CPD-010 | error | CPD partition can't fit into its region, truncated |  |
| CPD-011 | warning | CPD partition is located inside another CPD partition, skipped |  |
| CPD-012 | error | CPD partition intersects with previous one, skipped |  |
| CPD-013 | error | CPD manifest partition is compressed or has an invalid header, not parsed |  |
| CPD-014 | warning | CPD manifest is signed with a leaked key (...), anyone can sign a modified one |  |
| CPD-015 | warning | CPD partition of unknown type found |  |
| CPD-016 | info | Partition is split over two boot partitions, ... |  |
| CPD-017 | error | Decompression failed with error ... | module |
| CPD-018 | error | Decompressed data is empty | module |
| CPD-019 | error | Decompressed size stored in metadata ... (...) differs from actual ... (...) |  |
| CPD-020 | error | Module matches its image hash neither compressed nor uncompressed |  |
| CPD-021 | warning | IFWI Partition Manifest hash size is ..., maximum allowed is ..., truncated |  |
| CPD-022 | warning | CPD extension of unknown type ... found |  |

## MECODE: code partitions of ME 6 to 10

| Number | Level | Message | Where |
|---|---|---|---|
| MECODE-001 | error | ... doesn't fit into its partition, skipped |  |
| MECODE-002 | error | ... starts in another module, skipped |  |
| MECODE-003 | error | Code hash of the partition is invalid |  |
| MECODE-004 | error | Module doesn't match its image hash |  |
| MECODE-005 | error | Decompression failed with error ... | module |
| MECODE-006 | error | Decompressed data is empty | module |
| MECODE-007 | error | ... partition hash is invalid | ME update image |

## AMD: AMD images and their embedded firmware structure

| Number | Level | Message | Where |
|---|---|---|---|
| AMD-001 | error | FET candidate found at offset ..., too small to contain at least one directory table pointer |  |
| AMD-002 | info | ... at offset ... was already parsed |  |
| AMD-003 | error | ... directory table is invalid (...) | PSP directory |
| AMD-004 | error | ... directory table is invalid (...) | BIOS directory |
| AMD-005 | error | Embedded firmware structure at offset ... was not fully parsed |  |

## PSP: AMD PSP and BIOS directories

| Number | Level | Message | Where |
|---|---|---|---|
| PSP-001 | error | ... at offset ... is outside of the image, skipped |  |
| PSP-002 | info | Skipping already added item at ...: ... |  |
| PSP-003 | error | ... at offset ... overlaps the header or tail of ..., skipped |  |
| PSP-004 | warning | ... at offset ... would be nested more than ... levels deep, skipped |  |
| PSP-005 | warning | ... at offset ... is inside ..., skipped |  |
| PSP-006 | error | ... at offset ... overlaps ..., skipped |  |
| PSP-007 | error | ISH directory table at offset ... checksum is invalid |  |
| PSP-008 | warning | Unknown directory table at offset ... |  |
| PSP-009 | error | Failed to parse PSP directory table pointed to by ISH directory table |  |
| PSP-010 | error | PSP directory table location (...) is invalid |  |
| PSP-011 | error | Failed to parse directory table pointed to by Combo directory table (entry ...) |  |
| PSP-012 | error | Directory table location (...) pointed to by Combo directory table (entry ...) is invalid |  |
| PSP-013 | error | Invalid location (...) or mode (...) for file: ... | BIOS directory |
| PSP-014 | warning | No BIOS binary at offset ..., the ... bytes there don't end in a jump |  |
| PSP-015 | error | Failed to parse BIOS directory file: ... |  |
| PSP-016 | error | Invalid location (...) or mode (...) for file: ... | PSP directory |
| PSP-017 | warning | No embedded firmware structure at offset ..., other data is there |  |
| PSP-018 | error | Failed to parse PSP directory file: ... |  |
| PSP-019 | error | Invalid offset ... of a directory table |  |
| PSP-020 | error | Directory table at offset ... is outside of the image |  |
| PSP-021 | warning | Directory table at offset ... is nested more than ... levels deep, skipped |  |
| PSP-022 | info | There is no directory table at offset ... |  |
| PSP-023 | warning | Directory table header at offset ... has unsupported cookie ... |  |
| PSP-024 | error | ... directory table header is unexpected here |  |
| PSP-025 | error | ... directory table header at offset ... is not within the image | the fixed part |
| PSP-026 | error | ... directory table header at offset ... is not within the image | the whole header |
| PSP-027 | error | ... directory table at offset ... is not within the image |  |
| PSP-028 | error | ... directory table at offset ... checksum is invalid |  |
| PSP-029 | error | ... directory region at offset ... is not fully within the image |  |
| PSP-030 | error | ... directory region at offset ... overlaps the volume at offset ..., truncated |  |
| PSP-031 | warning | Unknown directory table |  |
| PSP-032 | warning | Copy of the ... directory table at offset ... at offset ..., in a region HP's ROM layout names as large as the one at ... |  |
| PSP-033 | info | Skipping ... directory regular file with no size: ... |  |
| PSP-034 | error | Decompression failed with error: ... | file of a directory |
| PSP-035 | info | ... at offset ..., which no other table names |  |

## AMI: AMI's keys and hash files

| Number | Level | Message |
|---|---|---|
| AMI-001 | warning | AMI firmware key is leaked (...), anyone can sign capsules this firmware accepts |
| AMI-002 | error | Unknown or corrupted AMI protected ranges hash file |

## NVAR: AMI's NVAR stores

| Number | Level | Message |
|---|---|---|
| NVAR-001 | error | GUID store with ... GUIDs doesn't fit into the rest of the NVAR store, ignored |
| NVAR-002 | error | File can't be parsed as NVAR variable store |
| NVAR-003 | error | Unable to parse AMI NVAR storage: ... |

## INS: Insyde's smaller formats

| Number | Level | Message | Where |
|---|---|---|---|
| INS-001 | error | Hash of the ME recovery capsule is invalid |  |
| INS-002 | error | ... can't be unpacked | software list |

## FDC: Insyde FDC stores

| Number | Level | Message |
|---|---|---|
| FDC-001 | error | Insyde FDC store candidate at offset ... can't be parsed: ... |

## FDM: Insyde flash device maps

| Number | Level | Message |
|---|---|---|
| FDM-001 | warning | FlashDeviceMap store with unknown entry format or size |
| FDM-002 | warning | FlashDeviceMap entry with unknown attributes ... |
| FDM-003 | warning | Insyde Flash Device Map candidate with unknown revision ... |

## PHX: Phoenix flash maps and hash files

| Number | Level | Message |
|---|---|---|
| PHX-001 | warning | Phoenix protected ranges hash file states the size of its table, ..., as its own, which is ... |
| PHX-002 | error | Unknown or corrupted Phoenix protected ranges hash file |
| PHX-003 | warning | Phoenix protected ranges hash file entries fit ... layout, no hash is checked |
| PHX-004 | error | Phoenix SCT flash map in variable data can't be parsed: ... |
| PHX-005 | error | Phoenix SCT flash map candidate at offset ... can't be parsed: ... |

## EVSA: Phoenix EVSA stores

| Number | Level | Message |
|---|---|---|
| EVSA-001 | error | Data variable with invalid GUID ID and invalid variable ID |
| EVSA-002 | error | Data variable with invalid GUID ID |
| EVSA-003 | error | Data variable with invalid variable ID |
| EVSA-004 | error | Phoenix EVSA store candidate at offset ... can't be parsed: ... |

## CMDB: Phoenix CMDB stores

| Number | Level | Message |
|---|---|---|
| CMDB-001 | error | Phoenix CMDB store candidate at offset ... has invalid TotalSize ..., skipped |
| CMDB-002 | error | Phoenix CMDB store candidate at offset ... can't be parsed: ... |

## DELL: Dell hash tables and signatures

| Number | Level | Message |
|---|---|---|
| DELL-001 | error | Signature of the ... is invalid |
| DELL-002 | warning | ME range at flash offset ... in the Dell hash table has an invalid hash |
| DELL-003 | error | Range at flash offset ... in the Dell hash table has an invalid hash |

## DVAR: Dell DVAR stores

| Number | Level | Message |
|---|---|---|
| DVAR-001 | warning | DVAR entry with unknown state ... |
| DVAR-002 | warning | DVAR entry with unknown flags ... |
| DVAR-003 | warning | DVAR entry with unknown type ... |
| DVAR-004 | error | ... variable with invalid namespace GUID |

## HP: HP tables, signatures and the backup of the boot block

| Number | Level | Message |
|---|---|---|
| HP-001 | warning | HP ROM layout table has no zero entry at its end |
| HP-002 | error | HP signed range table has an invalid signature of its own |
| HP-003 | error | Signature ... of the HP signed range table is invalid, opened image may refuse to boot |
| HP-004 | error | HP boot block backup can't be unpacked |
| HP-005 | error | No volume has the hash that the HP $FVMNSIG page signs |
| HP-006 | error | Signature of the HP boot block ... is invalid |

## LENV: Lenovo LENV stores

| Number | Level | Message |
|---|---|---|
| LENV-001 | error | LENV store checksum is invalid |
| LENV-002 | error | LENV record at ... doesn't fit in the store |
| LENV-003 | error | LENV store holds ... records, its header counts ... |

## SYSF: Apple SysF stores

| Number | Level | Message |
|---|---|---|
| SYSF-001 | error | Apple SysF store candidate at offset ... can't be parsed: ... |

## SONY: Sony pictures

| Number | Level | Message | Where |
|---|---|---|---|
| SONY-001 | error | ... checksum is invalid | picture |

## FUJ: Fujitsu's packed data

| Number | Level | Message |
|---|---|---|
| FUJ-001 | error | Fujitsu packed data can't be unpacked |

## CTRL: firmware of controllers

| Number | Level | Message | Where |
|---|---|---|---|
| CTRL-001 | error | ... signature is invalid | ENE |
| CTRL-002 | error | HP controller firmware signature is invalid |  |
| CTRL-003 | error | ... signature is invalid | SMSC |
| CTRL-004 | error | ... code checksum is invalid | Microchip |
| CTRL-005 | error | ... header hash is invalid | Microchip |
| CTRL-006 | error | ... code hash is invalid | Microchip |
| CTRL-007 | error | ... header signature is invalid | Microchip |
| CTRL-008 | error | ... code signature is invalid | Microchip |
| CTRL-009 | error | ... code checksum is invalid | keyboard controller |
| CTRL-010 | error | ... checksum is invalid | Insyde |
| CTRL-011 | error | ... hash is invalid | Texas Instruments |
| CTRL-012 | error | ... header hash is invalid | Texas Instruments |
| CTRL-013 | error | ... configuration hash is invalid | Texas Instruments |
| CTRL-014 | error | ... checksum is invalid | AMD IMC |
| CTRL-015 | error | ... checksum is invalid | AMD Promontory |
| CTRL-016 | error | ... checksum is invalid | Nuvoton |
| CTRL-017 | error | ... checksum is invalid | ASUS |
| CTRL-018 | error | ... hash is invalid | ASUS |
| CTRL-019 | error | ... signature is invalid | ASUS |
| CTRL-020 | error | ... hash is invalid | Huawei, an area of the firmware |
| CTRL-021 | error | ... signature is invalid | Huawei |
| CTRL-022 | error | ... hash is invalid | Huawei |
