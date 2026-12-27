# Directories of AMD flash images

The PSP finds its firmware, and the BIOS its parts, through directories: tables of entries, each with a type and
the place and size of a file or a value.

- **Code:** `amd_psp_directory.h` has the structures of all directories,
  `amd_psp_directory.cpp` the parsers and the names of entry types, `amd_psp_directory_tests.cpp` the tests.
- **Items:** a `DirectoryTable` for each directory, of subtype `PSPDirectory`, `BIOSDirectory`,
  `ComboDirectory` or `ISHDirectory`, with a `DirectoryTableEntry` for each entry, and the region a directory
  states as a `DirectoryRegion`.

## Layout

- **PSP directory** (`$PSP`, level 2 `$PL2`): entries of 16 bytes: type, subprogram, flags, size, location.
  Entry 40h leads to the level 2 directory, 48h and 4Ah to the A and B recovery slots, 49h to the BIOS
  directory, 46h to a backup of the embedded firmware structure. The fuse chain (0Bh) is a value.
- **BIOS directory** (`$BHD`, level 2 `$BL2`): entries of 24 bytes: type, region type, flags (bit 3 compressed),
  size, source, destination. Entry 70h leads to the level 2 directory, 62h is the BIOS binary.
- **Combo directories** (`2PSP`, `2BHD`): a header of 20h bytes, then entries of 16 bytes that choose a
  directory by the processor's ID.
- **ISH table:** 20h bytes without a signature. The level 2 PSP directory's address is at 10h, and a Fletcher-32
  checksum covers 04h to 1Fh. Some images have it without the checksum, so all fields are four bytes earlier, and
  leave what follows the address as FFh. The boot priority of slot A is 2 there, and that of slot B 1.
- **Header:** 16 bytes, in version 1 headers too; bits 23:20 of the additional info don't give its size. The
  region is DirSize << 12. The checksum is Fletcher-32 over the table from offset 8.
- **Value entries:** an entry of size FFFFFFFFh holds a value, not a file.
- **In a file of a volume:** the raw section of the file 83E1F409-21A3-491D-A415-B163A153776D holds a PSP directory
  of its own with entries C0h to C4h. Their files follow in the same section, and their locations count from its
  start. What they are for isn't known.

## Address modes

The mode of a directory is in bits 29-30 of its additional info, or 24-25 in version 1 headers. An entry's
location has its mode in bits 62-63.

| Mode | Meaning | Offset |
|------|---------|--------|
| 0 | Physical address | masked to the ROM size; in a ROM over 16 MB, see below |
| 1 | Flash offset | the address |
| 2 | Relative to the directory | directory offset + address |
| 3 | Relative to the slot | slot base + address |

- The entry's own mode counts when the directory's is 2 or 3, otherwise the directory's. A flash offset of
  FF000000h or more is a physical address, as no flash is 4 GB.
- In a 32 MB ROM, a physical address below 4 GB and above FF000000h lies in the 16 MB half that holds its
  directory; one past 4 GB but in the flash leads to the upper half.
- The slot base of a PSP directory is its own offset; a BIOS directory reached through PSP entry 49h uses that
  PSP directory's offset.

## Decisions

- **Two numberings:** PSP and BIOS directories number their entry types apart, so the same number names
  different files. Types 4Bh, 6Eh and 70h of the PSP stay unnamed: 4Bh is reserved, 6Eh means different
  things on different processors, and the use of 70h isn't clear.
- **The oldest headers,** with bit 31 set and address mode 0, give no region size: their other fields aren't
  those of version 1.
- **A BIOS binary with the reset image flag ends in a jump.** If it doesn't, the directory's address is wrong,
  and the entry says so.
- **A BIOS binary can lie in front of the bank.** Its address in mode 1 counts from the start of the flash then,
  while those of all other entries count from the start of the bank. A bank begins at a multiple of 16 MB in the
  flash. So if the bank has no jump at the end of the binary, but the flash in front of it has, the binary is taken
  from there. It gets no item of its own among the files of the PSP: the volumes in it are items in front of the
  bank.
- **PSP entry 49h can be a file.** On Hygon processors it names a packed file, which begins with zeros where a
  directory has its cookie. So whatever isn't a directory there is a file of an unknown name, unless the place is
  empty.
- **An override block** (BIOS entry 61h) without a location is made in the memory while the machine starts, so it
  is no file, even if the entry states a size.
- **Backup directories** keep entries nobody updates, so an entry can lead into other firmware by now.
- **An ISH table with an invalid checksum** is taken only when a directory's cookie is at its level 2 address. If
  the address is where a table without a checksum has it, it is such a table and nothing is wrong with it.
- **A table has at most `AMD_MAX_DIRECTORY_ENTRIES` (1024) entries.** One with more is damaged, and is no item, as each
  entry can name a whole file.

## Messages

Listed with the messages of AMD images (PSP-...) in `common/messages.md`.
