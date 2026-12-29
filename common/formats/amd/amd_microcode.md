# AMD microcode updates

An update of the microcode of AMD processors, which the BIOS loads before anything else runs on them. Older
firmware keeps the updates in a file of its own, as an executable that carries them or as raw data; newer firmware
keeps them in PSP directories.

- **Code:** `amd_microcode.h` has the header and the functions that read its fields, `amd_microcode.cpp` the
  parser, `amd_microcode_tests.cpp` the tests.
- **Items:** one `AmdMicrocode` item per update, without children. The tag some firmware puts in front of it is
  its header.

## Where it is

- In the executable of the file `DE3E049C-A218-4891-8658-5FC0FA84C788`, between its code and data. It is in an
  image section, a raw section or right in the file. The updates become items between paddings with the rest of it.
- In raw areas, as the last thing the parser looks for there: the header has no signature, so only the values
  of its fields tell it from other data.

## Example

```
Date: 2014-12-09
CPU signature: 00005020h
Revision: 05000119h
Tag: $UCODEVS
```

## Layout

The header (`AMD_MICROCODE_HEADER`) is 20h bytes:

| Offset | Field | What it is |
|--------|-------|------------|
| 00h | DateYear | year, in BCD |
| 02h | DateDay | day, in BCD |
| 03h | DateMonth | month, in BCD |
| 04h | UpdateRevision | revision of the update |
| 08h | LoaderID | 80xxh |
| 0Ah | DataSize | size of the data, in 10h bytes from loader 8005h on |
| 0Bh | InitializationFlag | high byte of the data size from loader 8005h on |
| 0Ch | DataChecksum | |
| 10h | NorthBridgeVEN_ID, NorthBridgeDEV_ID | 0 or AMD's vendor ID 1022h |
| 14h | SouthBridgeVEN_ID, SouthBridgeDEV_ID | 0 or 1022h |
| 18h | ProcessorSignature | family, model and stepping in a short form |
| 1Ah | NorthBridgeREV_ID, SouthBridgeREV_ID | |
| 1Ch | BiosApiRevision | 0 or 1 |
| 1Dh | LoadControl | up to 0Fh, or AAh |
| 1Eh | Reserved_1E, Reserved_1F | both 00h or both AAh |

The tag `$UCODEVS`, where it is there, stands right in front of the header.

## Decisions

- **The size comes from the processor family** when the header doesn't give one: the header of most updates has
  no size, and the size of each family's updates is known.
- **The dates of three known updates are corrected**, as their headers hold a wrong year, a month that
  can't be, or the day and the month swapped.
- **A header is taken only if all its fields have values updates have:** a date in BCD from 2001 to 2029, the
  loader ID, the vendor IDs, the API revision, the load control and the reserved bytes. Program code can look like
  the rest of a header by chance.

## Messages

RAW-004, an error when data the search took for an update can't be parsed as one, is listed with the messages
of raw areas in `common/messages.md`.
