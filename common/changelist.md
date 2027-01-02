# Lists of changes

A list of changes is a text file that says what to change in an image, one change per line. The patch files of older
versions are such lists too. UEFIBuild takes a list, or the words of a single line of one:

```
UEFIBuild image.bin changes.txt -o new.bin
UEFIBuild image.bin remove 8C783970-F02A-4A4D-AF09-8797A51EEC8D 2/3 -o new.bin
```

UEFITool adds the changes of a list to those of the opened image with "Load list of changes..." in its File menu, and
writes them all into one with "Save list of changes...".

```
# A comment
replace 4A538818-5AE0-4EB2-B2EB-488B23657022 cpu.ffs
replace 4A538818-5AE0-4EB2-B2EB-488B23657022 10 body cpu.efi
insert into volume 5C60F367-A505-419A-859E-2A4FF6CA6FE5 driver.ffs
remove 8C783970-F02A-4A4D-AF09-8797A51EEC8D 2/3
F7731B4C-58A2-4DF4-8980-5645D39ECE58 10 P:75080FBAE8:EB080FBAE8
```

Programs that make lists can write them in the [UEFITool Exchange Format](utef/utef.md) instead, whose lines mean the
same. A list that begins with `{` is read as one.

## Lines

| Line | What it does |
|---|---|
| `replace` item file | Replaces all of the item, with its header |
| `replace` item `body` file | Replaces only what is behind the header |
| `insert before` item file, `insert after` item file | Puts a new file or section next to the item, where it stays when files get another order for lack of room, or a microcode update of Intel next to another one |
| `insert into` item file | Puts a new file into a volume, or a new section behind the last one of a file or section |
| `remove` item | Removes a file, a section or a microcode update of Intel |
| `keep` item | Keeps the item in its place, whatever moves around it |
| `image` SHA-256 | Says which image the list is for. It changes no other one |
| GUID type patches | Changes bytes of a section |

- Words are separated by spaces or tabs. A line that begins with `#`, or is empty, is skipped.
- The name of the file is the rest of the line, with spaces in it. In quotes, it can also begin or end with one, or
  begin with a word that would mean something else, such as `"all of it.ffs"`. It is relative to the folder of the
  list, and that of a single change to the working directory.
- A list can name every file that its user can read, in other folders and behind links too, so look at the names in a
  list from somebody else before you use it. A list in the exchange format can only name files below its own folder.
- A new file or section has to be a whole one with its header, as it is when it is extracted from an image. Other
  data, such as an `.efi` file, goes into the body of a section: `replace` item `10 body cpu.efi`.
- The text is UTF-8. A line feed ends a line, and a carriage return in front of it isn't part of the line.
- Anything that doesn't fit is a problem of its line, and a list with a problem changes nothing.

## Saved lists

A saved list names the files its changes were made from. New data that no such file holds any more, such as that of
a patched section or of a file that was changed since, goes into a file of its own beside the list. For
`changes.txt` these are `changes.txt.1.bin`, `changes.txt.2.bin` and so on. They are parts of the list, so they
have to be kept, and moved, together with it. A file that is there already stays as it is: with the same data it is
used, and otherwise the next number is taken.

## Items

| Item | What it is |
|---|---|
| GUID, or GUID `file` | A file |
| GUID type | A section of that file, by its type in two hex digits |
| `volume` GUID | A volume, by the GUID of its extended header |
| `region` name | A region of an Intel image, such as `BIOS` or `ME` |
| `microcode` CPU ID | A microcode update, by the CPU ID in hex digits |
| `at` address | The item at an offset of the image, in hex digits |
| `item` path | The item at a path of rows in the tree, such as `0.2.5` |

- Several items can fit. Then the line has to say which one it means: `2/3` is the second one of three, in the order
  of the tree, and `all` is every one of them. With another number of items than the line says, nothing is changed.
  A line with patches is the exception: without `2/3` or `all` it changes every section that fits.
- The items of all lines are looked for in the image as it was before the first change, so no line moves the place or
  the path that a later one names.
- `at` finds each item that begins at the offset. An item and the first one in it can begin at the same one.
- GUID `18` also finds a freeform section with that GUID of its own, in any file.
- `at` and `item` name a place, which holds something else in another image. So they need an `image` line,
  which a single change doesn't.
- Types of sections: `10` is a PE32 image, `11` a PIC image, `12` a TE image, `13` a DXE dependency, `14` a version,
  `15` a name, `16` a 16-bit image, `18` a freeform section with a GUID, `19` raw data, `1B` a PEI dependency and `1C`
  an MM dependency.

## Patches

A line that begins with the GUID of a file changes bytes in the sections of a type, in each file with that GUID. Any
number of patches can follow.

| Patch | What it does |
|---|---|
| `P:`find`:`write | Looks for bytes and writes others over them, at every place |
| `O:`offset`:`write | Writes bytes at an offset in hex digits, from the first byte behind the section's header on |

- Bytes are in hex digits, two for each. A `.` stands for a digit that can be any one when it is looked for, and that
  stays as it is when it is written.
- Patches overwrite, so the size of the section stays as it is. More bytes can be written than were looked for, but
  not past the end of the data.
- The patches of a section are applied in the order of the list, and each one sees what those before it wrote.
  One that looks for bytes finds all places first, also those that overlap, and then writes them from the first to
  the last.
- A section that the image doesn't have, and bytes that are nowhere in it, are told in a note. They are no problem,
  as such a list can be for several images. With `2/3` or `all` in the line, the sections have to be there.
- The checksum of an ACPI or Video BIOS table in the section follows, if it was right before. Older lists that
  patch the checksum too go on working. The same holds after a `replace` of the section's `body`, if it has a table
  of the same kind at the same place. A checksum of an ACPI table that the change sets to 0 stays 0, as firmware
  fills it in.
- As in older versions, a line without a patch is skipped, and so is a patch that begins with something else. The
  others of its line are applied.
