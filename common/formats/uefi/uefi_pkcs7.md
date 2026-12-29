# PKCS#7 signatures

A `WIN_CERTIFICATE_UEFI_GUID` of type 4AAFD29D-68DF-49EE-8AA9-347D375665A7 holds a PKCS#7 signature (RFC 2315, and
SignedData of CMS, RFC 5652), written in DER. It signs data kept apart from it, which the format that holds the
certificate names. The same code verifies signatures that hold the data they sign, as PPAM manifests do.

- **Code:** `uefi_pkcs7.h` and `uefi_pkcs7.cpp` read the DER and verify the signature, `uefi_pkcs7_tests.cpp` has the
  tests. The test signatures are made with the test certificate of EDK2.
- **Items:** none. The format that holds the signature shows the result and the signer in its info.
- **Used by:** [FMP capsules](uefi_fmp_capsule.md), [Aptio capsules](../ami/ami_capsule_header.md),
  [Secure Boot keys](uefi_secure_boot_keys.md), [FASR manifests](../misc/fasr_manifest.md) and
  [PPAM manifests](../intel/intel_ppam.md), whose signature holds the manifest.

## Example

The lines in the info of an FMP payload:

```
Certificate type: PKCS#7
Signer: TestCert
Issuer: TestSub
Root certificate: not in the signature
Signature: valid
```

The lines about a signer whose issuers have their certificates in the signature:

```
Signer: Test Signer
Issuer: Test Middle CA
Issuer: Test Root CA
Certificates: valid
```

## Layout

The certificate holds a SignedData structure, bare or as the content of a ContentInfo of type 1.2.840.113549.1.7.2.
Only these fields are read:

| Field | What |
|-------|------|
| content | the type of the signed data, and in its first optional field an OCTET STRING with the data, when the signature holds it |
| certificates | X.509 certificates, one of which is the signer's |
| signerInfos | one SignerInfo |

| Field of SignerInfo | What |
|---------------------|------|
| sid | the issuer and serial number of the signer's certificate |
| digestAlgorithm | SHA-256 or SHA-384 |
| signedAttrs | optional; the attribute 1.2.840.113549.1.9.4 holds the hash of the data |
| signatureAlgorithm | rsaEncryption, 1.2.840.113549.1.1.1, or with a SHA-384 digestAlgorithm also sha384WithRSAEncryption, 1.2.840.113549.1.1.12 |
| signature | PKCS#1 v1.5, as long as the key's modulus |

## The signature

- **The data:** kept apart from the signature, or the value of the OCTET STRING in its content. The caller says which
  it expects.
- **Without attributes:** the signature covers the data.
- **With attributes:** the hash in their attribute 1.2.840.113549.1.9.4 must be the hash of the data, and the signature
  covers the DER of the attributes. They are signed as a SET, with the tag 31h, though SignerInfo tags them A0h as its
  first optional field.
- **Key:** the RSA key in the signer's certificate, which the issuer and serial number in `sid` find.
- **Results:** valid; invalid, when the hash among the attributes is that of other data, or the signature doesn't
  verify with the key; not verified, with the reason, in every other case: DER that can't be read, the data inside the
  signature where it should be kept apart or the other way around, several signers or none, a signer named by the
  identifier of its key, its certificate missing, another hash, another signature algorithm, attributes without the
  hash of the data, a key that isn't RSA, or a key the RSA code doesn't support.

## The certificates

The name of a certificate is the common name in it. Without one the info shows the unit, and else the organization.

The signer's certificate names its issuer, whose certificate can be in the signature too, in any order. Each issuer is
followed to the next one, up to a certificate that names itself, the root, or to an issuer without a certificate here.

- **Certificates:** valid when each one is signed by the next one, with PKCS#1 v1.5 and SHA-256 or SHA-384, with
  RSASSA-PSS and SHA-256, or with ECDSA on P-384 and SHA-384. Another kind isn't verified. Of several certificates with
  the issuer's name, the one that signed counts.
- **Root certificate:** "not in the signature" when the last issuer has no certificate here.
- **At most `MAX_CERTIFICATES` (8)** of the certificates are read, besides the one of the signer. When there are more and the issuers
  end without a root, the root can be among them, and the certificates are "not verified, there are too many".

## Decisions

- **No root is trusted, and the result of the signature doesn't depend on the certificates.** The firmware compares the
  signer or one of its issuers with keys of its own, which the signature doesn't name.
- **Invalid certificates have no message.** The firmware can trust the signer itself, and then never looks at the others.
- **Only what real images use is verified.** The known signatures of capsules have a single signer named by
  issuer and serial number, an RSA key of 2048 or 4096 bits, and SHA-256 or SHA-384, with attributes or without. Other
  shapes are "not verified" until an image uses them.
- **The DER reader is strict where it costs nothing.** An element must lie in the one around it, its tag must fit in a
  byte, and its length must be definite and fit in 4 bytes. Bytes behind the SignedData structure are left alone.
- **At most `MAX_VERIFIED_SIGNATURES` (128) signatures** of an image are verified, as each can have a key of its own and
  a certificate for each step. The rest are "not verified, the image has too many signatures".

## Not done yet

- The signer's key isn't compared with leaked keys.
- Signed GUIDed sections hold the same certificate and don't use this code yet.

## For the image builder

A changed image needs a new signature, which only the holder of the signer's private key can make. The certificates
can stay as they are.
