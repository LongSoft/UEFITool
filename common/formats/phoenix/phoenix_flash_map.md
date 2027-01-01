# Phoenix flash map

A table with the ranges of the flash that Phoenix SecureCore firmware uses, such as volumes and NVRAM stores.

- **Code:** `phoenix_flash_map.h` has the structures, `phoenix_flash_map.cpp` the parser, `phoenix_flash_map_tests.cpp` the
  tests.
- **Items:** one item for the map, with one for each entry below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `PhoenixFlashMapStore` | | FlashMap store |
| `PhoenixFlashMapEntry` | `VolumeFlashMapEntry` | FlashMap entry, Volume |
| `PhoenixFlashMapEntry` | `DataFlashMapEntry` | FlashMap entry, Data |
| `PhoenixFlashMapEntry` | `UnknownFlashMapEntry` | FlashMap entry, Unknown: another data type |

## Where it is

In an NVRAM volume, next to the stores. Firmware can keep a copy of it in a variable of an [EVSA store](phoenix_evsa.md),
whose item has the same items below it then.

## Example

```
Name                                    Type              Subtype    Text
Phoenix SCT flash map                   FlashMap store
  C45629B8-7905-4CE9-A553-221DBC3CCCF5  FlashMap entry    Volume
  FD3F690E-B4B0-4D68-89DB-19A1A3318F90  FlashMap entry    Data       Microcodes
```

## Layout

| Structure | What |
|-----------|------|
| `PHOENIX_FLASH_MAP_HEADER` | signature `_FLASH_MAP` and number of entries |
| `PHOENIX_FLASH_MAP_ENTRY` | GUID, data type, entry type, address, size and offset of a range |

The GUID tells what a range holds. Some of them are known, and their names are the text of the entry; the others
have no text. The address of an entry with a GUID is a reference to its range, resolved once the image's place in
the address space is known. A range outside the opened image, as in capsules and partial dumps, stays unresolved.

## What is checked

That the map has no more entries than fit in 4 KB, 113 of them, and that all are there. Each range in use is a
reference, which says whether its address leads to an item.

A volume has the size that the map gives it, with VOL-019, when the end that its header states would cut a range of the map
in two (see [volumes](../uefi/uefi_volume.md)). Otherwise a variable store that the map puts there couldn't be read whole.
This needs a map whose entry for itself (8CB71915-531F-4AF5-82BF-A09140817BAA) has the offset where the map lies, as a
copy in a variable tells nothing about the data around it. The header counts when two such maps don't agree on the
volume, and when another volume begins in the range that the map has for it.

## Messages

The numbers are listed in [messages.md](../../messages.md). PHX-004 and PHX-005 say that the entries don't fit, in a variable
and in a volume.
