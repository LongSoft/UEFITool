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
- The numbers are constants in the header of the format. Those of the parser's core and of some formats are in
  `messages.h`. Their letters are in `messages.cpp`.
- Every number is used in one place of the code and listed in one table: here, or in the document of its format.

| Letters | Format | Listed |
|---|---|---|
| IMG | The image as a whole, and limits of the parser | below |
| RAW | Data found by searching raw areas | below |
| BRUTE | The brute-force search | below |
| BUILD | The image builder | below |
| RANGE | Ranges of the flash with stored hashes | below |
| ADDR | Addresses of the image and the copies of volumes | below |
| CAP | UEFI, Toshiba and AMI capsules | [uefi_capsule.md](formats/uefi/uefi_capsule.md) |
| VOL | Firmware volumes | [uefi_volume.md](formats/uefi/uefi_volume.md) |
| FILE | Files of firmware volumes | [uefi_file.md](formats/uefi/uefi_file.md) |
| SEC | Sections of files | [uefi_section.md](formats/uefi/uefi_section.md) |
| DEPEX | Dependency expressions | [uefi_depex.md](formats/uefi/uefi_depex.md) |
| PE | PE32 and TE executables | [uefi_pe.md](formats/uefi/uefi_pe.md) |
| NSDB | NSDB stores of default settings | [uefi_nsdb.md](formats/uefi/uefi_nsdb.md) |
| PCD | Databases of platform settings | [uefi_pcd_database.md](formats/uefi/uefi_pcd_database.md) |
| NVRAM | NVRAM volumes | below |
| VSS | VSS and VSS2 stores | [uefi_vss.md](formats/uefi/uefi_vss.md) |
| FTW | Fault tolerant write stores | [uefi_ftw.md](formats/uefi/uefi_ftw.md) |
| IFD | Intel images and their flash descriptor | [intel_image.md](formats/intel/intel_image.md) |
| IMD | $IMD directories | [intel_imd.md](formats/intel/intel_imd.md) |
| UCODE | Intel microcode | [intel_microcode.md](formats/intel/intel_microcode.md) |
| FIT | The firmware interface table | [intel_fit.md](formats/intel/intel_fit.md) |
| ACM | Intel authenticated code modules | [intel_acm.md](formats/intel/intel_acm.md) |
| BG | What Boot Guard's ACM and manifests share | [intel_boot_guard.md](formats/intel/intel_boot_guard.md) |
| KM | Boot Guard key manifests | [intel_key_manifest.md](formats/intel/intel_key_manifest.md) |
| BP | Boot Guard boot policies | [intel_boot_policy.md](formats/intel/intel_boot_policy.md) |
| PBP | Platform boot policies | [intel_platform_boot_policy.md](formats/intel/intel_platform_boot_policy.md) |
| FASR | FASR manifests | [fasr_manifest.md](formats/misc/fasr_manifest.md) |
| FSP | Intel FSP boot manifests | [intel_fsp.md](formats/intel/intel_fsp.md) |
| PFR | Intel PFR blocks | [intel_pfr.md](formats/intel/intel_pfr.md) |
| ME | Intel ME regions | below |
| FPT | The partition table of ME regions | [intel_fpt.md](formats/intel/intel_fpt.md) |
| IFWI | IFWI layouts of ME regions | [intel_ifwi.md](formats/intel/intel_ifwi.md) |
| BPDT | Boot partition descriptor tables | [intel_bpdt.md](formats/intel/intel_bpdt.md) |
| CPD | Code partition directories | [intel_cpd.md](formats/intel/intel_cpd.md), [intel_cpd_hashes.md](formats/intel/intel_cpd_hashes.md) |
| MECODE | Code partitions of ME 6 to 10 | [intel_me_code.md](formats/intel/intel_me_code.md) |
| AMD | AMD images and their embedded firmware structure | below |
| PSP | AMD PSP and BIOS directories | below |
| AMI | AMI's keys and hash files | below |
| NVAR | AMI's NVAR stores | [ami_nvar.md](formats/ami/ami_nvar.md) |
| INS | Insyde's smaller formats | below |
| FDC | Insyde FDC stores | [insyde_fdc.md](formats/insyde/insyde_fdc.md) |
| FDM | Insyde flash device maps | [insyde_flash_device_map.md](formats/insyde/insyde_flash_device_map.md) |
| PHX | Phoenix flash maps, hash files and older firmware | below |
| EVSA | Phoenix EVSA stores | [phoenix_evsa.md](formats/phoenix/phoenix_evsa.md) |
| CMDB | Phoenix CMDB stores | [phoenix_cmdb.md](formats/phoenix/phoenix_cmdb.md) |
| DELL | Dell hash tables, signatures and Wi-Fi firmware | below |
| DVAR | Dell DVAR stores | [dell_dvar.md](formats/dell/dell_dvar.md) |
| HP | HP tables, signatures and the backup of the boot block | below |
| LENV | Lenovo LENV stores | [lenovo_lenv.md](formats/lenovo/lenovo_lenv.md) |
| TCPA | Lenovo TCPA blocks | [lenovo_tcpa_block.md](formats/lenovo/lenovo_tcpa_block.md) |
| PFAT | AMI BIOS Guard packages | [ami_bios_guard_package.md](formats/ami/ami_bios_guard_package.md) |
| SYSF | Apple SysF stores | [apple_sysf.md](formats/apple/apple_sysf.md) |
| SONY | Sony pictures | [sony_picture.md](formats/sony/sony_picture.md) |
| FUJ | Fujitsu's packed data | [fujitsu_packed.md](formats/fujitsu/fujitsu_packed.md) |
| PIC | Pictures | [pictures.md](formats/misc/pictures.md) |
| ABS | Absolute's packed agent | [absolute_agent.md](formats/absolute/absolute_agent.md) |
| PPAM | Intel PPAM modules and their manifests | [intel_ppam.md](formats/intel/intel_ppam.md) |
| BGS | BIOS Guard scripts | [intel_bios_guard.md](formats/intel/intel_bios_guard.md) |
| CSEFS | CSE file systems | [intel_cse_fs.md](formats/intel/intel_cse_fs.md) |
| CBFS | CBFS, the file system of coreboot images | [coreboot_cbfs.md](formats/coreboot/coreboot_cbfs.md) |
| SLIC | SLIC public keys and markers | [microsoft_slic.md](formats/microsoft/microsoft_slic.md) |
| VBOOT | key blocks of verified boot | [coreboot_vboot.md](formats/coreboot/coreboot_vboot.md) |
| QCOM | images of Qualcomm boards | [qualcomm_image.md](formats/qualcomm/qualcomm_image.md), [qualcomm_hash_segment.md](formats/qualcomm/qualcomm_hash_segment.md) |
| VAR2 | Qualcomm VAR2 stores | [qualcomm_var2.md](formats/qualcomm/qualcomm_var2.md) |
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
| IMG-009 | warning | Volume with ... executables is not covered by any known hash or signature |
| IMG-010 | warning | Volume has room for another executable at base ...h, ...h bytes not covered by any known hash or signature |
| IMG-011 | warning | Volume with ... executables also holds a variable store, so it stays writable |
| IMG-012 | warning | ... volumes without executables are not covered by any known hash or signature, the first at base ...h |
| IMG-013 | warning | DXE volume has a PEI module that a driver refers to, so S3 resume may run it: ... |
| IMG-014 | warning | ... volumes with executables are protected only by hashes that no known signature covers, the first at base ...h |
| IMG-015 | info | This image has microcode for a processor that UEFITool doesn't know yet (CPUID ...h), or This looks like a dump of a Xeon 6 board that has been in use, and UEFITool hasn't been tested with one yet. Nothing is wrong with it, but it would help as a sample ... |
| IMG-016 | warning | Too many items, the rest isn't parsed |
| IMG-017 | warning | Too many messages, the rest is left out |

