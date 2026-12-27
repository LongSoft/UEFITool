# SMBIOS table

The structures that describe the machine to the OS: its BIOS, the system, the board, the chassis, the processor, the
memory and more. Each structure has a type, a formatted area of fields and a list of strings. The firmware builds the
table it gives the OS from them.

- **Code:** `smbios_table.h` has the structure and the types, `smbios_table.cpp` the parser and the names of types and
  fields, `smbios_table_tests.cpp` the tests. The DMI stores, which change single fields, name their records by
  `smbiosFieldName`.
- **Items:** an item for the table, with an item for each structure below it. A padding holds the free space behind the
  table.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `SmbiosTable` |  | SMBIOS table |
| `SmbiosStructure` |  | SMBIOS structure |

## Where it is

In a Freeform section of the subtype AB56DC60-0057-11DA-A8DB-000102EEE626 in AMI's file
DAF4BF89-CE71-4917-B522-C89D32FBC59F, which can be inside a compressed or GUID-defined section. The table starts the
section, and free space follows it.

## Example

```
Name                          Type               Subtype
AB56DC60-0057-11DA-A8DB-...   Section            Freeform subtype GUID
    SMBIOS table              SMBIOS table
        BIOS information      SMBIOS structure
        System information    SMBIOS structure
        ...
        End of table          SMBIOS structure
    Padding                   Padding            Empty (FFh)
```

The info of a structure:

```
Type: 1
Formatted size: 1Bh (27)
Strings: 6
String 1: To be filled by O.E.M.
...
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `SMBIOS_STRUCTURE_HEADER` (4 bytes) and the rest of the formatted area, for each structure | the type, the size of the formatted area and the handle |
| behind the formatted area | the strings | each with a zero at its end, then one more zero; two zeros if there are none |

The structure of type 127 ends the table.

## How it is found

By the subtype GUID of the section. The structures have to follow each other from the start of the section, each with a
formatted area of at least its header and strings that end in the data, up to the structure that ends the table.

## What is verified

Nothing. The table has no checksum.

## Messages

None.

## Decisions

- **The info shows the type, the sizes and the strings of a structure**, each string as text, or as bytes if it
  has characters that can't be printed. The strings can be the data of one machine, such as its serial numbers.
  The fields of the formatted area aren't decoded, which would make long infos.
- **The name of a structure is the name of its type**, as the SMBIOS specification has it. Types 128 and above are
  OEM structures, and types the specification doesn't define are SMBIOS structures.

## Not done yet

The fields of the structures aren't shown.

## Not known

Nothing.

## For the image builder

The table and the padding behind it move with their section: the firmware finds them by the GUIDs of the file and the
section, not by an address. A table of another size moves the padding behind it. A single structure keeps its size.
