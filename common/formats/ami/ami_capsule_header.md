# Aptio capsule header copy

The copy of the header of an Aptio capsule that AMI's firmware keeps in its own image: the certificate that signs the
image, and the map of the areas the signature covers. Firmware built without a signature keeps an empty copy. The
signature of a whole Aptio capsule, whose header is the same, is verified by the same code.

- **Code:** `ami_capsule_header.h` has the capsule header, `APTIO_CAPSULE_HEADER`, with the GUIDs of Aptio capsules
  and of the section, `ami_capsule_header.cpp` the parser, `ami_capsule_header_tests.cpp` the tests. The certificate
  is UEFI's, in `../uefi/uefi_section.h`, and the map is read by the parser of the older [AMI ROM layout](ami_rom_layout.md).
- **Items:** an item for the copy, with the map below it as an AMI ROM layout. A padding holds the space behind the map.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `AptioCapsuleHeader` |  | Aptio capsule header |

## Where it is

In a Freeform section of the subtype 5A88641B-BBB9-4AA6-80F7-498AE407C31F in the file
414D94AD-998D-47D2-BFCD-4E882241DE32, and in one of the subtype 72A45C4B-F348-408F-B913-F7839F247CE2 in the file
68D1FED0-143E-479C-BF39-456E98B4FAC5, which newer images have as well. The copy fills the section, which is as large as the header of a capsule: 800h,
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
Flags: 00010000h (persist across reset)
Certificate type: RSA2048/SHA256
Signature: valid
Root signature: valid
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
- **Flags:** 10000h is always set. 2h signs the header's first 38h bytes too, and 4h has the root key sign only the
  modulus of the signing key. 20h puts a [hashed ROM layout](ami_hashed_rom_layout.md) into the header in place of
  the map.
- **Empty copies** have zeros as the certificate, or its header and the GUIDs of the hashes with zeros as the keys
  and signatures. The info then says that the certificate or the signature isn't set. Some have zero as the offset
  of the map, and others a map with one area of the size 0.

## How it is found

By the subtype GUIDs of the sections. The section has to start with the header of a signed Aptio capsule
(4A3CA68B-7723-48FB-803D-578CC1FEC44D), and the offset of the map has to be zero or lie in the section, behind the
capsule header. The map is shown when it has the form of the older ROM layout.

## What is verified

- **The signed data:** the areas of the map with the attribute 200h, in the order of the map, then the header's first
  38h bytes when the flag 2h is set, then the map with its end. The offsets of the areas count from the start of the
  image.
- **With the flag 20h,** the hashed ROM layout alone, whose hashes cover the image.
- **The image:** for a capsule, its body, or the end of it when the body holds more, as a capsule of a whole flash
  does. For a copy, the nearest item around it of the image's size, or the start of the image when a file holds more
  than the image.
- **RSA2048/SHA256:** the signature of the SHA-256 of the signed data with the signing key, PKCS#1 v1.5 or PSS. The
  root key signs the certificate from its header to the end of the signing key's block, or the signing key's modulus
  alone when the flag 4h is set. A root key of zeros means the firmware trusts the signing key.
- **PKCS#7:** a bare SignedData of the signed data, verified as [PKCS#7 signatures](../uefi/uefi_pkcs7.md) are. It
  has no root key.
- **Several copies in one image:** one can be from an earlier state of the image. Its invalid signature doesn't count for
  the marks of areas that the signature of another copy fits.
- **Results:** "valid", "invalid", or "not verified" with the reason: an unknown table in place of the map, flags that aren't
  known, another certificate type or hash, a map without an end, an area outside the image, signed areas that add up
  to twice the image, a key the RSA code doesn't support, or an image the parser had to pick out of more data, over
  which the signature fails. A signature of one repeated byte is "not set".
- **Security tab:** each signed capsule and copy, with the ranges its signatures cover as offsets of the opened
  image, and its results. A copy in decompressed data lists its results alone.
- The keys of an RSA2048/SHA256 certificate are compared with the leaked keys.

## Messages

| Number | Meaning |
|--------|---------|
| AMI-003 | the image is signed with a leaked key |
| AMI-004 | the root key, which the firmware trusts, is leaked |

A whole capsule has messages of its own: CAP-014 and CAP-015 when its signature or root signature is invalid, and
CAP-016 when its signature isn't verified, with the reason. A copy has none for its signature.

## Decisions

- **The capsule header and the certificate are the header of the item**, and the map and the space behind it its body.
  The keys and the signature aren't shown in the info, as they say nothing to read.
- **The map is an AMI ROM layout**, as it has the layout of the older one.
- **A copy's result is only shown.** The firmware doesn't verify the copy in its own image, and copies in genuine
  images fail, so a failing copy shows nothing wrong with the image. A whole capsule's signature is what the firmware
  verifies before it writes the capsule, so an invalid one is an error.
- **Only a failure under the known scheme is "invalid".** A failure over an image picked out of more data may only
  mean the image is another, as in flash images whose BIOS isn't their end, so it is "not verified".
- **Both paddings are tried.** PSS signatures come with the flag 1h, or from older capsules without it.
- **An area the map lists twice is one range** of the integrity records, though the signed data holds it twice.
- **The signed areas may overlap** a little in real maps, so they are bounded by twice the image, not by its size.
- **At most 1024 signed areas** are read, and their bytes count for the limit of hashed bytes that all formats share.
  Otherwise the signature is "not verified".

## Not done yet

- Copies in other files, such as 78D5B05F-703C-4C38-9780-3AF0DA610E6E, aren't parsed.

## Not known

- What the flag 10h means. The flag 8h marks a capsule without a signature, but not all of these have it.
- Why some copies in genuine images fail.
- What some root signatures sign: their padding is valid, but the hash is that of no part of the header.
- What the area of the size 0 at the address AA55h stands for, which is the map of some empty copies.

## For the image builder

The copy and its map move with their section: nothing in them points at the section's own place. A change to an area
the map marks as signed makes the signature invalid.
