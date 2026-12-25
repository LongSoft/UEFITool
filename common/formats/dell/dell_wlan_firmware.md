# Dell WLAN firmware

Firmware of the Wi-Fi adapter, which Dell's firmware keeps packed with XZ and gives to the adapter. Most entries
unpack to Intel's Wi-Fi firmware, which starts with four zero bytes and `IWL`.

- **Code:** `dell_wlan_firmware.h` has the structure with all its fields, `dell_wlan_firmware.cpp` the parser,
  `dell_wlan_firmware_tests.cpp` the tests. `xzDecompress` in `common/utility.cpp` unpacks the stream.
- **Items:** one item for each entry. The unpacked data are below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `DellWlanFirmware` |  | Dell WLAN firmware, with the description in Intel's firmware as text |

## Where it is

In the raw section of the file WlanFw (979CF528-40CF-4715-88AF-516885A3151D). The entries follow each other and
fill the section.

## Example

```
Name                       Type                 Subtype      Text
Raw section                Section              Raw
    Dell WLAN firmware     Dell WLAN firmware                release/core1:signed:0a1b2c3d
        Padding            Padding              Non-empty
    Dell WLAN firmware     Dell WLAN firmware
        Padding            Padding              Non-empty
```

The info of an entry:

```
Unknown 1: 3Ah
Unknown 2: 57h
Compression algorithm: XZ
Uncompressed size: 1A1D70h (1711472)
Contents: Intel Wi-Fi firmware
Description: release/core1:signed:0a1b2c3d
Firmware version: 89
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `DELL_WLAN_FIRMWARE_HEADER` (14h bytes) | `DELL_WLAN_FIRMWARE_SIGNATURE` (DEADF00Dh), two values not known, the size of the stream and the size it unpacks to |
| 14h | an XZ stream | with a CRC-32 check and the LZMA2 filter |

Intel's firmware in the stream starts with an `INTEL_WLAN_FIRMWARE_HEADER`:

| Offset | Size | What |
|--------|------|------|
| 0 | 4 | zero |
| 4 | 4 | signature `IWL` and a line end |
| 8 | 64 | description: the branch, how it is signed, and the revision of the sources |
| 48h | 4 | version, the number that the names of Intel's files for Linux have |

## How it is found

By the signature at any offset of a raw area. The stream has to fit the data and start with the magic bytes of XZ,
and the size it unpacks to can't be 0 or more than 16 MB.

## What is verified

The stream's own CRC-32, when it is unpacked, and that it unpacks to the size the header gives.

## Messages

| Number | Meaning |
|--------|---------|
| DELL-004 | the stream is damaged, or the header's size is wrong |

## Decisions

- **Each entry is an item**, as nothing holds the entries together but the section.
- **Only the parts of XZ that entries use are supported:** the LZMA2 filter and the CRC-32 check. A stream with
  another filter or check can't be unpacked.

## Not done yet

The entries behind the header of Intel's Wi-Fi firmware aren't items.

## Not known

- What the two values behind the signature mean. Entries with bit 31 of the first value set have 0 in the second,
  and unpack to small data that aren't Intel's Wi-Fi firmware.

## For the image builder

A change needs the entry packed again, which can change its size and the size of the section.
