# Intel PFR blocks

Signed blocks of Intel's platform firmware resilience (PFR). A controller on the board verifies the flash
with them before the platform starts, and restores it from a backup when that fails.

- **Code:** `intel_pfr.h` has the structures with all their fields, `intel_pfr.cpp` the parser and the
  verification, `intel_pfr_tests.cpp` the tests.
- **Items:** a block. A manifest has a child item for each of its definitions or measurements, and an update capsule
  the manifests and the [pages](intel_pfr_update.md) in it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `PfrBlock` | `PlatformManifestPfrBlock` | PFR block, Platform firmware manifest |
| | `VolumeManifestPfrBlock` | PFR block, Firmware volume manifest |
| | `UpdateCapsulePfrBlock` | PFR block, PCH update capsule |
| | `AttestationManifestPfrBlock` | PFR block, Attestation firmware manifest |
| | `ControllerCapsulePfrBlock` | PFR block, Controller update capsule |
| | `BmcManifestPfrBlock` | PFR block, BMC firmware manifest |
| | `BmcCapsulePfrBlock` | PFR block, BMC update capsule |
| | `UnknownPfrBlock` | PFR block, Unknown |
| `PfrBlockEntry` | `DefinitionPfrBlockEntry` | PFR block entry, Definition |
| | `MeasurementPfrBlockEntry` | PFR block entry, Measurement |

## Where it is

- **In a flash image:** in a region of its own. The manifests follow each other there, each at the start of a
  page of `PFR_BLOCK_ALIGNMENT` (1000h) bytes. An update capsule can lie further up.
- **In a vendor's update file:** around the firmware of a controller, at any offset.

## Example

```
Name                                      Type             Subtype
Intel PFR block                           PFR block        Platform firmware manifest
    Flash range                           PFR block entry  Definition
    Flash range                           PFR block entry  Definition
    SMBus rule                            PFR block entry  Definition
    Firmware volume manifest address      PFR block entry  Definition
    Attestation firmware manifest address PFR block entry  Definition
    Padding                               Padding          Empty (FFh)
Intel PFR block                           PFR block        Firmware volume manifest
    Firmware volume capabilities          PFR block entry  Definition
    Flash range                           PFR block entry  Definition
    Padding                               Padding          Empty (FFh)
Intel PFR block                           PFR block        Attestation firmware manifest
    Mutable firmware                      PFR block entry  Measurement
    Hardware configuration                PFR block entry  Measurement
    Measurement manifest                  PFR block entry  Measurement
    Padding                               Padding          Empty (FFh)
Intel PFR block                           PFR block        PCH update capsule
    Intel PFR block                       PFR block        Platform firmware manifest
    Intel PFR block                       PFR block        Firmware volume manifest
    Update pages                          PFR block entry  Update pages
```

The info of the first block:

```
Content: Platform firmware manifest
Content type: 1h
Content SHA-256 hash: not set
Content SHA-384 hash: valid
SVN: 1
Revision: 1.0
Range count: 2
Signature: valid
Flash ranges: valid
Root key hash: valid
```

The info of its first flash range:

```
Range offset: 1000h
Range size: 2000h (8192)
Protection: 1Dh (read, recovery 1, recovery 2, recovery 3)
SHA-384 hash: 0123456789ABCDEF...
Hash: valid
```

The keys and signatures are in the Security tab. A key that several blocks share is shown once there.

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `PFR_BLOCK_HEADER` (80h bytes) | `PFR_BLOCK_SIGNATURE` (B6EAFD19h), size, type and hashes |
| `PFR_BLOCK_KEYS_OFFSET` (80h) | `PFR_BLOCK_KEYS` (1E4h bytes) | `PFR_BLOCK_KEYS_SIGNATURE` (F27F28D7h), keys |
| `PFR_BLOCK_CONTENT_OFFSET` (400h) | | the content |

`PFR_BLOCK_KEYS` has the root key, the signing key and the signatures made with them. Each part starts with a
tag: `PFR_ROOT_KEY_TAG` (A757A046h), `PFR_SIGNING_KEY_TAG` (14711C2Fh) and `PFR_HEADER_SIGNATURE_TAG`
(15364367h). The curve of a key is `PFR_CURVE_P256` (C7B88C74h) or `PFR_CURVE_P384` (08F07B47h).

| Type of the content | What | Child items |
|---------------------|------|-------------|
| `PFR_CONTENT_CONTROLLER_CAPSULE` (0) | firmware for the controller that verifies the flash | what the raw area search finds |
| `PFR_CONTENT_PCH_MANIFEST` (1) | a manifest | one for each definition |
| `PFR_CONTENT_PCH_UPDATE_CAPSULE` (2) | an update capsule for the flash of the chipset | the manifests and the pages |
| `PFR_CONTENT_BMC_MANIFEST` (3) | the manifest of the flash of the BMC | what the raw area search finds |
| `PFR_CONTENT_BMC_UPDATE_CAPSULE` (4) | an update capsule for the flash of the BMC | the manifest and the pages |
| `PFR_CONTENT_ATTESTATION_MANIFEST` (6) | what a device has to answer with | one for each measurement |
| other | something unknown | what the raw area search finds |

