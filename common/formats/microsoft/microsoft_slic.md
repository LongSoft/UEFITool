# SLIC public key and marker

The two parts of the software licensing table (SLIC), by which Windows activates itself on PCs sold with it.

- **Code:** `microsoft_slic.h` has the structures, `microsoft_slic.cpp` the parser, `microsoft_slic_tests.cpp` the
  tests.
- **Items:** one item for the key and one for the marker, all of it header, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `SlicData` | `PubkeySlicData` | SLIC data, Public key |
| `SlicData` | `MarkerSlicData` | SLIC data, Marker |

## Where it is

In NVRAM volumes, outside of the stores, and in files of their own, whose driver puts them into the table. Some files
hold both. They are found by their fixed fields.

## Example

```
Name           Type         Subtype        Text
SLIC pubkey    SLIC data    Public key
SLIC marker    SLIC data    Marker
```

The info of the marker:

```
Type: 1h
Version: 00020000h
OEM ID: DELL
OEM table ID: QA09
Windows flag: WINDOWS
SLIC version: 00020001h
Signature: valid
Signing key: SLIC pubkey at base 670F5Ch
```

## Layout

The public key, 9Ch bytes:

| Offset | Size | What |
|--------|------|------|
| 0 | 4 | type, 0 |
| 4 | 4 | size, 9Ch |
| 8 | 1 | key type |
| 9 | 1 | version |
| 0Ah | 2 | reserved |
| 0Ch | 4 | algorithm |
| 10h | 4 | `RSA1` |
| 14h | 4 | length of the key in bits |
| 18h | 4 | exponent |
| 1Ch | 80h | modulus |

The marker, B6h bytes:

| Offset | Size | What |
|--------|------|------|
| 0 | 4 | type, 1 |
| 4 | 4 | size, B6h |
| 8 | 4 | version |
| 0Ch | 6 | OEM ID |
| 12h | 8 | OEM table ID |
| 1Ah | 8 | `WINDOWS ` |
| 22h | 4 | SLIC version |
| 26h | 10h | zeros |
| 36h | 80h | signature by the key |

## What is checked

The type, the size, the two texts and the zeros. After the whole image is parsed, the marker's signature is
verified with the SLIC keys of the image: an RSASSA-PKCS1-v1_5 signature with SHA-256 of the marker from its
version to the end of its zeros. The key keeps its modulus least significant byte first. The info says which key
made a valid signature, or why it wasn't verified: the image holds no key, or its key can't be used.

Firmware whose vendor didn't set a key comes with the files all the same. The fields of the modulus and of the signature
then hold the same data, which are whatever the build left there, such as the header of a volume. The modulus is even,
which that of a key can't be. Both are shown as not set. In some firmware only the marker holds such data, next to a
key. A signature that begins with 16 zero bytes, or whose bytes all have one value, isn't set either.

At most 16 markers of an image are verified, as damaged data must not take forever. The others say "the image has
too many SLIC markers".

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| SLIC-001 | error | Signature of the SLIC marker is invalid | The marker was changed, or it was signed with another key than the image's |
