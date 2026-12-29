# Hashes and signatures

The hash functions and signature checks of the parsers. Firmware images hold hashes and signatures of their own
parts, and the parsers compute and verify them to say whether a part is as its vendor built it.

## What this code is for, and what it isn't

- **Only public data:** the keys, signatures and data all come from the image. Nothing here is secret, so nothing
  here takes care to run in constant time. Don't use it with private keys.
- **Only verifying:** there is no code for signing, for making keys or for random numbers.
- **Untrusted input:** every byte can be chosen by an attacker. The functions take the size of everything they
  read, the signature checks return a result for any input, and nothing here allocates memory.

A valid signature means that the part was signed with the key in the image. Whether that is the right key is a
question of its own, which the platform answers with a hash of the key in fuses or in another part of the flash.

## Files

| File | What it has | Where it comes from |
|---|---|---|
| `sha1.c`, `sha1.h` | SHA-1 | LibTomCrypt, public domain |
| `sha256.c`, `sha512.c`, `sha2.h` | SHA-256, SHA-384 and SHA-512 | LibTomCrypt, public domain |
| `sm3.c`, `sm3.h` | SM3, the Chinese hash standard | Huawei, BSD 2-clause, see `THIRD-PARTY-LICENSES.txt` |
| `rsa.c`, `rsa.h` | RSA signatures, PKCS#1 v1.5 and PSS | written for UEFITool |
| `ecdsa.c`, `ecdsa.h` | ECDSA signatures on P-256 and P-384 | written for UEFITool |
| `xmss.c`, `xmss.h` | XMSS signatures with SHA-256 | written for UEFITool |
| `lms.c`, `lms.h` | LMS and HSS signatures with SHA-256 | written for UEFITool |
| `modular.c`, `modular.h` | Arithmetic modulo an odd number, for RSA and ECDSA | written for UEFITool |

## Hashes

Each function takes the data, their size and the buffer for the hash: `sha256(data, size, hash)`. The sizes of the
hashes are in `basetypes.h` (`SHA256_HASH_SIZE`). Where an image names the algorithm by its TCG number, `hashOf` of
`utility.h` picks the function, and returns no bytes for a number it doesn't know.

SHA-1 isn't safe any more, as two texts with the same hash can be made. It is here because images still hold such
hashes.

## RSA

`rsa_check_signature` hashes the data and verifies the signature of the hash:

| | Supported | Otherwise |
|---|---|---|
| Scheme | PKCS#1 v1.5 (`TCG_SIGNATURE_SCHEME_ID_RSASSA`), PSS (`…_RSAPSS`) | `RSA_SIGNATURE_NOT_SUPPORTED` |
| Hash | SHA-256, SHA-384, SHA-512 | `RSA_SIGNATURE_NOT_SUPPORTED` |
| Size of the modulus | up to 8192 bits, a multiple of 32 | `RSA_SIGNATURE_NOT_SUPPORTED` |
| Modulus | odd, the first byte not 0 | `RSA_SIGNATURE_INVALID` |
| Modulus for PSS | the highest bit set | `RSA_SIGNATURE_NOT_SUPPORTED` |
| Signature | as long as the modulus, and a smaller number | `RSA_SIGNATURE_INVALID` |
| Exponent | odd, at least 3 | `RSA_SIGNATURE_INVALID` |

- **Exponent:** the one that the image has, with up to 32 bits. No private key fits an even one, and with 1 every
  padded hash is its own signature.
- **PKCS#1 v1.5:** all bytes of the opened signature are compared, the padding included.
- **PSS:** the mask uses the same hash as the data, and the salt can have any length.

`rsa_check_bare_hash` verifies a PKCS#1 v1.5 signature of a hash without the name of its algorithm in front of it.
Intel's oldest modules have such signatures. The padding is compared as well.

`rsa_zero_padded_hash` opens a signature of a hash with nothing but zeros in front of it, as Lenovo's TCPA blocks
have it, and returns the hash.

`rsa_signed_hash` opens a PKCS#1 v1.5 signature with SHA1, SHA256 or SHA384 and returns the hash in it. It is for
signatures where nothing says which data they cover: the hash tells, once something in the image is found to have
it. It also tells a signature of other data, which opens, from one that doesn't open with the key, as when a key is
stored in another byte order.

## ECDSA

`ecdsa_check_signature` takes the hash, not the data. The size of a coordinate picks the curve: `ECDSA_P256_SIZE`
or `ECDSA_P384_SIZE`. The key is X and Y, the signature R and S, each of that size. The signature is invalid if:

- the size is another one;
- the key isn't a point of the curve;
- R or S is 0, or not below the order of the curve.

Of a hash longer than a coordinate, only the first bytes count, as the standard says. A shorter one counts as it
is.

## XMSS

`xmss_check_signature` verifies a signature of XMSS-SHA2_h_256 (RFC 8391): SHA-256, n = 32 and w = 16, of a tree of
up to 20 levels. It takes the message itself, which it hashes with the randomizer, the root and the index first.
The key is the root and the seed, the signature the index of the leaf, the randomizer, the 67 chains of the
one-time signature and the path from the leaf up. The signature is invalid if the index doesn't fit the tree or the
path doesn't end in the root.

`sha256_two` hashes two pieces of data as one, so that the prefix doesn't need to be copied in front of the
message.

## LMS and HSS

`hss_check_signature` verifies an HSS signature of RFC 8554, of up to 8 levels, each an LMS signature with SHA-256
and n = 32: the LMS types of trees of 5 to 25 levels and the LM-OTS types of w = 1, 2, 4 and 8. The key is the
number of levels and the top LMS key; the signature holds, for every level but the last, a signature of the next
level's key and that key. Its size has to match the types in it exactly. Types the RFC doesn't define aren't
supported.

`lms_check_signature` verifies one LMS signature without the levels around it. `lms_signature_size` tells from a
key how long its signatures are, and `lms_tree_height` how high its tree is.

## Byte order

All functions take big-endian numbers, as the standards write them. Many firmware formats keep them in
little-endian order, Intel's manifests for example. The parser of the format turns them around first.

## Modular arithmetic

Numbers are arrays of 32-bit words, the lowest first, of a fixed size that has room for 8192 bits. The products use
Montgomery multiplication, which needs numbers in a form of their own: `modular_enter` brings them into it,
`modular_leave` back. A product of one number in this form and one that isn't is a number that isn't, which saves a
conversion now and then.

## Rules for changes

- **C, with bounds annotations:** the files are C so that Apple's clang can check every access with
  `-fbounds-safety`, as the test builds do. Pointers carry the macros of `../bounds_safety.h`, which are empty for
  other compilers.
- **Real images first:** a new algorithm, curve or scheme is added once an image uses it, not before. Without one
  nobody can tell whether it was read as the vendor meant it.
- **Known answers:** the tests (`tests/unit/crypto_tests.cpp`) compare with values that other software made. A test
  that computes the expected hash with the function it tests can't fail. The XMSS signature of the tests was made
  for them by a signer written from the RFC, whose own verifier passes published vectors. The HSS tests use the
  test cases of RFC 8554.
- **Invalid or not supported:** "invalid" tells the user that the image is broken, so a check that can't decide has
  to say that it doesn't support something. ECDSA has no such result: its callers verify only keys on the two
  curves.
