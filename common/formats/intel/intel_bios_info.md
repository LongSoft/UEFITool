# BIOS info table

A list of the parts of the flash, which a module of the BIOS holds for the rest of the BIOS (tag `$BIOSIF$`). It
says which volumes are the initial boot block (IBB) that the startup ACM verifies, which ones the IBB verifies
after it, and where the microcode and the manifests of Boot Guard are.

- **Code:** `intel_bios_info.h` has the structures with all their fields, `intel_bios_info.cpp` the parser,
  `intel_bios_info_tests.cpp` the tests. `splitExecutableAtBiosInfo` in `rawarea.cpp` makes place for the table
  in an executable.
- **Items:** a table with an item for each entry.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `BiosInfoTable` | none | BIOS info table |
| `BiosInfoEntry` | `IbbBiosInfoEntry` | BIOS info entry, IBB |
| | `PostIbbBiosInfoEntry` | BIOS info entry, Post-IBB |
| | `NotInFitBiosInfoEntry` | BIOS info entry, Not in FIT |
| | `MicrocodeBiosInfoEntry` | BIOS info entry, Microcode |
| | `AcmBiosInfoEntry` | BIOS info entry, ACM |
| | `ManifestBiosInfoEntry` | BIOS info entry, Boot Guard manifest |
| | `PolicyBiosInfoEntry` | BIOS info entry, Policy |
| | `UnusedBiosInfoEntry` | BIOS info entry, Unused |
| | `UnknownBiosInfoEntry` | BIOS info entry, Unknown |

## Where it is

In the data of a PE32 or TE image, mostly of a PEI module of its own in an uncompressed volume. A backup of that
volume has the module and the table too, mostly with the same entries.

## Example

```
Name                          Type              Subtype
PE32 image section            Section           PE32 image
    Padding                   Padding           Non-empty
    BIOSIF table              BIOS info table
        Microcode             BIOS info entry   Microcode
        BIOS Startup Module   BIOS info entry   IBB
        BIOS Startup Module   BIOS info entry   Post-IBB
        BIOS Startup Module   BIOS info entry   Not in FIT
        Empty                 BIOS info entry   Unused
    Padding                   Padding           Non-empty
```

The info of the second entry:

```
Type: 07h (BIOS Startup Module)
Attributes: 00h (none)
Version: 0100h
Size: 33000h (208896)
Address: 00000000FFFCD000h
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `BIOS_INFO_HEADER` (10h bytes) | `BIOS_INFO_SIGNATURE`, number of entries, a reserved field with 0 |
| 10h | `BIOS_INFO_ENTRY` (10h bytes) for each entry | type, attributes, version, size, address |

The types are those of the FIT (see [FIT](intel_fit.md)), but the size is in bytes for all of them. The parts of
the BIOS itself all have type 7, and the attributes tell them apart:

| Bit | Name | What |
|-----|------|------|
| 01h | `BIOS_INFO_NOT_IN_FIT` | a part that gets no entry in the FIT |
| 10h | `BIOS_INFO_POST_IBB` | a part that the IBB verifies |
| 10h | `BIOS_INFO_MICROCODE_WHOLE_REGION` | for type 1: all microcode updates together, not a single one |
| 20h | `BIOS_INFO_NON_IBB` | a part that doesn't belong to the IBB, such as an ACM |

Without any of these bits, a part of type 7 belongs to the IBB. An entry with zeros only is unused, and its info
says "Type: 00h (unused)". One without an address is a part that this BIOS doesn't have.

## How it is found

By the signature in the body of a PE32 or TE image. Code that searches for the table has the same signature, so the
reserved field has to be 0, and 1 to `BIOS_INFO_MAX_ENTRIES` entries have to fit into the image.

The file isn't looked at, because the modules with a table have several GUIDs.

## What is verified

Nothing. The table has no checksum.

## Messages

None.

## Decisions

- **Split only here:** no other parser looks for data in the code of an executable. This one does, because the
  signature together with the layout leaves no doubt. The parts of the executable around the table are paddings.
- **The FIT next to it:** in some images the FIT lies in the same executable. It becomes an item there too, whether
  or not the FIT pointer leads to it.
- **No message for an address outside of the image:** a file with a part of the flash is enough for that.
- **UEFIFind keeps the executable whole** in its default mode, so that a search finds all of its bytes in one item.

## Not done yet

The sizes of the entries aren't compared with the items that the addresses lead to.

## Not known

Nothing.

## For the image builder

- The address of every entry is a reference (`REFERENCE_RECORD`), so a part that moves changes its entry.
- The size of an entry changes with its part too.
- The table lies inside of an executable, so a changed entry changes the hashes over the volume of that module.
