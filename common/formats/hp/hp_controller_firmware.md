# HP firmware of embedded controllers and Super I/O chips

The firmware of the embedded controller in HP's business laptops and of the Super I/O in its desktops. The controller starts
first and verifies the BIOS, so its key also signs [HP's range tables](hp_range_table.md).

- **Code:** `hp_controller_firmware.h` has the structures, `hp_controller_firmware.cpp` the parsers,
  `hp_controller_firmware_tests.cpp` the tests. [Firmware of controllers](../controllers/controller_firmware.md) is about what
  all makers share.
- **Items:** the loader, the signed block, and the parts with an item for each. Firmware of other controllers in a part is
  an item in it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `EmbeddedControllerFirmware` | `HpControllerFirmware` | Embedded controller firmware, HP |
| `SuperIoFirmware` | `HpControllerFirmware` | Super I/O firmware, HP |
| `ControllerFirmware` | `HpControllerFirmware` | Controller firmware, HP |
| `ControllerFirmware` | `ControllerFirmwareLoader` | Controller firmware, Loader |
| `ControllerFirmware` | `ControllerFirmwareParts` | Controller firmware, Parts |
| `ControllerFirmware` | `ControllerFirmwarePart` | Controller firmware, Part |

## Where it is

In the BIOS region, the EC region or an AMD image, mostly behind blank bytes. The loader stands directly in front of its
signed block. The parts follow the block, or lie in its code area.

## Example

```
Name                     Type                           Subtype   Text
HP controller loader     Controller firmware            Loader    HP EpSC 24 L1 FW v14.00.00.00
HP controller firmware   Embedded controller firmware   HP        07.52.00
HP controller parts      Controller firmware            Parts
  DICT                   Controller firmware            Part
  TDPT                   Controller firmware            Part
```

The info of a signed block:

```
Type: 01F1BBCCh
Kind: Super I/O
Version: 9.8.26 (00090826h)
Operating system: ThreadX
Load address: 100A8000h
Entry point: 100A8100h
Code size: 57CD0h (359632)
Signature: valid
```

## Layout

**Signed block:** the type at offset 4 tells where everything stands. `hpControllerLayouts` has the offsets:

| Type | Key | Code at |
|------|-----|---------|
| `01F14444h`, `01014444h`, `01F1BBCCh`, `01014411h` | 2048 bits | 330h |
| `FF00CCCCh` | 3072 bits | 4D0h |
| `FFFFFF01h` | 3072 bits, and four HSS keys | 2C60h |

The block has a public key, a signature of the key, a signature of the rest, and `HP_CONTROLLER_LOAD_TABLE`. The code, a
small block and data follow, with their sizes in that table. The key and the signatures have the lowest byte first.

**Loader:** `HP_CONTROLLER_LOADER_HEADER` (40h bytes) and the code. It has the type `0000CCCCh`.

**Parts:** `HP_CONTROLLER_PARTS_HEADER` with their number. Each part is `HP_CONTROLLER_PART_HEADER` and its data, and the next
one follows without alignment. The tag is a name of four letters stored backwards, most with the top bit of the first
letter set.

| Tag | What |
|-----|------|
| `DICT` | texts the firmware prints |
| `TDPT`, `TSPT`, `TDMF` | [firmware and configurations of USB-C controllers](../controllers/ti_firmware.md) |
| `IFCS`, `RTCS`, `TICS` | 5800h bytes of code, which begin with a table of function addresses |
| `IFDS`, `RTDS`, `TIDS` | 400h bytes of data, one for each of the parts of code with the same first letters |
| `RGBK` | firmware of another ARM processor, which begins with its vector table |

The parts without a link are shown with their tag only.

## How it is found

- **Signed block:** by the signature with a known type.
- **Loader:** by the same signature with its type.
- **Parts:** by their signature. All tags must be letters and digits, and every part must start where the last one ends. In the
  code area of a block they are searched at every byte, because no field has their place.

## What is verified

The signature of the block, with the key in it. A key of 2048 bits signs with PKCS #1 v1.5 and SHA-256, one of 3072 bits with
PSS and SHA-384.

## Messages

CTRL-002, listed in `messages.md`.

## Decisions

- **The signature of the key isn't verified**, because the key that made it isn't in the block.
- **The kind comes from the texts in the code**, as the type in the block doesn't tell it. A block with nothing but
  parts says so in its info.
- **The version is written as HP does it**: as in 9.8.26 for a Super I/O, and as in 07.52.00 for an embedded controller.

## Not done yet

The HSS signatures of the newest type are shown as not verified.

## Not known

What the parts of code and data from `IFCS` to `TIDS` and `RGBK` are for, and the fields of the headers that have no
name.

## For the image builder

Changed firmware needs a new signature, and the controller accepts only HP's key. The range tables need the same key.
