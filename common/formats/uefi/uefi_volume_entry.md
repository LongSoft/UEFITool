# Entries in the extended header of volumes

A firmware volume can have an extended header, which holds the GUID that names the volume. Entries behind that GUID say more
about the volume.

- **Code:** `uefi_volume_entry.h` and `uefi_volume_entry.cpp` have the parser, `uefi_volume_entry_tests.cpp` the tests. The
  structures are in `uefi_volume_entry.h`, and the certificates of signatures in `uefi_section.h`.
- **Items:** none. The entries describe the volume, so they are lines in its info.

## Where it is

Behind the extended header, whose offset is in the volume header. The size in the extended header covers the entries. Only
volumes of revision 2 have one.

## Example

The text of the volume is `FVMAIN_COMPACT`. The lines in its info:

```
Extended header size: 3Eh (62)
Volume GUID: 1FD0BACE-6F0A-4085-901E-F6210385CB6F
Used size: 397B88h (3767176)
Volume name: FVMAIN_COMPACT
```

A signed volume:

```
Certificate type: RSA4096/SHA384
Signature: valid
```

## Layout

Each entry starts with its size and its type.

| Type | Structure | What |
|------|-----------|------|
| 0 | | end of the list, which can also end with the extended header |
| 1 | | GUIDs of the manufacturer's file types, not parsed |
| 2 | `EFI_FIRMWARE_VOLUME_EXT_ENTRY_GUID_TYPE` | a GUID that says what the rest is |
| 3 | `EFI_FIRMWARE_VOLUME_EXT_ENTRY_USED_SIZE_TYPE` | how much of the volume is in use |

| GUID of an entry of type 2 | What |
|----------------------------|------|
| A67DF1FA-8DE8-4E98-AF09-4BDF2EFFBC7C | the name of the volume, without a zero at its end |
| 0F9D89E8-9259-4F76-A5AF-0C89E34023DF | a `WIN_CERTIFICATE_UEFI_GUID` with the signature of the volume |

The header of the certificate is followed by the GUID of the hash, the public key and the signature:

| GUID of the certificate's type | Key and signature |
|--------------------------------|-------------------|
| A7717414-C616-4977-9420-844712A735BF | RSA-2048 with SHA-256 |
| 2F1D5145-AC95-4706-95DD-05B76E0AF02C | RSA-3072 with SHA-384 |
| 455C098C-77AA-4FE2-A920-A8DC1239BBBA | RSA-4096 with SHA-384 |

A volume can have this entry without being signed. Its signature is all zeros then, which the info calls "not set".

## The signature

The signature covers the volume from the end of its extended header to the end of the volume, as long as the header
says. The volume header and the extended header, which holds the signature, aren't covered.

- **Key:** stored with its highest byte first. The exponent isn't stored; it is 65537.
- **Signature:** stored with its lowest byte first, PKCS#1 v1.5 with the hash of the certificate's type.
- **Results:** valid; invalid, when the signature holds the hash of other data or doesn't open with the key; not
  verified, when the key isn't set, the kind of certificate is unknown, the volume is cut short, or the image has
  more than 32 signed volumes.
- **Signed in another way:** update capsules can keep a volume with this entry whose key is stored the other way round
  and whose signature covers other data. Its signature doesn't open with the key read as above. The highest bit of a
  key is set, and its lowest one too, so the bytes at its ends tell the order of about three keys in four. If they
  leave it open, or tell the other order, the signature is "not verified, how it is signed isn't known".

## Messages

Two messages of [volumes](uefi_volume.md) are about the entries: VOL-016 about an entry whose size
doesn't fit, after which the entries aren't shown, and VOL-017 about an invalid signature.

## For the image builder

An integrity record of the volume signature covers the signed part of the volume, with the result of the check. A volume
in decompressed data gets none.

The used size counts from the start of the volume to the end of its last file, rounded up to 8 or 16 bytes. It has to
change with the files. A volume with files at its top counts differently, and can have its whole size there.
