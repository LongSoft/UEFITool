# Intel key signature

A public key and a signature made with it, at the end of Boot Guard's manifests and of the FSP boot manifest.

- **Code:** `intel_key_signature.h` has the structures, `intel_key_signature.cpp` reads them,
  `intel_key_signature_tests.cpp` has the tests.
- **Items:** none. It is a part of the manifest it signs.

## Where it is

At the offset that the header of a manifest states, or in the last element of a Boot Policy of version 1.0.

## Example

The start of a key signature with an RSA key of 3072 bits, and the exponent 10001h behind its header:

```
10 01 00 10 00 0C 01 00 01 00
```

## Layout

| Structure | What |
|-----------|------|
| `INTEL_BOOT_GUARD_KEY_HEADER` | versions, algorithm and size of the key |
| | the key |
| `INTEL_BOOT_GUARD_SIGNATURE_HEADER` | scheme, version, size of the key, hash algorithm |
| | the signature |

An RSA key is an exponent of 4 bytes and a modulus. An ECC key is two numbers, and so is its signature.

All numbers are little-endian, with one exception: the RSA signatures of Boot Guard's manifests are big-endian. That of
the FSP boot manifest is little-endian as well.

## How it is found

By the manifest. The parser asks for the versions, a known algorithm, and the same size of the key in both headers,
because code that looks for manifests holds their tags too.

## What is verified

Nothing here. The parser of each manifest knows which bytes are signed.

## Messages

None.

## Decisions

- **The signature scheme isn't checked.** The FSP boot manifest states another one than it is signed with.

## Not done yet

Signatures of ECC keys aren't verified, see [Boot Guard](intel_boot_guard.md).

## Not known

Nothing.

## For the image builder

A changed manifest needs a new signature, which only the owner of the key can make.
