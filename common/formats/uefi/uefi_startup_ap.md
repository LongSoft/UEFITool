# Startup AP data

A jump that starts the other processors, also called application processors (APs). The first processor wakes them up with
the address of a 4 KB page, and they run the code at its start.

- **Code:** `uefi_startup_ap.h` has the constants, `uefi_startup_ap.cpp` the parser, `uefi_startup_ap_tests.cpp` the
  tests.
- **Items:** one item for the data, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `StartupApDataEntry` | `x86128kStartupApDataEntry` | Startup AP data, X86 128K |

## Where it is

In a padding file near the end of the flash, at the start of a 4 KB page. The file is then named "Startup AP data
padding file".

## Example

```
Name               Type               Subtype     Text
Startup AP data    Startup AP data    X86 128K
```

Its info:

```
Jump target: F000:FFD0
```

## Layout

| Offset | What |
|--------|------|
| 0 | EAh, then FFD0h and F000h: a far jump to F000:FFD0 |
| 5 | zeros |
| 0Eh | 2D27h, which makes the words add up to zero |

The target lies 30h bytes in front of the end of the last 64 KB below 1 MB, which show the end of the flash.

## How it is found

By its 16 bytes at any offset of a raw area.

A volume can have the same bytes at its start, because its header keeps the first 16 bytes for them. Then they are a part
of that header and not an item.

## What is verified

Nothing. The data are always the same.

## Messages

None.

## Decisions

- **The item is pinned, the file around it isn't.** The address of the data is what counts. A padding file can become
  smaller or larger in front of them.

## Not done yet

Nothing.

## Not known

Nothing.

## For the image builder

The data stay at their address.
