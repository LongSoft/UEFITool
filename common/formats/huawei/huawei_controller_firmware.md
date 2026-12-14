# Huawei firmware of embedded controllers

The firmware of the embedded controller in Huawei's laptops, and the table in front of it.

- **Code:** `huawei_controller_firmware.h` has the structures, `huawei_controller_firmware.cpp` the parsers,
  `huawei_controller_firmware_tests.cpp` the tests. [Firmware of controllers](../controllers/controller_firmware.md) is about
  what all makers share.
- **Items:** one item for the table and one for each copy of the firmware, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `EmbeddedControllerFirmware` | `HuaweiControllerFirmware` | Embedded controller firmware, Huawei |

## Where it is

In the BIOS region in front of the volumes: the table, then one or two copies of the firmware with blank bytes between them.

## Example

```
Name                           Type                           Subtype
Huawei controller area table   Embedded controller firmware   Huawei
Huawei controller firmware     Embedded controller firmware   Huawei
Padding                        Padding                        Empty (FFh)
Huawei controller firmware     Embedded controller firmware   Huawei
```

The info of the firmware:

```
Kind: Embedded controller
Firmware size: 5F7C4h (391108)
Firmware hash: valid
Header hash: valid
```

## Layout

**The table** is `HUAWEI_AREA_TABLE` (64h bytes), and blank up to `HUAWEI_AREA_SIZE` (1000h). It has the distance between the
starts of the copies and a SHA-256 hash of what stands in front of it.

**The firmware** is `HUAWEI_FIRMWARE_HEADER` (83Ch bytes) and the code. Two fields of the header verify it:

| Field | Covers |
|-------|--------|
| `FirmwareVerification` | everything behind it, so the rest of the header too |
| `HeaderVerification` | the header from `Unknown` on, with the key of the firmware |

Each has an exponent next to its key. With an exponent of 0 the field holds a SHA-256 hash, otherwise an RSASSA-PSS
signature made with a 3072-bit key. Keys, exponents and signatures have the highest byte first.

## How it is found

By the first four bytes of the signatures `area` and `image`, with all eight bytes verified behind that. Firmware must have
a size from `HUAWEI_FIRMWARE_MIN_SIZE` (10000h) to `HUAWEI_FIRMWARE_MAX_SIZE` (100000h).

## What is verified

The hash of the table, and the two hashes or signatures of the firmware, with the keys in its header.

## Messages

CTRL-020 to CTRL-022, listed in `messages.md`.

## Decisions

- **The table is an item next to the firmware**, because a blank area can stand between them.

## Not done yet

Nothing.

## Not known

The other fields of the table and the header, and which key signs the key of the firmware.

## For the image builder

Changed firmware needs new hashes, the one of the header first. Signed firmware needs a key that the controller accepts.
Both copies must stay at the distance the table has.
