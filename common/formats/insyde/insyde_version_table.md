# Insyde version table

The version of a BIOS made with Insyde's InsydeH2O, with the product and the time of the build (tag `$BVDT`).

- **Code:** `insyde_version_table.h` has the structures with all their fields, `insyde_version_table.cpp` the parser,
  `insyde_version_table_tests.cpp` the tests.
- **Items:** one item for the table, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `InsydeVersionTable` |  | Insyde version table |

## Where it is

Mostly once in an image, between the volumes of the BIOS. It can also lie in an NVRAM volume, in Fujitsu's packed
data, or in the partition of the ME that holds the NVRAM of the BIOS.

## Example

```
Name                   Type                   Text
Insyde version table   Insyde version table   F.37
```

Its info:

```
Version: F.37
Product: SharkBay7
Core version: CCB.03.52.31.
Build date: 2014-04-03 16:57:25
Release date: 2014-04-04
ESRT GUID: B5F7DCC1-568C-50F8-A4DD-E39D1F93FDA1
ESRT version: 307h (775)
Table area: 002C7ED0h-002C80CFh
Microcode area: 002A2000h-002C1FFFh
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `INSYDE_VERSION_TABLE` (60h bytes) | signature, date and time of the build, version, product, core version |
| 60h | blank space | only in newer tables, like all that follows |
| 12Fh | fields that begin with `$BME$` | ranges of the flash |
| 14Fh | `$_MSC_VER=` and 2 bytes | the version of the compiler |
| 15Bh | a name of the product, or fields with names | `$RDATE`, `$ESRT` with `INSYDE_VERSION_TABLE_ESRT_FIELD` |
| end | 4 bytes and `$ENDOFBVDT` | the size of the whole table stands in front of the name |

Every field has a `$` in front of it. In a few tables the product's name is one character longer and takes the place
of the last `$`. They have no core version.

The date and time of the build are binary-coded decimals. A table without a date has zeros there.

`$BME$` is followed by two areas of the flash, each a start and a size (`INSYDE_VERSION_TABLE_RANGES_FIELD`), with
a `$` between them, and then a byte of 00h or 01h. The starts count from the start of the BIOS: the BIOS region in
an image with a descriptor, else the image. The first area is where the table itself lies, 200h or 1000h bytes from
its start. The second is the area of the processor's microcode updates in images for Intel processors. It is blank
space in those for AMD processors, and has no size in many newer images.

`$RDATE` is followed by the date of the release, year, month and day, 3 bytes. Most tables keep it in BCD. Older
ones keep it as binary numbers, so a date that isn't BCD is read as binary. All binary dates up to 2015 are told
that way, as their year bytes, up to 0Fh, aren't BCD. A later one is only told when one of its bytes isn't.

## How it is found

By the first bytes of the signature at any offset of a raw area. The rest of the signature and the first four
separators have to be there, since code that looks for the table holds the signature too.

The size is taken from the last field. Without it, the table ends behind the version of the compiler and the name that
can follow it, or else behind the fixed fields. Blank bytes up to the next multiple of
`INSYDE_VERSION_TABLE_ALIGNMENT` (10h) belong to the table.

## What is verified

Nothing. The table has no checksum.

## Messages

None.

## Decisions

- **The version is the text of the item**, because it is what people look for.
- **A date that isn't one isn't shown.**
- **An area without a size is "none"**, whatever its start says.
- **The areas aren't references.** The BIOS they count from is the BIOS region or the image in most images, but
  where the BIOS lies elsewhere, as in images of an IFWI layout or in capsules, the start of their count isn't
  known.

## Not done yet

Nothing.

## Not known

- Whether the fields with names can come in another order.
- What the byte behind the areas of `$BME$` means.

## For the image builder

The table is data that nothing else refers to by address. It stays as it is.
