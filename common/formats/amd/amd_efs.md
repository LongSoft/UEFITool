# Embedded firmware structure of AMD flash images

The embedded firmware structure (EFS, also called the firmware entry table) is where the PSP starts: it points to
the PSP and BIOS directories of each processor family the flash serves, and to firmware of the chipset.

- **Code:** `amd_efs.h` has the structure, `amd_efs.cpp` the parser and the offsets the structure may lie at,
  `amd_efs_tests.cpp` the tests.
- **Items:** a `DirectoryTable` of subtype `FirmwareEntryTable`. A copy in a backup file gets an `Image` of its
  own around it.

## Where it is

- At one of the offsets 20000h, FA0000h, F20000h, E20000h, C20000h, 820000h and 120000h of a ROM. 1000h counts
  only at the start of a 16 MB page, where it holds an early structure, parsed after the main one.
- Most builders leave four bytes of 00h or FFh in front of its signature `AA55AA55`. One with other data there is
  taken too, at an offset the PSP looks at, when a directory it points to has a valid checksum.

## Decisions

- **A quick check comes first:** before a candidate is probed, the PSP directory pointers are read in place and
  one must lead to a directory's cookie. Without it, data of the signature repeated made the search quadratic.
- **Pointers of 0, FFFFFFFFh and 00FFFFFFh are unused.** The backup PSP directory pointer can lead to the ISH table
  of slot A, which is taken only with a valid checksum.
- **It ends where xHCI firmware begins.** In some images this firmware lies right behind the first 20h bytes of the
  structure, so the later pointers and the generation aren't there. The bytes AA 55 at 20h tell this, as a pointer
  never ends in them: directories are aligned to 10h bytes.
- **A backup file without its BIOS directories is no error.** The pointers in the copy are AMD's own, the same in all
  images, and those for the BIOS lead out of the file.
- **At most 256 structures of an image are taken,** as each is probed at several starts of a ROM.
- **The entry table and its first-level directories are recovery paths:** the PSP finds them at fixed places.

## Messages

Listed with the messages of AMD images in `common/messages.md`.