An update capsule starts with a copy of every manifest, each at the start of a page. The [pages](intel_pfr_update.md)
follow the last one at once.

A manifest is a `PFR_MANIFEST_HEADER` (20h bytes) and then definitions, up to an FFh. Its signature tells whose
manifest it is: `PFR_PLATFORM_MANIFEST_SIGNATURE` (02B3CE1Dh) is the platform's, `PFR_VOLUME_MANIFEST_SIGNATURE`
(A8E7C2D4h) that of a firmware volume. A "firmware volume" of PFR is a part of the flash that is updated on its
own, not a UEFI volume.

| Definition | Structure | What |
|------------|-----------|------|
| `PFR_DEFINITION_RANGE` (1) | `PFR_RANGE_DEFINITION` (10h bytes) | a range of the flash and who may change it |
| `PFR_DEFINITION_SMBUS_RULE` (2) | `PFR_SMBUS_RULE` (28h bytes) | the commands a device on a bus gets |
| `PFR_DEFINITION_VOLUME_ADDRESS` (3) | `PFR_VOLUME_ADDRESS` (Ch bytes) | address of a firmware volume's manifest |
| `PFR_DEFINITION_VOLUME_CAPABILITIES` (4) | `PFR_VOLUME_CAPABILITIES` (40h bytes) | version and layout of a firmware volume |
| `PFR_DEFINITION_ATTESTATION_ADDRESS` (5) | `PFR_ATTESTATION_ADDRESS` (38h bytes) | address of the attestation manifest |

The hashes of a range follow its definition, if it has any: `PFR_RANGE_HASH_SHA256` (bit 0, 20h bytes), then
`PFR_RANGE_HASH_SHA384` (bit 1, 30h bytes). The protection of a range is a byte of flags:

| Bit | Meaning | Shown as |
|-----|---------|----------|
| 0 | the platform may read the range | read |
| 1 | the platform may write the range | write |
| 2, 3, 4 | the first, second or third recovery attempt restores the range | recovery 1, recovery 2, recovery 3 |
| 5, 6 | not seen in use | unknown, with the value |
| 7 | used, but not known, see below | unknown 80h |

### Attestation manifest

The platform asks a device, such as the security controller of the processor, what firmware it runs. This
manifest says what the device has to answer. It has four parts:

| Part | Size | What |
|------|------|------|
| `PFR_ATTESTATION_MANIFEST` | BCh | the device, its bus and address, and its public key if it has one |
| certificate data | `CertificateSize` | an extension that the certificate of the device has to hold |
| number of measurements | 4 | only the first byte counts |
| measurements | | `PFR_MEASUREMENT` (8 bytes) and its values, one after another |

- **Certificate data:** an ASN.1 structure that TCG defined for DICE (TCB info, 2.23.133.5.4.1). Its vendor, model,
  version, SVN and the hash of the firmware are in the info of the block.
- **Measurements:** their kinds are those of DMTF's SPDM. With `PFR_MEASUREMENT_RAW_DATA` (80h) set, the value is
  the data itself, otherwise its hash. If a measurement has several values, the device can answer with any of them.

| Kind | Name of the item |
|------|------------------|
| 0 | Immutable ROM |
| 1 | Mutable firmware |
| 2 | Hardware configuration |
| 3 | Firmware configuration |
| 4 | Measurement manifest |
| 5, 6, 7 | Device mode, Firmware version, Firmware SVN |

## How it is found

The raw area search finds a block by `PFR_BLOCK_SIGNATURE` (B6EAFD19h). `pfrBlockSize` then wants
`PFR_BLOCK_KEYS_SIGNATURE` (F27F28D7h) at 80h, and a content that isn't empty and fits into the data.

## What is verified

1. **Content hashes:** the content against the SHA-256 and the SHA-384 hash in the header. A hash that is zero is
   "not set". Blocks with P-384 keys have no SHA-256 hash, those with P-256 keys have both.
2. **Signatures:** the root key signs the signing key, and the signing key signs the header. P-256 and P-384.
3. **Flash ranges:** each range that has a hash against the flash. The items in such a range show as covered.
   If the content hash and both signatures are valid, the items count as signed, as the signed content has the
   hashes. The ranges of the manifests in an update capsule are verified in the flash image that the update writes,
   and cover nothing of the opened image.