IMG-009 comes only for images that have hashes or signatures over other volumes with executables. It counts the
executables that the firmware runs itself, and leaves out copies of covered volumes. A check that UEFITool doesn't know can
still cover the volume.

IMG-010 is about the other volumes, those with covered executables. The firmware finds the files of a volume by their
headers, one behind the other, up to the free space. So a file can be added where it looks for a header, if nothing covers the
bytes there. The message names the first such place of a volume that has room for a small executable. Other free space is
safe, because the firmware never looks there.

IMG-011 doesn't depend on hashes. The firmware changes variables while it runs, so the flash around their store can't be
locked, and neither can the executables next to it.

IMG-012 comes once for an image with covered executables. It counts the volumes that hold only data or nothing, but have
room for an executable at a place as IMG-010 describes. Whether the firmware looks for files to run in such a volume can't
be told from the image.

IMG-013 is about PEI modules next to drivers, in a volume without the PEI core. On the way to sleep (S3), firmware writes a
boot script into memory, and on the way back it runs the script before it locks anything. A script can name code to run, and
drivers load PEI modules into memory for that. An attacker who can change this memory has their own code run then, whatever
protects the script itself. The message comes when an executable of the DXE phase has the GUID of such a module. That the
driver does run it on resume can't be told from the image.

IMG-014 comes once for an image in which a valid signature protects other volumes with executables, such as the one of Boot
Guard over the first boot block, directly or through hashes it covers. Who changes one of the volumes in the message can
change its hash as well, and nothing known notices it. A check that UEFITool doesn't know can still protect them. Copies of
volumes that a signature protects are left out, as the firmware checks a copy as it does the volume. The Security tab says
for every image with such hashes whether signatures protect them, whether they don't, or why that can't be told.

