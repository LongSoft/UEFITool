# Phoenix's key file

The public key that Phoenix's firmware verifies updates and parts of itself with.

- **Code:** `phoenix_key_file.h` has the GUID and the header of the file, `phoenix_key_file.cpp` the parser,
  `phoenix_key_file_tests.cpp` the tests. `common/certificates.h` adds the item of the key.
- **Items:** one item, the key.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `PublicKey` |  | Public key |

## Where it is

The body of the raw file 934D938A-AFEB-4445-A108-4B100C375E73.

## Example

```
Name       Type          Text
RSA key    Public key

Key size: 2048 bits
Key type: 2h (public)
Key flags: 5h (exportable, signature)
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `PHOENIX_KEY_HEADER` | size of the key in bits and in bytes, block size of the cipher, type and flags of the key |
| 14h | | the modulus, with the lowest byte first |

The exponent isn't stored, and 65537 is the only one that is used with such keys. A key is taken for one when its size is 80h,
100h, 180h or 200h bytes, its highest bit is set and it's odd. A file with anything else than
one header and one key is shown as it was.

## Messages

| Number | When |
|--------|------|
| PHX-006 | the key is in `common/leakedkeys.pem`, the list of keys whose private part anyone can have |

## Not known

Nothing.

## Changing it

Nothing covers the keys but the checksum of the file. With another key, the firmware takes updates signed with that one
and refuses the vendor's, unless something else in the image protects the file.
