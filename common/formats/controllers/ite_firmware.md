# ITE firmware of embedded controllers

The firmware of ITE's embedded controllers and Super I/O chips, the most common one in laptops.

- **Code:** `ite_firmware.h` has the structures, `ite_firmware.cpp` the parser, `ite_firmware_tests.cpp` the tests.
  [Firmware of controllers](controller_firmware.md) is about what all vendors share.
- **Items:** one item, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `EmbeddedControllerFirmware` | `IteControllerFirmware` | Embedded controller firmware, ITE |
| `SuperIoFirmware` | `IteControllerFirmware` | Super I/O firmware, ITE |
| `EmbeddedControllerFirmware` | `ControllerFirmwareLoader` | Embedded controller firmware, Loader |

## Where it is

In the BIOS region or the EC region, in AMD images and in raw sections, mostly at a multiple of 1000h.

## Example

```
Name                      Type                           Subtype   Text
ITE controller firmware   Embedded controller firmware   ITE       ITE8380-EC-V1.43
```

Its info:

```
Firmware name: ITE8380-EC-V1.43
Size: not stated in the firmware
Chip in the $JIG$ record: IT8995
Record offset: 13900h
```

## Layout

| Offset | What |
|--------|------|
| 0 | code for an 8051, or a table of jumps in newer firmware |
| 40h, or 80h behind a table of jumps | `ITE_MARKER` (10h bytes) |
| behind the marker | the name, up to `ITE_NAME_SIZE` (20h) bytes, in older firmware sometimes longer |
| behind the name | `ITE_CODE_HEADER` (14h bytes) in newer firmware |

**The header** tells one of two things. Firmware with a code offset of 0 has a signature behind its code. A loader has the
offset of the code it loads, which is where the loader ends.

**Older firmware** has no header, and nothing in it tells its size.

**The chip's record** (`ITE_CHIP_RECORD`, 10h bytes) starts with `$JIG$` and has a letter for the vendor, `I`, and the name
of the chip. Some firmware has it somewhere in its code. In other firmware it is at the start of a bank, with only blank
banks between the code and it. The page 2000h bytes behind it then starts with 00 11 22 33 44 55, which looks like a MAC
address to be replaced, and has only zeros after that.

## How it is found

By the marker, all of whose fixed bytes must be right, with the start of code or a table of jumps in front of it.

Firmware without a header ends at the first of these:
- the next item, where firmware of other controllers that isn't at a multiple of `ITE_FIRMWARE_ALIGNMENT` (1000h) from the
  start counts as a part of the code;
- the first blank bank of `ITE_BANK_SIZE` (8000h) bytes, because the controller reads whole banks, unless the first bank
  behind it that isn't blank starts with the chip's record;
- the end of the data.

## What is verified

Nothing. The key of the signature isn't in the firmware.

## Messages

None.

## Decisions

- **The end of older firmware is where something else starts**, as nothing states it. Its blank rest isn't a part of it.
- **Firmware inside of the code isn't an item.** The code can hold the firmware of USB-C controllers it loads, which isn't
  at a page boundary.

## Not done yet

Nothing.

## Not known

- **The other fields of the marker**, and the two numbers in the chip's record.
- **Why the record can name another chip than the firmware's name does**, such as IT8987 in ITE51300 firmware.
- **How the signature is made**, and what it covers.

## For the image builder

The end of older firmware is a guess, so what follows it must not move into its last bank.