IMG-015 comes at most once for an image, and only asks. UEFITool never sends anything. A processor is unknown when
a microcode update for it is in the image and the list in `knownprocessors.cpp` doesn't have its family and model.
That list has the processors whose images are parsed right, and older ones that are no news. A new processor goes
into it once an image of it was looked at. Updates with a wrong checksum don't count, and neither does what only
the brute-force search finds. A board has been in use when its image has a variable for a boot option, such as
Boot0001. Dumps of such boards can hold private data, so the message says it before it asks for one.

## RAW: data found by searching raw areas

| Number | Level | Message | Where |
|---|---|---|---|
| RAW-001 | error | ... at offset ... with size ... overlaps the end of data, only ... bytes are left |  |
| RAW-002 | error | Volume header parsing failed with error ... |  |
| RAW-003 | error | Intel microcode header parsing failed with error ... |  |
| RAW-004 | error | AMD microcode header parsing failed with error ... |  |
| RAW-005 | error | BPDT store parsing failed with error ... |  |
| RAW-007 | warning | Too many blocks of packed vendor data, the rest isn't searched |  |
| RAW-008 | warning | Packed data unpacks to too much, the rest isn't searched |  |

## BRUTE: the brute-force search

| Number | Level | Message | Where |
|---|---|---|---|
| BRUTE-001 | info | Brute-force search found ... items |  |
| BRUTE-002 | warning | Brute-force search was stopped before it searched all data |  |
| BRUTE-003 | warning | Brute-force search stopped looking for ... at offset ..., after parsing candidates over ... times the size of the data |  |
| BRUTE-004 | error | Volume size stored in header ... is cut short by ... bytes at the end of the data searched |  |
| BRUTE-005 | error | Image parsing failed with error ... after the image was added |  |
| BRUTE-006 | error | Image size ... is cut short by ... bytes ... | PE32 and TE images |

## BUILD: the image builder

The builder has no messages yet. An earlier one used the numbers 001 to 019, so the next free number is 020.

## RANGE: ranges of the flash with stored hashes

| Number | Level | Message | Where |
|---|---|---|---|
| RANGE-001 | warning | ... protected range at addresses [...:...] is outside of the opened image, its hash can't be verified | only a part of the flash is open |
| RANGE-003 | error | Boot Guard IBB ... hash mismatch, opened image may refuse to boot |  |
| RANGE-004 | warning | Can't determine DXE volume offset, post-IBB protected range hash can't be verified | no DXE core in the image |
| RANGE-005 | warning | Can't determine DXE volume offset, post-IBB protected range hash can't be verified | the DXE core is in no volume |
| RANGE-006 | warning | Post-IBB protected range [...:...] uses unknown hash algorithm ... |  |
| RANGE-007 | error | Post-IBB protected range [...:...] hash mismatch, opened image may refuse to boot |  |
| RANGE-008 | warning | Can't determine DXE volume offset, AMI v1 protected range hash can't be verified | no DXE core in the image |
| RANGE-009 | warning | Can't determine DXE volume offset, AMI v1 protected range hash can't be verified | the DXE core is in no volume |
| RANGE-010 | error | AMI v1 protected range [...:...] hash mismatch, opened image may refuse to boot |  |
| RANGE-011 | error | AMI v2 protected range [...:...] hash mismatch, opened image may refuse to boot | not for the backup of a valid boot block, which the info of the hash file tells about |
| RANGE-012 | error | AMI v3 protected ranges hash mismatch, opened image may refuse to boot | leads to the hash file |
| RANGE-013 | error | Phoenix protected range [...] hash mismatch, opened image may refuse to boot; or: isn't empty, but its hash is the one of an empty range |  |
| RANGE-014 | warning | Microsoft PMDA protected range [...:...] uses unknown hash algorithm ... |  |
| RANGE-015 | error | Microsoft PMDA protected range [...:...] hash mismatch, opened image may refuse to boot |  |
| RANGE-016 | error | Insyde protected range [...:...] hash mismatch, opened image may refuse to boot |  |
| RANGE-017 | warning | Protected ranges given by address (...) can't be verified, as no volume top file maps the image |  |
| RANGE-018 | warning | Boot Guard BSIS protected range [...:...] uses unknown hash algorithm ... |  |
| RANGE-019 | error | Boot Guard BSIS protected range [...:...] hash mismatch, opened image may refuse to boot |  |
| RANGE-020 | warning | Boot Guard IBB hash of the second boot block mismatch, opened image may refuse to boot after a top swap | the backup was modified. Without a backup, only the info of the policy says so |
| RANGE-021 | warning | Protected ranges are too much to hash, the rest isn't verified | they name many times the bytes of the image, as only damaged or made images do |

