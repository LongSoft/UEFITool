# FMP capsules

A capsule can be made for the firmware management protocol (FMP) of UEFI. It holds a list of payloads, and each payload
says which firmware of the device it updates: the system's own, or that of a controller or the management engine.

- **Code:** `uefi_fmp_capsule.h` has the structures, `uefi_fmp_capsule.cpp` reads the headers,
  `uefi_fmp_capsule_tests.cpp` has the tests. The [capsule](uefi_capsule.md) parser finds the capsule, and
  `parseFmpPayload` here makes the items of its payload.
- **Items:** one for the payload, with the image below it. The image is parsed like any other.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `FmpPayload` | none | FMP payload |

## Where it is

In a capsule with the GUID 6DCBD5ED-E82D-4C44-BDA1-7194199AD92A. The list of payloads belongs to the header of the
capsule.

## Example

```
Name             Type          Subtype
UEFI capsule     Capsule       UEFI 2.0
  FMP payload    FMP payload
    UEFI image   Image         UEFI
```

The last lines in the info of the capsule:

```
Embedded drivers: 0
Payloads: 1
```

The info of the payload:

```
Header version: 2
Image type ID: 6726B589-D1DE-4F26-B2D7-7AC953210D39
Image index: 1
Monotonic count: 1
Certificate type: PKCS#7
Signer: TestCert
Issuer: TestSub
Root certificate: not in the signature
Signature: valid
Firmware version: 628C2F00h (1653354240)
Lowest supported version: 1h (1)
```

## Layout

| Structure | What |
|-----------|------|
| `UEFI_FMP_CAPSULE_HEADER` | number of drivers and payloads, then the offset of each as a UINT64 |
| `UEFI_FMP_IMAGE_HEADER` | the image type, its sizes, and from version 3 on which of the next two parts there are |
| `UEFI_FMP_AUTHENTICATION` | a count that only goes up, and a certificate with the signature |
| `UEFI_FMP_VERSION_HEADER` | the tag `MSS1`, the version of the firmware, and the lowest one that accepts the update |
| the image | |
| vendor code | only if its size isn't zero |

The header of the payload's item is all in front of the image. The size in the image header covers the certificate and
the version header too.

## The signature

A PKCS#7 signature, which [PKCS#7 signatures](uefi_pkcs7.md) describes, covers the image behind the certificate up to
the size in the image header, and then the monotonic count in front of the certificate, 8 bytes with the lowest first.
The version header behind the certificate is part of the signed image. The info names the signer by the common name in
its certificate.

## Decisions

- **The authentication is known by its certificate.** Image headers of version 2 don't say whether there is one. A
  header with a certificate of another type would be taken for the start of the image.
- **Only capsules with a single payload and no drivers are read.** Others get a warning, and the headers become part of
  the image.
- **The version is shown as a number.** Every vendor packs its own version into it in another way.

## Messages

The messages about capsules are in [the capsule document](uefi_capsule.md). In both cases here the headers are parsed as part of
the image:
- CAP-011: the capsule has another version, embedded drivers, or not exactly one payload.
- CAP-012: the payload doesn't fit in the capsule.

CAP-013 is an error about a signature that is invalid.

## Not done yet

- The dependencies in payloads of version 3 aren't read.

## For the image builder

A changed image needs a new signature, so a capsule can only be rebuilt for firmware that doesn't verify it. The sizes
are in the capsule header and in the image header. The integrity records of the payload's signature cover two ranges in
one group: the signed image and the monotonic count.