4. **Root key:** the image can tell in two ways if the platform trusts it.
   - The key manifest of Boot Guard can have a hash with the usage 10h (PFR root key). It is the SHA-384 hash of
     both numbers of a P-384 key, each in little-endian order.
   - A controller has the SHA-256 hash of the key built into its firmware, at no fixed location. The info of the
     block says which firmware in the image has it.

The content hashes are verified while parsing, the others once the whole image is parsed (`verifyPfrBlocks` and
`verifyPfrRootKeys`).

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| PFR-001 | error | Content hash of the Intel PFR block is invalid | the content was changed after signing |
| PFR-002 | error | Intel PFR block has no content hash | both hashes are zero, so nothing protects the content |
| PFR-003 | error | Signature of the signing key in the Intel PFR block is invalid | the root key didn't sign this key |
| PFR-004 | error | Signature of the Intel PFR block header is invalid | the header or its signature was changed |
| PFR-005 | error | The root key of the Intel PFR block doesn't match its hash in the Boot Guard key manifest | the platform doesn't trust this key |
| PFR-006 | error | Flash range ... in the Intel PFR block has an invalid hash | the flash isn't what the manifest says |
| PFR-007 | error | Definition of type ... in the Intel PFR manifest can't be read | its type is new, or it doesn't fit |
| PFR-008 | error | Intel PFR attestation manifest can't be read | its layout is new, or it doesn't fit |
| PFR-009 | warning | Flash ranges of the Intel PFR manifests are not verified | the image doesn't hold them, the start of the flash isn't known, or there is too much to hash |
| PFR-010 | error | Pages of the Intel PFR update capsule can't be read | their layout is new, or they don't fit |

The three "can't be read" messages ask for a report with the image, because it can show something new. A single
range that can't be verified says why in its info, and has no message.

## Decisions

| What we do | Why |
|------------|-----|
| A block can start anywhere, not only at a page | in update files it does |
| A range with both hashes is verified with SHA-384 | it is the stronger one |
| No line about the root key if no firmware in the image has its hash | the firmware can be elsewhere |
| A root key that isn't P-384, or has another hash, is "not verified" | how such a hash is made isn't known |
| Without a flash descriptor, the manifests tell where the flash starts | the platform's names the places of the others |
| The flash start isn't known if the manifests don't agree on it | a wrong one would call genuine ranges invalid |
| The items in a range with a wrong hash show as covered too, with the result invalid | the controller watches it all the same |
| Each definition is an item | each has fields of its own, and each range a result of its own |
| An attestation manifest is read only with a P-384 key | only the size that this key takes is known |
| The hash of the firmware in it is shown, but not verified | what exactly it covers isn't known |
| A definition of an unknown type ends the list, with an error | without its size, the next one can't be found |
| The blank rest of the last page is the block's alignment bytes | the size in the header leaves it out |
| An update capsule whose pages can't be read stays whole | pages are left out of it, so a volume found in it would have holes |
| The manifests in an update capsule don't tell where the flash starts | they aren't at the places that they have in the flash |
| A range in an update capsule isn't verified if a page of it is left alone | the capsule doesn't tell what that page holds |
| In decompressed data, only the content hash is verified | the controller reads the flash |
| At most `MAX_PFR_DEFINITIONS` (256) definitions of a manifest are read | damaged data must not take forever |
| At most `MAX_VERIFIED_PFR_BLOCKS` (32) blocks are verified | the same |
| The bytes hashed count for the one limit of all formats, `MAX_HASHED_IMAGE_SIZES`, and the flash put together from the pages counts for that of unpacked data | the same |
| A flash of more than `MAX_HASHED_IMAGE_SIZES` (16) times the size of the opened image isn't put together, which its info says | the same |

## Not known

- **Bit 7 of the protection** of a range. It is set in the writable ranges that an update capsule writes as well:
  the flash descriptor, the data of the board and the settings. The writable ranges that an update leaves alone,
  such as the one for the TPM, don't have it, and neither do the read-only ones. So it probably tells the
  controller to update a range although the platform may have changed it.
- **The rule number** of an SMBus rule, shown as a number.

## For the image builder

What a changed byte in a range with a hash leads to:

```
range -> its hash in the manifest -> content hashes in the header -> signature of the header
```

- The last step needs the private signing key. Without it, such a range can't be changed.
- The manifests can't be moved in the flash. The platform manifest says where each of the others lies, in its
  definitions of type 3 (volume manifests) and type 5 (attestation manifests). With a manifest at another place,
  the platform manifest would have to be changed and signed again.
- An update capsule holds copies of the manifests and of the flash, so any change makes it out of date.
- **Records:** each range with a hash has an `INTEGRITY_RECORD` with the mechanism `IntegrityMechanisms::PfrRanges` (17),
  and a `SIGNATURE_BLOCK_RECORD` with the place of its definition and hash. The content hashes and the signatures have
  records of both kinds too. The places of the other manifests have none yet.
