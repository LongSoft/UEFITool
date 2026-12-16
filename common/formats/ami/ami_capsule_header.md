# Aptio capsule header copy

The copy of the header of an Aptio capsule that AMI's firmware keeps in its own image: the certificate that signs the
image, and the map of the areas the signature covers. Firmware built without a signature keeps an empty copy.

- **Code:** `ami_capsule_header.h` has the GUID of the section, `ami_capsule_header.cpp` the parser,
  `ami_capsule_header_tests.cpp` the tests. The capsule header itself is `APTIO_CAPSULE_HEADER` in `ffs.h`, and the
  map is read by the parser of the older [AMI ROM layout](ami_rom_layout.md).
- **Items:** an item for the copy, with the map below it as an AMI ROM layout. A padding holds the space behind the map.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `AptioCapsuleHeader` |  | Aptio capsule header |

## Where it is

In a Freeform section of the subtype 5A88641B-BBB9-4AA6-80F7-498AE407C31F in the file
414D94AD-998D-47D2-BFCD-4E882241DE32. The copy fills the section, which is as large as the header of a capsule: 800h,
1000h or 2000h bytes.

## Example

```
Name                          Type                   Subtype
5A88641B-BBB9-4AA6-80F7-...   Section                Freeform subtype GUID
    AMI Aptio capsule header  Aptio capsule header
        AMI ROM layout        AMI ROM layout
            Unnamed area      AMI ROM layout entry   Volume
            ...
        Padding               Padding                Empty (00h)
```

The info of the copy:

```
Capsule GUID: 4A3CA68B-7723-48FB-803D-578CC1FEC44D
Capsule image size: 1001000h (16781312)
Flags: 00010000h
Certificate type: RSA2048/SHA256
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `APTIO_CAPSULE_HEADER` (20h bytes) | the capsule's GUID, header size, flags and image size, then the offsets of the image and of the map |
| 20h | `WIN_CERTIFICATE_UEFI_GUID` (18h bytes) and its data | the certificate |
| the map's offset | `AMI_ROM_AREA` (18h bytes) for each area, and one of zeros | the map: address, offset, size, type and attributes of each area |
| behind the map | zeros | up to the end of the copy |

- **Certificate:** an RSA2048/SHA256 one holds two `EFI_CERT_BLOCK_RSA2048_SHA256`: the key that signs the image with
  its signature, and the root key the firmware trusts with its signature of that key. Firmware that trusts the signing
  key leaves the root key zero. A PKCS#7 certificate holds a DER SignedData. Zeros may follow the certificate up to the
  map.
- **Map:** the areas with the attribute 200h are the ones the signature covers.
- **Empty copies** have zeros as the certificate, or its header and the GUIDs of the hashes with zeros as the keys
  and signatures. The info then says that the certificate or the signature isn't set. Some have zero as the offset
  of the map, and others a map with one area of the size 0.

## How it is found

By the subtype GUID of the section. The section has to start with the header of a signed Aptio capsule
(4A3CA68B-7723-48FB-803D-578CC1FEC44D), and the offset of the map has to be zero or lie in the section, behind the
capsule header. The map is shown when it has the form of the older ROM layout.

## What is verified

Nothing. The keys of an RSA2048/SHA256 certificate are compared with the leaked keys.

## Messages

| Number | Meaning |
|--------|---------|
| AMI-003 | the image is signed with a leaked key |
| AMI-004 | the root key, which the firmware trusts, is leaked |

## Decisions

- **The capsule header and the certificate are the header of the item**, and the map and the space behind it its body.
  The keys and the signature aren't shown in the info, as they say nothing to read.
- **The map is an AMI ROM layout**, as it has the layout of the older one.

## Not done yet

- The signature isn't verified.
- Copies in other files, such as 78D5B05F-703C-4C38-9780-3AF0DA610E6E and 68D1FED0-143E-479C-BF39-456E98B4FAC5, aren't
  parsed.

## Not known

- What the flags 8h and 10h mean. Copies with the flag 8h have no signature, but not all copies without one have it.
- What the area of the size 0 at the address AA55h stands for, which is the map of some empty copies.

## For the image builder

The copy and its map move with their section: nothing in them points at the section's own place. A change to an area
the map marks as signed makes the signature invalid.
