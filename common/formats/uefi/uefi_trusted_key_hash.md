# Keys a module trusts for RSA2048/SHA256 signatures

EDK2 checks sections and capsules signed with an RSA2048/SHA256 certificate against a list of keys the firmware
was built with, `PcdRsa2048Sha256PublicKeyBuffer`. The list holds no keys, only the SHA-256 of each key's modulus,
and the build copies it into every module that links the check, such as the DXE core and the PEIM that extracts
signed sections. A module that trusts a leaked key accepts whatever anyone signs with it.

- **Code:** `uefi_trusted_key_hash.h` and `uefi_trusted_key_hash.cpp` check the image of a PE32 or TE section,
  `uefi_trusted_key_hash_tests.cpp` has the tests. `common/keydatabase.cpp` hashes the moduli of the leaked keys
  when it loads them.
- **Items:** none. A leaked key is a line in the info of the image section, and a message.

## Example

The info of the PE32 section of a DXE core built with EDK2's test key:

```
Trusted key is leaked: EDK2 RSA2048/SHA256 test signing key, private key published with EDK2
```

## Layout

Each entry of the list is the 32-byte SHA-256 of a 256-byte modulus, big-endian as the certificate holds it,
without the exponent, which is always 65537. The list has no header and no count, and lies with the module's other
data. The module also holds the GUID of the certificate type, `A7717414-C616-4977-9420-844712A735BF`, which it
compares with the type of each signature.

## Decisions

- **Only modules that hold the GUID are searched.** A module without it can't check such signatures, and the search
  for every leaked key's hash stays out of the other images.
- **The hashes are searched anywhere in the image.** Nothing in the module says where the list is, so the parser
  looks for the hash of each RSA key in the leaked keys file.

## Messages

PE-011, a warning on the image section, is listed with the other messages of PE and TE images in
[uefi_pe.md](uefi_pe.md).
