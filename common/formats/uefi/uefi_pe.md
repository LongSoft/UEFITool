# PE32 and TE images

The executables of drivers, applications and the cores of the PEI and DXE phases. A PE32 image is a Windows
executable, PE32 or PE32+; a TE image is a PE32 image whose DOS and PE headers were replaced by one short header,
to save space in PEI modules that run from the flash.

- **Code:** `uefi_pe.h` has the message numbers, `uefi_pe.cpp` the parsers, `uefi_pe_tests.cpp` the tests. The
  structures are EDK2's, in `uefi_pe.h`.
- **Items:** one for an image outside of an image section. An image section has the headers in its own info
  instead.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `ExecutableImage` | `Pe32ExecutableImage` | Executable image, PE32 |
| | `TeExecutableImage` | Executable image, TE |

## Where it is

- In a PE32 section (10h), a PIC section (11h) or a TE section (12h) of a file, and in Phoenix's PE32 section.
- In a raw section or a raw file whose data starts with a PE32 or TE image.
- In a freeform section of AMI's store of option ROMs, when the data there is a PE32 image. The section has the
  headers in its info.
- Outside of a file, as an executable image that another format points to.

## Example

The info of a PE32 section, after the fields of the section:

```
DOS signature: 5A4Dh
PE signature: 00004550h
Machine type: x86-64
Number of sections: 4
Characteristics: 2022h
Optional header signature: 020Bh
Subsystem: 000Bh
Address of entry point: 280h
Base of code: 280h
Image base: 0h
Build path: d:\code\Build\RELEASE_VS2015\X64\MdeModulePkg\Universal\PCD\Dxe\Pcd\DEBUG\PcdDxe.pdb
```

The info of a TE section:

```
Signature: 5A56h
Machine type: x86
Number of sections: 1
Subsystem: 0Bh
Stripped size: 1B0h (432)
Base of code: 1E0h
Address of entry point: 2A0h
Image base: FFF4C8C0h
Adjusted image base: FFF4CA48h
```

## Layout

A PE32 image:

| Offset | Structure | What the parser reads |
|--------|-----------|-----------------------|
| 0 | DOS header, 40h bytes | the signature `MZ` (5A4Dh), and at 3Ch the offset of the PE signature |
| that offset | PE signature, 4 bytes | `PE\0\0` (00004550h) |
| +4 | file header, 14h bytes | the machine, the number of sections, the size of the optional header, the characteristics |
| +18h | optional header | its signature, 10Bh for PE32 and 20Bh for PE32+, which sets its layout; the subsystem, the entry point, the base of code, the image base, and the data directories of certificates, relocations and debug entries |

A TE image begins with its header of 28h bytes: the signature `VZ` (5A56h), the machine, the number of sections,
the subsystem, the number of bytes the header replaced (the stripped size), the entry point, the base of code,
the image base, and the data directories of relocations and debug entries. The addresses in the image still count
from the start of the PE32 image it was made from, so the TE header lies at the image base, plus the stripped
size, minus the size of the TE header: the adjusted image base.

## How it is found

By the type of the section. In the other places a probe reads the headers without messages, and the data is a
PE32 image only when all of them are there.

No field of an image says how many bytes it has in the file. It ends where the last of its headers, its sections
and its certificates ends, and what a raw section or file has behind that is a padding. When the end lies behind
the data, or an image has no sections to tell it, the raw section or file itself is shown as the image.

## What is verified

- The headers lie in the data, each where the one before it points.
- The DOS, PE and TE signatures, and the signature of the optional header.
- The sections and certificates of the image end in the data. Firmware loads no image that lacks a part of them.

## What else is read

- **Build path:** the path of the debug file in the image's debug entries ([build paths](uefi_build_path.md)).
- **SEC core:** an x86 or x86-64 image in the file of the SEC core marks the image as x86 firmware, which starts
  from a volume top file: an image without one gets an error then. The files of a coreboot image don't count.
- **Trusted keys:** the hashes of keys the image accepts for signatures
  ([trusted key hashes](uefi_trusted_key_hash.md)).
- **AMD microcode** kept in the image ([AMD microcode](../amd/amd_microcode.md)).
- **BIOS info and FIT:** an image that holds a BIOS info table, with the FIT next to it, is split at them
  ([BIOS info](../intel/intel_bios_info.md)).

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| PE-001 | error | Section body size is smaller than DOS header size | Less than 40h bytes |
| PE-002 | warning | PE32 image section holds a legacy option ROM | A legacy option ROM (`55 AA`) in a PE32 section, shown with its size and the device it is for |
| PE-003 | error | PE32 image with invalid DOS signature | Other data. A warning in a file of type freeform, where some vendors keep data in a PE32 section |
| PE-004 | error | PE32 image with invalid DOS header | The PE signature it points to isn't in the data |
| PE-005 | error | PE32 image with invalid PE signature | |
| PE-006 | error | PE32 image with invalid PE header | The file header isn't in the data |
| PE-007 | error | PE32 image with invalid PE optional header | The optional header its signature names isn't in the data |
| PE-008 | error | PE32 image with invalid optional PE header signature | Neither PE32 nor PE32+; the rest of the image is still read |
| PE-009 | error | Section body size is smaller than TE header size | Less than 28h bytes |
| PE-010 | error | TE image with invalid TE signature | |
| PE-011 | warning | Image trusts a leaked key for RSA2048/SHA256 signatures (...), anyone can sign sections and capsules it accepts | See [trusted key hashes](uefi_trusted_key_hash.md) |
| PE-012 | error | Image size ... is cut short by ... bytes at the end of the section | Its headers name more data than the section has |

## Decisions

- **Scrambled images:** some vendors hide a PE32 image by erasing its DOS signature, then inverting each byte and
  swapping its nibbles, except for 33h, 55h, AAh and CCh. Any data can be unscrambled, so a section counts as
  scrambled only when the unscrambled DOS header leads to a PE signature. Its info shows the headers unscrambled,
  and the item keeps the bytes as they are.
- **Other data in PE32 sections:** a legacy option ROM is shown as one, with a warning, because a PE32 section
  should hold an executable. MSI keeps pictures and data of its boards in PE32 sections; they are shown as what
  they are, without a message.
- **The file of an image** in a raw section or file is named by the build path, as the file of an image section is.
  The image has no name of its own then.

## Not done yet

- The section headers and the data directories other than relocations and debug entries aren't shown.
- The image's own checksum and size fields aren't verified.

## Not known

Nothing.

## For the image builder

- **PE32 images:** the image base, and whether relocations are there, stripped or missing, are records of the
  item that has the headers in its info: the section, or the image in a raw section or file.
- **TE images:** the image base and the adjusted image base are a record of that item, and the relocations another.
  A relocation directory with an address and no size means that the image has none to apply and runs anywhere. One
  without an address means that they were stripped, so the image runs only where it was linked.
- An image in a PE32 or TE section that runs from the flash at the address it was linked for is pinned there, once
  the second pass knows where the image lies.
- A scrambled image gets no records: its relocations don't apply to the bytes it has.
- **An image in a raw section or file** takes no change of its own: the data of the section or file is replaced.
