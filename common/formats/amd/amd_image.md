# AMD flash images

The flash of an AMD board holds one ROM, or several of them as banks, each with an embedded firmware structure
that leads to the directories of the PSP and the BIOS. The UEFI volumes lie between the files those directories
list.

- **Code:** `amd_image.h` has the state of a parse, the files the directories list, and the sizes of ROMs and
  flashes and the offsets of physical addresses in them, `amd_image.cpp` the parser of the image, its banks,
  its flash end and the items of its directories, `amd_image_tests.cpp` the tests.
  [The embedded firmware structure](amd_efs.md), [the directories](amd_psp_directory.md) and
  [the files](amd_psp_file.md) are formats of their own.
- **Items:** an `Image` of subtype `AmdImage`, with a bank of the same type for each ROM when there are several
  or one doesn't cover the image. What the directories don't list is parsed as data of any format.

## Where it is

- At the start of an image or a capsule body, when an embedded firmware structure is at one of its offsets.
- In HP's backup of the boot block, which holds the end of an AMD flash: its addresses count from the start of
  the whole ROM, so the size of the part that is missing is taken off them.
- In the brute-force mode, also in the bodies of raw files and sections.

## Finding the ROMs

- For every start a ROM may have, the embedded firmware structure is probed with nothing added to the tree, and
  the start with the fewest entries out of range wins. A start at which the structure lies at its own offset goes
  first, as the pointers alone can't tell an 8 MB bank at 800000h from a 16 MB ROM at 0.
- A ROM is the smallest power of two that holds it, from 64 KB to 32 MB. Physical addresses are masked by it. A
  flash of 64 MB has one structure and flash offsets behind 32 MB; a ROM gets that span only when it leaves fewer
  entries out of range than 32 MB does.
- An image longer than 16 MB and shorter than 32 MB is a 16 MB flash with bytes behind it.
- A ROM that starts inside a volume, its structure inside that volume too, is the contents of a file: the image
  is then parsed as a UEFI image.

## Addresses

The PSP reads a flash offset at 4 GB - min(ROM size, 16 MB) + offset. The addresses in the tree are those of the
x86 side, which the last VTF gives; they map a 32 MB flash to end at 4 GB.

A table that names regions of the flash for the BIOS, such as a [Phoenix flash map](../phoenix/phoenix_flash_map.md),
has three kinds of values, and its references are encoded as AMD physical addresses:

- From FF000000h on, the last 16 MB of the flash, also when it has 32 MB or 64 MB.
- From FD00000000h on, the whole flash from its start.
- A smaller value is an offset in the flash.

## Decisions

- **Items are added by their range:** a file or directory goes into the item that holds its range, so files in
  volumes are added once the volume is parsed, and a file over a padding without children becomes that item.
- **An item that would overlap one already in the tree is skipped** with a message. Real images have genuine
  overlaps, such as NV storage and pad files that directories list as well.
- **A CBFS goes in first** when each part of the PSP's data that lies in it is inside the plain data of one of its files. A
  first pass over the directories finds these parts, and their items then go into those files. In any other case the items
  come first and cut the file system.
- **Nesting:** AMD items stop at 16 levels against malformed tables; real ones are at most 7 deep.

## Messages

The messages of AMD images (AMD-...) and of their directories and files (PSP-...) are listed in
`common/messages.md`.
