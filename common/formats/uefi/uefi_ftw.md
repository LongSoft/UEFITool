# FTW store

The working block of EDK2's driver for fault tolerant writes. The driver notes there what it is about to write to the
flash, so it can finish a write that a power loss broke off.

- **Code:** `uefi_ftw.h` has the structures, `uefi_ftw.cpp` the parser, `uefi_ftw_tests.cpp` the tests.
- **Items:** one item for the store, without children. The queue of writes is its body.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `FtwStore` | | FTW store |

## Where it is

In an NVRAM volume, behind the store of the variables.

## Example

```
Name         Type
FTW store    FTW store
```

Its info:

```
State: FEh, valid
Header CRC32: 03F233E2h, valid
```

## Layout

| Structure | What |
|-----------|------|
| `EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER32` | GUID, checksum, state and the size of the queue in 4 bytes |
| `EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER64` | the same with the size in 8 bytes |

Nothing in the header says which of the two it is. A store fills whole units of 16 bytes, so the size of the queue tells:
it ends with the digit 4 behind the shorter header, and with 0 behind the longer one.

## How it is found

By the GUID at its start. Three are known: the one of an NVRAM volume with FFS, and two that differ in one digit,
9E58292B-7C68-497D-0ACE-6500FD9F1B95 and 9E58292B-7C68-497D-A0CE-6500FD9F1B95.

## What is verified

The checksum of the header, with the result in the info. Firmware computes it with the checksum field and the two lowest
bits of the state set.

Some firmware writes the longer header over the shorter one without erasing the flash, which leaves the bits that are set
in both checksums. The info says so then.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| FTW-001 | error | Can not determine FTW store size for candidate at offset ... | the size of the queue ends with another digit |
| FTW-002 | error | FTW store candidate at offset ... can't be parsed: it runs past the end of the volume, and its header checksum is invalid | the GUID is there by chance, or the header is damaged |
| FTW-003 | error | FTW store at offset ... is cut at the end of the volume: its write queue is ... bytes, ... fit | the header is valid, and the item ends where the volume does |
| FTW-004 | error | FTW store header checksum is invalid | the header was changed. The store is shown all the same |

## Decisions

- **The checksum tells a store from a GUID that is there by chance,** but only for one that runs past the end of its
  volume. One that fits is shown with a wrong checksum too.
- **The queue isn't taken apart.** Its records are about writes to the flash, not about items of the image.