## ADDR: addresses of the image and the copies of volumes

| Number | Level | Message |
|---|---|---|
| ADDR-001 | info | The last VTF appears inside compressed item |
| ADDR-002 | warning | The FIT pointer of the last VTF leads nowhere, but the one at the end of the image does, so the image ends at 4 GB |
| ADDR-003 | info | The image holds copies of ... volumes, ... bytes apart |
| ADDR-004 | warning | TE image is linked at 0, but has relocations |
| ADDR-005 | warning | ... TE images of the volume are linked for volume address ..., but the volume is at ... |
| ADDR-006 | warning | TE image is linked for its own address, but others of its volume aren't |
| ADDR-007 | warning | TE image is linked for address ..., but is at ... |
| ADDR-008 | warning | The image has ... IBB loader partitions, the first ... are mapped |

## NVRAM: NVRAM volumes

| Number | Level | Message |
|---|---|---|
| NVRAM-002 | error | Volume size stored in header ... is cut short by ... bytes at the end of the data |

## ME: Intel ME regions

| Number | Level | Message | Where |
|---|---|---|---|
| ME-001 | warning | ME region is empty |  |
| ME-002 | warning | Manifest is signed with a leaked key (...), anyone can sign a modified one | a module of ME 6 to 10 or a CPD manifest |
| ME-003 | error | ME region too small to fit ROM bypass vector |  |
| ME-004 | error | ME region too small to fit IFWI 1.6 layout header | when looking for the layout |
| ME-005 | error | ME region too small to fit IFWI 1.7 layout header | when looking for the layout |
| ME-006 | warning | Unknown ME region format |  |
| ME-007 | error | RSA signature of the ME manifest is invalid | a module of ME 6 to 10 or a CPD manifest |
| ME-008 | error | XMSS signature of the ME manifest is invalid | a CPD manifest of header version 41002h |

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
| PSP-006 | error | ... at offset ... overlaps ..., skipped | not for BIOS NV storage in an NVRAM volume, and not for the BIOS RTM firmware, S3 NV data or BIOS binary that begins inside a volume |
| PSP-007 | error | ISH directory table at offset ... checksum is invalid |  |
| PSP-008 | warning | Unknown directory table at offset ... |  |
| PSP-009 | error | Failed to parse PSP directory table pointed to by ISH directory table |  |
| PSP-010 | error | PSP directory table location (...) is invalid |  |
| PSP-011 | error | Failed to parse directory table pointed to by Combo directory table (entry ...) | not for an empty place, which gives PSP-022 |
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
| PSP-036 | error | Signature of the PSP file is invalid | the file was changed, or signed with another key of the same ID |
| PSP-037 | error | Signature of the PSP key is invalid | the key was changed, so nothing vouches for what it signs |
| PSP-038 | error | Signature of the BIOS is invalid | the BIOS binary or a BIOS directory was changed |
| PSP-039 | error | Checksum of the APCB is invalid | the configuration block was changed or damaged |
| PSP-040 | error | Signed PSP file can't be unpacked | the file was changed or damaged. Its signature is in the packed data |
| PSP-041 | error | ... directory table at offset ... has too many entries (...) | the table is damaged, or isn't one |

## AMI: AMI's keys and hash files

