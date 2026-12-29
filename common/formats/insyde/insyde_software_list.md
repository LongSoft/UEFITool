# Insyde software list

A list of the software the firmware is made of, with a header of Insyde (tags `H2O_` and `SBOM`) around a list in the
open uSWID format.

- **Code:** `insyde_software_list.h` has the structures with all their fields, `insyde_software_list.cpp` the parser,
  `insyde_software_list_tests.cpp` the tests.
- **Items:** one item for the list. What was unpacked is a padding below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `InsydeSoftwareList` |  | Insyde software list |

## Where it is

Once in an image, between the volumes of the BIOS.

## Example

```
Name                   Type                   Subtype     Text
Insyde software list   Insyde software list               1.13.1
    Padding            Padding                Non-empty
```

Its info:

```
Vendor: Insyde
Product: Dell
Version: 1.13.1
GUID: EB68DBAE-3AEF-5077-92AE-9016D1F0C856
uSWID version: 3
Compression algorithm: LZMA
```

The sizes of the dictionary and of the unpacked list follow, if it can be unpacked.

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `INSYDE_SOFTWARE_LIST_HEADER` (1Ch bytes) | two signatures, the size of all headers, version, a GUID |
| 1Ch | three texts | vendor, product and version, each with its size in front and a zero at its end |
| behind them | `USWID_HEADER` (19h bytes) | signature, version, sizes, whether and how the data are compressed |
| `HeaderSize` | data | CBOR records, compressed with LZMA in known images |

## How it is found

By `INSYDE_SOFTWARE_LIST_SIGNATURE` at any offset of a raw area. The second signature, the version, the three texts and
the uSWID header have to fit together, and the headers have to end where `HeaderSize` says.

## What is verified

Nothing. There is no checksum.

## Messages

| Number | Meaning |
|--------|---------|
| INS-002 | The data say they are compressed with LZMA, but can't be unpacked |

The numbers are listed in `../../messages.md`, as Insyde's smaller formats share their letters.

## Decisions

- **The version is the text of the item.** It is the version of the BIOS.
- **The unpacked data are searched like any other data**, and become a padding if nothing in them is known.

## Not done yet

- The CBOR records aren't parsed, so the parts of the software aren't listed.
- Data with another compression stay as they are. No known image has any.

## Not known

Nothing.

## For the image builder

A changed list needs its sizes and its compression done again. Nothing in the image refers to it by address.
