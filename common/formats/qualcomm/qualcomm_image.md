# Qualcomm image

An ELF file with a boot loader for Qualcomm's processors. One of its segments has the hashes of all others.

- **Code:** `qualcomm_image.h` has the structures with all their fields, `qualcomm_image.cpp` the parser,
  `qualcomm_image_tests.cpp` the tests.
- **Items:** one item for the file. Its children are its headers, its segments and the paddings between them. A segment is
  parsed like any other raw area, so volumes and other ELF files are found in it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `QualcommImage` |  | Qualcomm image, with the name ELF file for one without hashes |
| `ElfHeaders` |  | ELF headers |
| `ElfSegment` |  | ELF segment, with the name Segment 1, or Segments 4 and 5 where two overlap |
| `QualcommHashSegment` |  | Hash segment, with the name Segment 1 |

## Where it is

In partitions of the flash or of a disk, such as `xbl` and `uefi`, and in update packages for them. A loader can be several
of these files, one directly behind the other.

## Example

```
Name                  Type                  Text
Qualcomm image        Qualcomm image
  ELF headers         ELF headers
  Padding             Padding
  Segment 1           Hash segment
  Padding             Padding
  Segment 2           ELF segment
    FFSv2 volume      Volume
```

The info of the image:

```
Class: 64-bit
Machine: B7h (AArch64)
Entry point: 9FC00000h
Segments: 4
Segment 3: no data, 2000h bytes at 9FD00000h
```

And that of a segment:

```
Flags: 00000005h
Load address: 9FC00000h
```

## Layout

An ELF file with 32 or 64 bits. All numbers have their lowest byte first.

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `ELF32_HEADER` (52 bytes) or `ELF64_HEADER` (64 bytes) | class, machine, entry point, place and length of the list of segments |
| from the header | `ELF32_SEGMENT` (32 bytes) or `ELF64_SEGMENT` (56 bytes) for each | flags, place and size in the file, address and size in memory |

- **Kind of a segment:** bits 24 to 26 of its flags. 7 is the segment of the ELF headers themselves, 2 the one with the hashes,
  5 one that holds another ELF file. Everything else is data.
- **Address:** a segment is loaded to its physical address.
- **No data:** a segment can only reserve memory. It has no item, and its place in the file means nothing and can lie behind
  the end.
- **Overlaps:** two segments can share data. They become one item, whose info has a line for each.
- **Order:** the segments don't have to lie in the order of the list.

## How it is found

By the signature of ELF at any offset of a raw area. The file has to be there as a whole, up to the end of its last data.

It also needs a segment with hashes, or a file with one right behind it: the first part of a loader can lack them. All other
ELF files stay paddings. So does one with a segment that starts in its headers, as ordinary programs have it, one with more
than 128 segments, and one whose segments have more than four times the data of the file.

## What is verified

The hash of each segment with data, from the table in the [hash segment](qualcomm_hash_segment.md). The [alignment of a volume](../uefi/uefi_volume.md) in a segment counts from the address it is
loaded to, and not from its place in the file.

## Messages

| Number | Level | Message | Cause |
|--------|-------|---------|-------|
| QCOM-001 | error | Hash of segment ... is invalid | the data of the segment changed |
| QCOM-004 | warning | Segment ... is a second one with hashes, and no hash covers it | real files have one such segment. Only the first one is read |

## What isn't known

- What the other kinds of segments mean, such as 1 and 4.
- What the loaders without volumes hold. Their data stays as it is.
