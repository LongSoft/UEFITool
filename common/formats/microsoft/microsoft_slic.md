# SLIC public key and marker

The two parts of the software licensing table (SLIC), by which Windows activates itself on PCs sold with it.

- **Code:** `microsoft_slic.h` has the structures, `microsoft_slic.cpp` the parser, `microsoft_slic_tests.cpp` the
  tests.
- **Items:** one item for the key and one for the marker, all of it header, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `SlicData` | `PubkeySlicData` | SLIC data, SLIC pubkey |
| `SlicData` | `MarkerSlicData` | SLIC data, SLIC marker |

## Where it is

In NVRAM volumes, outside of the stores. They are found by their fixed fields.

## Example

```
Name           Type         Subtype        Text
SLIC pubkey    SLIC data    SLIC pubkey
SLIC marker    SLIC data    SLIC marker
```

The info of the marker:

```
Type: 1h
Version: 00020000h
OEM ID: DELL
OEM table ID: QA09
Windows flag: WINDOWS
SLIC version: 00020001h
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

The type, the size, the two texts and the zeros. The signature isn't verified.
