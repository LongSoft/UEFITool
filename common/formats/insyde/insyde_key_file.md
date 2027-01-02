# Insyde's key file

The public keys that Insyde's firmware verifies updates with. Some images list up to five of them.

- **Code:** `insyde_key_file.h` has the GUID, `insyde_key_file.cpp` the parser, `insyde_key_file_tests.cpp` the tests.
  `common/certificates.h` adds the items of the keys.
- **Items:** one item for each key.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `PublicKey` |  | Public key |

## Where it is

The body of the raw file A78F3C36-F878-4B6B-B1D6-7E2F27C09A20.

## Example

```
Name       Type          Text
RSA key    Public key

Key size: 2048 bits
```

## Layout

| Offset | Size | What |
|--------|------|------|
| 0 | 4 | size of the first key in bytes |
| 4 | that size | its modulus, with the highest byte first |

The other keys follow in the same way up to the end of the file. Older files hold one modulus and no size.

The exponent isn't stored, and 65537 is the only one that is used with such keys. A key is taken for one when its size is 80h,
100h, 180h or 200h bytes, its highest bit is set and it's odd. If anything in the file is no key, the file is shown as it was.

## How it is found

By the GUID of its file. The keys have to fill the file, each behind its size, or one key fills it alone.

## What is verified

Nothing. The updates that the keys are for aren't in the image.

## Messages

| Number | When |
|--------|------|
| INS-003 | a key is in `common/leakedkeys.pem`, the list of keys whose private part anyone can have |

## Not known

Which updates each of several keys is for.

## For the image builder

Nothing covers the keys but the checksum of the file. With another key, the firmware takes updates signed with that one
and refuses the vendor's, unless something else in the image protects the file.
