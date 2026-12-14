# SMSC firmware of keyboard controllers

The firmware of SMSC's keyboard controllers in older laptops of HP and Samsung. Later controllers have
[a signed format](smsc_firmware.md).

- **Code:** `smsc_keyboard_firmware.h` has the structure, `smsc_keyboard_firmware.cpp` the parser,
  `smsc_keyboard_firmware_tests.cpp` the tests. [Firmware of controllers](controller_firmware.md) is about what all makers
  share.
- **Items:** one item for each block, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `ControllerFirmware` | `KeyboardControllerFirmware` | Controller firmware, Keyboard controller |

## Where it is

In the BIOS region or in front of the volumes, and in raw sections of files.

## Example

```
Name                                Type                  Subtype               Text
SMSC keyboard controller firmware   Controller firmware   Keyboard controller
SMSC keyboard controller firmware   Controller firmware   Keyboard controller   patek
```

The info of the second one, which is HP's main firmware:

```
Project: patek
Build date: 02.09.2009
Code size: FCFCh (64764)
Code checksum: 10B4h, valid
```

## Layout

| Offset | Size | What |
|--------|------|------|
| 0 | 2 | size of the code |
| 2 | 2 | sum of the bytes of the code |
| 4 | | the code, for an 8051 |

| Firmware | Size of the code |
|----------|------------------|
| HP's loader | `SMSC_KEYBOARD_LOADER_SIZE` (7FCh) |
| HP's other loader | `SMSC_KEYBOARD_LOADER2_SIZE` (73h) |
| HP's main firmware | `SMSC_KEYBOARD_MAIN_MIN_SIZE` (F000h) or more |
| Samsung's firmware | `SMSC_KEYBOARD_START_MAX_SIZE` (800h) or less, and the whole firmware takes `SMSC_KEYBOARD_SAMSUNG_SIZE` (10000h) |

## How it is found

By the first bytes of the code, as there is no signature. The loaders and Samsung's firmware start with the same 16 bytes
everywhere, the main firmware with interrupt vectors. None of that is long, so the sum of the code has to be right too.

## What is verified

The sum of the code. Data with a wrong one isn't taken for this firmware.

## Messages

None.

## Decisions

- **Firmware with a wrong sum stays a padding**, because nothing else tells it from other code for an 8051.

## Not done yet

Nothing.

## Not known

Whether Samsung's firmware has a sum of what follows its start code.

## For the image builder

Changed code needs a new sum, and it must keep its first bytes.
