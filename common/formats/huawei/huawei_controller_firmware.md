# Huawei and Lenovo firmware of embedded controllers

The firmware of the embedded controller in laptops of Huawei and some of Lenovo, and what stands in front of it.

- **Code:** `huawei_controller_firmware.h` has the structures, `huawei_controller_firmware.cpp` the parsers,
  `huawei_controller_firmware_tests.cpp` the tests. [Firmware of controllers](../controllers/controller_firmware.md) is about
  what all vendors share.
- **Items:** one item for the table and one for each copy of the firmware, without children. Newer firmware has an item for
  the package around them, and the table, the firmware and the blank bytes behind it are its children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `EmbeddedControllerFirmware` | `HuaweiControllerFirmware` | Embedded controller firmware, Huawei/Lenovo |

## Where it is

In the BIOS region in front of the volumes: the table, then one or two copies of the firmware with blank bytes between them.
A package is at the start of the region.

## Example

```
Name                                   Type                           Subtype
Huawei/Lenovo controller area table    Embedded controller firmware   Huawei/Lenovo
Huawei/Lenovo controller firmware      Embedded controller firmware   Huawei/Lenovo
Padding                                Padding                        Empty (FFh)
Huawei/Lenovo controller firmware      Embedded controller firmware   Huawei/Lenovo
```

A package:

```
Name                                   Type                           Subtype
Huawei/Lenovo controller package       Embedded controller firmware   Huawei/Lenovo
  Huawei/Lenovo controller area table  Embedded controller firmware   Huawei/Lenovo
  Huawei/Lenovo controller firmware    Embedded controller firmware   Huawei/Lenovo
  Padding                              Padding                        Empty (FFh)
```

The info of the firmware:

```
Kind: Embedded controller
Firmware size: 5F7C4h (391108)
Firmware hash: valid
Header hash: valid
```

## Layout

**The package** begins with `HUAWEI_PACKAGE_HEADER` (2Ch bytes). It has the addresses and sizes of the table, of the firmware
with the room behind it, and of a second part that isn't in the package. An address is an offset in the flash chip, where the
BIOS region can begin at 1000000h. Its two checksums are CRC-32 with the highest bit first (polynomial 04C11DB7h, FFFFFFFFh
at the start, nothing inverted at the end): one covers the rest of the header, the other one the table, the firmware and the
room.

**The table** is `HUAWEI_AREA_TABLE` (64h bytes), and blank up to `HUAWEI_AREA_SIZE` (1000h). It has the distance between the
starts of the copies and a SHA-256 hash of what stands in front of it. The one in a package is `HUAWEI_SHORT_AREA_TABLE` (50h
bytes), and the firmware follows it at once.

**The firmware** is `HUAWEI_FIRMWARE_HEADER` (83Ch bytes) and the code. Two fields of the header verify it:

| Field | Covers |
|-------|--------|
| `FirmwareVerification` | everything behind it, so the rest of the header too |
| `HeaderVerification` | the header from `Unknown` on, with the key of the firmware |

Each has an exponent next to its key. With an exponent of 0 the field holds a SHA-256 hash, otherwise an RSASSA-PSS
signature made with a key of 3072 or 4096 bits. Keys, exponents and signatures have the highest byte first. A key ends in
front of its exponent, so a short one has zeros in front of it.

## How it is found

By the first four bytes of the signatures `pkhed`, `area` and `image`, with all eight bytes verified behind that. Firmware must
have a size from `HUAWEI_FIRMWARE_MIN_SIZE` (10000h) to `HUAWEI_FIRMWARE_MAX_SIZE` (100000h). A package needs a table of the
size known here with the firmware right behind it. A table is a short one when the hash at the place it has there is right.

## What is verified

The checksums of the package, the hash of the table, and the two hashes or signatures of the firmware, with the keys in its
header.

## Messages

CTRL-020 to CTRL-022, CTRL-025 and CTRL-026, listed in `messages.md`.

## Decisions

- **The table is an item next to the firmware**, because a blank area can stand between them.

## Not done yet

Nothing.

## Not known

- The other fields of the table and the headers, and which key signs the key of the firmware.
- The second part that a package leads to. It begins with the bytes E1h and 00h and `cryp2`, and seems to be encrypted from
  28h on.

## For the image builder

Changed firmware needs new hashes, the one of the header first, and then the checksums of its package. Signed firmware needs a
key that the controller accepts.
Both copies must stay at the distance the table has.
