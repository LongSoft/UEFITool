# Secure Boot keys

The certificates and hashes that Secure Boot trusts or forbids. Firmware brings the first values of its four variables
as files and writes them when Secure Boot is set up, and an image read from a board has them in its NVRAM too.

- **Code:** `uefi_secure_boot_keys.h` has the structures and constants, `uefi_secure_boot_keys.cpp` the parser,
  `uefi_secure_boot_keys_tests.cpp` the tests. The test signature is made with a key that was thrown away.
- **Items:** one item for a file with keys and one for each signature list. A certificate alone in a raw section
  or a raw file is an item too.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `SecureBootKeys` |  | Secure Boot keys |
| `SignatureList` |  | Signature list |
| `Certificate` |  | Certificate |

## Where it is

- **Files:** the raw section of a file named after the variable:

  | File | Variable | What |
  |------|----------|------|
  | CC0F8A3F-3DEA-4376-9679-5426BA0A907E | PK | the platform key, whose owner may change KEK |
  | 9FE7DE69-0AEA-470A-B50A-139813649189 | KEK | the keys that may change db and dbx |
  | FBF95065-427F-47B3-8077-D13C60710998 | db | what may be started |
  | 9D7A05E9-F740-44C3-858B-75586A8F9C8E | dbx | what may not be started |

- **Variables:** these four, `dbt` and `dbr`, and their default values, whose names end in `Default`, in
  [VSS](uefi_vss.md), [NVAR](../ami/ami_nvar.md), [EVSA](../phoenix/phoenix_evsa.md) and
  [VAR2](../qualcomm/qualcomm_var2.md) stores.
- **Certificates:** raw files and raw sections with any GUID, when the certificate fills them.

## Example

```
Name                     Type               Text
Secure Boot keys         Secure Boot keys
  X.509 certificate      Signature list     Example Signer
  SHA-256 hashes         Signature list
```

The info of the first two:

```
Variable: db                            Signature type: A5C059A1-94E4-4AA7-87B5-AB155C2BF072
Time: 2024-05-06T07:08:09.0             Signatures: 1
Signature lists: 2                      Owner: 77FA9ABD-0359-4D32-BD60-28F4E78F784B
Signature: valid                        Name: Example Signer
Signer: Example Signer                  Issuer: Example Signer
Issuer: the signer itself               Valid from: 2020-01-02
                                        Valid until: 2040-01-02
                                        Public key: RSA, 2048 bits
```

## Layout

A file holds what a call that sets the variable needs, and a variable only the lists:

| Structure | What |
|-----------|------|
| `EFI_TIME` | when it was signed, 16 bytes |
| `WIN_CERTIFICATE_UEFI_GUID` | the size from here to the end of the signature, revision 200h, type EF1h, the GUID of PKCS#7 |
| | the signature, or nothing |
| `EFI_SIGNATURE_LIST` | the first list, with the others behind it up to the end |

A list has the GUID of its type, its size, the size of a header that no known type has, and the size of each signature.
A signature starts with the GUID of its owner. A certificate is mostly alone in its list, as the certificates of a list
all have the same size, and then the item's body is the certificate.

Some EVSA stores keep 16 zero bytes in front of the lists, which are shown as a padding.

## Verification

The signature is a [PKCS#7 signature](uefi_pkcs7.md) that covers these one after another:

1. the name of the variable in UTF-16, without a zero at its end;
2. the variable's GUID: 8BE4DF61-93CA-11D2-AA0D-00E098032B8C for PK and KEK, D719B2CB-3D3A-4596-A3BC-DAD00E67656F for
   db and dbx;
3. its attributes, 27h or, for a value made to be appended, 67h;
4. the time;
5. the lists.

Most signatures leave these out, and others hold them. One that holds something else is invalid. Many files have no
signature: the firmware writes the first values before Secure Boot is on, when nothing checks it. The result is
only shown in the info for that reason, without a message when it's wrong.

## Not known or not done

- Who signed isn't compared with the keys: a db should be signed by a key in KEK, and KEK by the one in PK.
- Whether a certificate is on another list, or its time is over, isn't checked.
- The hashes aren't shown one by one, as a dbx can have hundreds of them.
- Lists with keys or signatures instead of certificates and hashes are named and not read further.

## Changing it

Nothing here is calculated anew. A changed file with a signature needs a new one from the holder of the private key,
or none.
