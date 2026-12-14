# Insyde version table

The version of a BIOS made with Insyde's InsydeH2O, with the product and the time of the build (tag `$BVDT`).

- **Code:** `insyde_version_table.h` has the structures with all their fields, `insyde_version_table.cpp` the parser,
  `insyde_version_table_tests.cpp` the tests.
- **Items:** one item for the table, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `VendorData` | `InsydeVendorData` | Vendor data, Insyde |

## Where it is

Mostly once in an image, between the volumes of the BIOS. It can also lie in an NVRAM volume, in Fujitsu's packed
data, or in the partition of the ME that holds the NVRAM of the BIOS.

## Example

```
Name                     Type          Subtype   Text
Insyde version table     Vendor data   Insyde    F.37
```

Its info:

```
Version: F.37
Product: SharkBay7
Core version: CCB.03.52.31.
Build date: 03.04.2014 16:57:25
ESRT GUID: B5F7DCC1-568C-50F8-A4DD-E39D1F93FDA1
ESRT version: 307h (775)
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

Date and time are binary-coded decimals. A table without a date has zeros there.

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

## Not done yet

The ranges behind `$BME$` and the date behind `$RDATE` aren't shown.

## Not known

Whether the fields with names can come in another order.

## For the image builder

The table is data that nothing else refers to by address. It stays as it is.
