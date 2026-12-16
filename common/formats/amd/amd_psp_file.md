# Files of AMD flash images

The files the directories of an AMD flash list: firmware of the PSP and of other processors, keys, settings, and
the BIOS binary, which the PSP may decompress before the x86 side starts.

- **Code:** `amd_psp_file.h` and `amd_psp_file.cpp` have the parsers, `amd_psp_file_tests.cpp` the tests. The
  structures of file headers are with the directories in `amd_psp_directory.h`.
- **Items:** a `PspFile` for each file. A file no directory lists has the subtype `UnlistedPspFile`. The parts a
  file lists are its children.

## Layout

- **Header:** a file can start with a header of 100h bytes with `$PS1` at 10h and its size in the flash at 6Ch.
  That size wins over a larger entry size. A signed file ends with its signature.
- **Parts:** files of types 30h, 44h and 76h hold a table of parts in the signed data of the first one, and the
  entry covers all of them. A file of type 1Ah without a header is S3 data.
- **Compressed BIOS binary** (62h with the compressed flag): a header of 100h bytes with the size of the zlib
  stream at 14h, then the stream. The entry states the size it unpacks to.

## Decisions

- **The decompressed BIOS keeps its place:** the PSP unpacks it to the destination of the entry before the x86
  side starts, so the items in it have fixed addresses, and the last VTF of the image can be among them. The
  entry can also lead to the data of a zlib GUIDed section in a volume.
- **Files inside volumes wait:** they are added into the item that holds their range once the volume is parsed.
- **Files no directory lists** are searched for in what is left between the items of a raw area, so volumes and
  other items come first.

## Messages

Listed with the messages of AMD images (PSP-...) in `common/messages.md`.
