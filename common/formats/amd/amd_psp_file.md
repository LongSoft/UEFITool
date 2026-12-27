# Files of AMD flash images

The files the directories of an AMD flash list: firmware of the PSP and of other processors, keys, settings, and
the BIOS binary, which the PSP may decompress before the x86 side starts.

- **Code:** `amd_psp_file.h` has the structures of file headers, parts and the compressed BIOS,
  `amd_psp_file.cpp` the parsers, `amd_psp_file_tests.cpp` the tests.
- **Items:** a `PspFile` for each file. A file no directory lists has the subtype `UnlistedPspFile`. The parts a
  file lists are its children.

## Layout

- **Header:** a file can start with a header of 100h bytes with `$PS1` at 10h and its size in the flash at 6Ch.
  That size wins over a larger entry size. A signed file ends with its signature.
- **Parts:** files of types 30h, 44h and 76h hold a table of parts in the signed data of the first one, and the
  entry covers all of them. A file of type 1Ah without a header is S3 data.
- **Configuration blocks:** files of types 60h and 68h hold an [APCB](amd_apcb.md).
- **Compressed BIOS binary** (62h with the compressed flag): a header of 100h bytes with the size of the zlib
  stream at 14h, then the stream. The entry states the size it unpacks to.

## Decisions

- **The decompressed BIOS keeps its place:** the PSP unpacks it to the destination of the entry before the x86
  side starts, so the items in it have fixed addresses, and the last VTF of the image can be among them. The
  entry can also lead to the data of a zlib GUIDed section in a volume.
- **Files inside volumes wait:** they are added into the item that holds their range once the volume is parsed.
  Data in a section that has just the place and size of such a file is no unknown data, so SEC-001 isn't given for
  it.
- **The start of a volume** is a file of the directory too, often the BIOS NV storage: its entry covers the header
  of the volume and the variable store, but not the rest. The volume shows both, so it gets a line about the entry,
  and the entry one about the volume.
- **The BIOS NV storage** (6Dh) can be several entries that divide an NVRAM volume by ranges that don't follow its
  stores, or an entry that begins with the data in front of the volume and ends in it. One that fits between the
  items is an item. Any other is noted on the volume in the same way, not an overlap (PSP-006). An entry of this
  type that shares no byte with an NVRAM volume keeps the message, and so does any other type.
- **Parts of the BIOS that begin inside a volume:** the BIOS RTM firmware (06h of a PSP directory), the data for
  waking from S3 (1Ah there) and the BIOS binary (62h of a BIOS directory) can start between the items of a volume,
  and end behind it. This is how some vendors lay out their images, so it is noted on the volume and on the entry
  too. One that begins in front of the volume keeps the message.
- **Files no directory lists** are searched for in what is left between the items of a raw area, so volumes and
  other items come first.

## Changes

- **The compressed BIOS binary** is the only file here whose data the builder packs again. Its header states the
  size of the stream, so nothing fills it up, and the size follows.
- **The unpacked data** keeps its size: the entry states it, and the data has to end where the processor starts. A
  change in a volume keeps it, and a whole new binary with more or less data is refused.
- **In a section** of a file in a volume, the section and the file get the new size too. The binary keeps its
  place, as entries lead there.
- **Between other files,** also those in its section, it takes the bytes it needs from the empty padding right
  behind it, and leaves the ones it doesn't need there. Nothing else moves. The room ends at the first byte that
  something points at, and a padding with any other data gives none. When the bytes don't suffice, the change is
  refused with how many are missing.
- **An entry of size 0** leads to no bytes, so it doesn't end the room.
- **What doesn't follow:** a signature of the BIOS, which covers the unpacked data. It breaks with any change in
  them, and the builder asks about that.

## Messages

Listed with the messages of AMD images (PSP-...) in `common/messages.md`.
