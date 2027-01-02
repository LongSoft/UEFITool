# Insyde's flash device map

A table with the areas of the flash that Insyde H2O firmware uses. Firmware verifies the hashes of some of them before
it runs what is in them.

- **Code:** `insyde_flash_device_map.h` has the structures, `insyde_flash_device_map.cpp` the parser,
  `insyde_flash_device_map_tests.cpp` the tests.
- **Items:** one item for the map, with one for each entry below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `InsydeFlashDeviceMapStore` | | FlashDeviceMap store |
| `InsydeFlashDeviceMapEntry` | | FlashDeviceMap entry |

## Where it is

Between the volumes of an image, or behind the NVRAM stores.

## Example

```
Name                         Type
Insyde H2O FlashDeviceMap    FlashDeviceMap store
  Boot Firmware Volume       FlashDeviceMap entry
  BIOS Version Data Table    FlashDeviceMap entry
```

The info of an entry:

```
Region type: E3D76D56-988A-4D6B-8913-64F2DF1DF6A6
Region ID: 00000000000000000000000000000000
Region address: FFF20000h
Region size: 000E0000h
Attributes: 00000001h (EntryValid, HashIgnored)
SHA256: 03CDEACB6A286652F8B3A2E4A6D6A3F81D4952762EB12B1659338722C7AB4A5B
```

## Layout

| Structure | What |
|-----------|------|
| `INSYDE_FLASH_DEVICE_MAP_HEADER` | signature `HFDM`, size, kind of the entries and the address the offsets count from |
| `INSYDE_FLASH_DEVICE_MAP_EXTENSION` | follows the header, if it counts any |
| `INSYDE_FLASH_DEVICE_MAP_ENTRY` | GUID, ID, offset, size and attributes of an area, then its hash |

The GUID tells what an area holds. Those that are known are the name of the entry, and others are shown as they are.

## How it is found

By the signature `HFDM`. The whole map has to fit in the area, and its entries in the map.

## What is verified

- The checksum of the header, with the result in the info.
- The hash of every area that has an address and a size and whose entry isn't marked as modifiable or ignored. The areas are listed
  in the Security tab.

An image can hold the BIOS or its boot block twice, each with a map of its own, and the addresses in both are the same. An
area is the one in the copy with the map if it begins closer to the end of that copy than the next copy ends behind it. A
copy has nothing farther away from its end, so any other area is the one in the main BIOS.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| FDM-001 | warning | FlashDeviceMap store with unknown entry format or size | the map has no entries in the tree, and no area of it is verified |
| FDM-002 | warning | FlashDeviceMap entry with unknown attributes ... | an attribute has no known meaning |
| FDM-003 | warning | Insyde Flash Device Map candidate with unknown revision ... | the map stays in the padding around it |
| FDM-004 | error | FlashDeviceMap store checksum is invalid | the header was changed. The map is shown and used all the same |

The areas can have RANGE-001 when one lies outside of the image, and RANGE-016 when one was changed after its hash
was made.

A map whose entries don't fit in it stays in the padding around it, without a message.

## Not known

What attributes other than "modifiable" and "ignored" mean.

## For the image builder

The hash of an area is calculated anew after a change in it, as long as nothing signed covers the map. The map of a backup
of the boot block stays too if something signed covers the one of the boot block, as the chipset can put the backup in its
place. The checksum of the map stays, as it covers only the header.
