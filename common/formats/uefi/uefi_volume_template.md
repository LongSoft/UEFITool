# Volume templates

The headers of an NVRAM volume and of the VSS2 store in it, without anything behind them. The firmware writes them to the flash
to make an empty store when the one there is damaged.

- **Code:** `uefi_volume_template.h` has the functions, `uefi_volume_template.cpp` the parser,
  `uefi_volume_template_tests.cpp` the tests. The structures are those of [volumes](uefi_volume.md) and
  [VSS2 stores](uefi_vss.md).
- **Items:** one item for both headers, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `VolumeTemplate` | | Volume template |

## Where it is

In the raw section of a file of its own, which a driver finds by its GUID.

## Example

```
Name                     Type               Subtype
Raw section              Section            Raw
  NVRAM volume template  Volume template
```

Its info, without the zero vector behind the volume size:

```
Volume size: 160000h (1441792)
File system GUID: FFF12B8D-7696-4C8B-A985-2747075B4F50
Revision: 2
Attributes: 0004FEFFh
Erase polarity: 1
Checksum: 090Eh, valid
Number of blocks: 160h (352), valid
Block size: 1000h (4096), valid
Store GUID: AAF32C78-947B-439A-A180-2E144EC37792
Store size: 3DFB8h (253880)
Store format: 5Ah
Store state: FEh
```

## Layout

| Offset | Size | What |
|--------|------|------|
| 0 | 48h | the header of the volume, with a block map of one run |
| 48h | 1Ch | the header of the store |

## How it is found

By the signature of the volume. The data end right behind the header of the store, though the volume is larger. A volume that
was cut off somewhere else is reported as one that overlaps the end of the data.

## What is verified

The checksum of the volume's header, without which the data aren't taken for a template. The size of the store must fit in the
volume.

## Messages

None.

## Not done yet

Nothing.

## Not known

Nothing.

## For the image builder

The sizes are those of the NVRAM volume in the same image. One that is moved or resized needs another template.
