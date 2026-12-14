# Lenovo vital product data

A block with the IDs of the BIOS and of the firmware of the embedded controller, in ThinkPads and other machines of
Lenovo.

- **Code:** `lenovo_vpd.h` has the structure with all its fields, `lenovo_vpd.cpp` the parser, `lenovo_vpd_tests.cpp`
  the tests.
- **Items:** one item for the block, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `VendorData` | `LenovoVendorData` | Vendor data, Lenovo |

## Where it is

Mostly in an NVRAM volume, behind its stores. Others are in a raw section or in the EC region of an Intel image.

## Example

```
Name                          Type          Subtype   Text
Lenovo vital product data     Vendor data   Lenovo    N24ET59W
```

Its info:

```
BIOS ID: N24ET59W
Controller firmware ID: N1AHT10W
```

## Layout

| Offset | Field | What |
|--------|-------|------|
| 0 | `Signature`, `Text` | AA55h and `VPD`, a zero and `RESERVE` |
| 0Dh | `BiosId` | 8 characters, filled up with spaces |
| 1Ah | `ControllerFirmwareId` | 8 characters, or two numbers in some blocks |
| 22h | blank bytes | up to `LENOVO_VPD_SIZE` (200h) |

## How it is found

By the signature and the text behind it, at any offset of a raw area. At the end of the data the block can be shorter,
because its rest is blank.

## What is verified

Nothing. The block has no checksum.

## Messages

None.

## Decisions

- **The ID of the BIOS is the text of the item**, because the block is mostly opened to look it up.
- **An ID that isn't text isn't shown**, so two numbers in place of the controller firmware's ID are left out.

## Not done yet

Nothing.

## Not known

What the five bytes between the IDs mean, and the numbers that some blocks have in place of the second ID.

## For the image builder

A new BIOS or controller firmware needs its ID here.