| Number | Level | Message |
|---|---|---|
| AMI-001 | warning | AMI firmware key is leaked (...), anyone can sign capsules this firmware accepts |
| AMI-002 | error | Unknown or corrupted AMI protected ranges hash file |
| AMI-003 | warning | Aptio capsule header copy is signed with a leaked key (...), anyone can sign a modified image |
| AMI-004 | warning | Aptio capsule header copy holds a leaked root key (...), anyone can sign capsules for firmware that trusts it |
| AMI-005 | warning | Area at ... doesn't match its hash in the AMI hashed ROM layout |
| AMI-006 | info | Area at ... doesn't match its hash in the AMI hashed ROM layout, but the firmware doesn't check it |

## INS: Insyde's smaller formats

| Number | Level | Message | Where |
|---|---|---|---|
| INS-001 | error | Hash of the ME recovery capsule is invalid |  |
| INS-002 | error | ... can't be unpacked | software list |
| INS-003 | warning | Key file lists a leaked key (...), which anyone can sign with |  |

## PHX: Phoenix flash maps, hash files and older firmware

| Number | Level | Message |
|---|---|---|
| PHX-001 | warning | Phoenix protected ranges hash file has ... bytes, but its header states only the size of its table, ... |
| PHX-002 | error | Unknown or corrupted Phoenix protected ranges hash file |
| PHX-003 | warning | Phoenix protected ranges hash file entries fit ... layout, no hash is checked |
| PHX-004 | error | Phoenix SCT flash map in variable data can't be parsed: ... |
| PHX-005 | error | Phoenix SCT flash map candidate at offset ... can't be parsed: ... |
| PHX-006 | warning | Key file lists a leaked key (...), which anyone can sign with |
| PHX-007 | error | Data checksum of the Phoenix file is invalid |
| PHX-008 | error | Phoenix variable store checksum is invalid |
| PHX-009 | error | Phoenix variable checksum is invalid |
| PHX-010 | error | Phoenix block directory checksum is invalid |
| PHX-011 | error | Checksum of the range with Phoenix blocks is invalid |

## DELL: Dell hash tables, signatures and Wi-Fi firmware

| Number | Level | Message |
|---|---|---|
| DELL-001 | error | Signature of the ... is invalid |
| DELL-002 | warning | ME range at flash offset ... in the Dell hash table has an invalid hash |
| DELL-003 | error | Range at flash offset ... in the Dell hash table has an invalid hash |
| DELL-004 | error | Dell WLAN firmware can't be unpacked to the size its header gives |
| DELL-005 | warning | Dell volume hash table has the hashes of a volume that isn't there |

## HP: HP tables, signatures and the backup of the boot block

| Number | Level | Message |
|---|---|---|
| HP-001 | warning | HP ROM layout table has no zero entry at its end |
| HP-002 | error | HP signed range table has an invalid signature of its own |
| HP-003 | error | Signature ... of the HP signed range table is invalid, opened image may refuse to boot |
| HP-004 | error | HP boot block backup can't be unpacked |
| HP-005 | error | No volume has the hash that the HP $FVMNSIG page signs |
| HP-006 | error | Signature of the HP boot block ... is invalid |
| HP-007 | error | Checksum of the HP version block is invalid |
| HP-008 | error | HP flash hash table has an invalid hash of the range at ... |
| HP-009 | error | HSS signature of the HP flash hash table is invalid |
| HP-010 | error | RSA signature of the HP flash hash table is invalid |
| HP-011 | error | HP volume signature is invalid |
| HP-012 | error | Signature of the HP boot block copy is invalid |
| HP-013 | error | Signature of the HP $HS2 or $HSS block is invalid |
| HP-014 | error | Checksum of the HP $HCS block is invalid |
| HP-015 | error | Signature 2 of the HP $FVMNSIG page is invalid |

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
| CTRL-020 | error | ... hash is invalid | Huawei/Lenovo, an area of the firmware |
| CTRL-021 | error | ... signature is invalid | Huawei/Lenovo |
| CTRL-022 | error | ... hash is invalid | Huawei/Lenovo |
| CTRL-023 | error | HP controller firmware HSS signature of the keys is invalid |  |
| CTRL-024 | error | HP controller firmware HSS signature of the code is invalid |  |
| CTRL-025 | error | ... header checksum is invalid | Huawei/Lenovo, a package |
| CTRL-026 | error | ... firmware checksum is invalid | Huawei/Lenovo, a package |
| CTRL-027 | error | ... signature is invalid | Intel Thunderbolt |
