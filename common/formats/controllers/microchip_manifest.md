# Directory, manifest and BIOS version for a Microchip controller

Some Microchip embedded controllers verify parts of the flash before the platform starts. Next to their firmware
lies a directory (tag `NFHM`) that leads to it, and a manifest (tag `OPFN`) that lists the parts to verify. The
version of the BIOS stands in a page of its own for them (tag `SGVI`).

- **Code:** `microchip_manifest.h` has the structures with all their fields, `microchip_manifest.cpp` the parser
  and the verification, `microchip_manifest_tests.cpp` the tests.
- **Items:** a directory with an item for each entry, a manifest with an item for each list of ranges, and a page
  with the BIOS version.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `ControllerDirectory` | `MicrochipControllerTable` | Controller directory, Microchip |
| `ControllerDirectoryEntry` | `MicrochipControllerTable` | Controller directory entry, Microchip |
| `ControllerManifest` | `MicrochipControllerTable` | Controller manifest, Microchip |
| `ControllerRangeList` | `MicrochipControllerTable` | Controller range list, Microchip |
| `ControllerBiosVersion` | `MicrochipControllerTable` | Controller BIOS version, Microchip |

## Where it is

In a flash image, around two Intel PFR blocks (see `../intel/intel_pfr.md`):

```
NFHM directory
Intel PFR block            with two copies of the controller's firmware
NFHM directory             a copy of the first one
Intel PFR block            with the OPFN manifest
```

The directory is the start of an update that waits in the flash for the controller, which runs from a flash of
its own. So an image can lack the update and still have the page with the BIOS version. That page lies further up,
between volumes, at an address that is built into the firmware of the controller.

## Example

```
Name                                Type                        Subtype
NFHM directory                      Controller directory        Microchip
    Main firmware                   Controller directory entry  Microchip
    Backup firmware                 Controller directory entry  Microchip
    Manifest                        Controller directory entry  Microchip
Intel PFR block                     PFR block                   Unknown
    OPFN manifest                   Controller manifest         Microchip
        Flash ranges                Controller range list       Microchip
        Flash ranges                Controller range list       Microchip
SGVI BIOS version                   Controller BIOS version     Microchip
```

The info of the first directory entry:

```
Data offset: 440h
Data size: 40000h (262144)
PFR header offset: 40h
PFR header size: 400h (1024)
```

The info of the manifest:

```
Revision: 101h
Range lists: 2
```

The info of the first list:

```
Ranges: 2
Range 1: 01C00000h-01C9FFFFh
Range 2: 01E60000h-01FFFFFFh
Signature method: 02h (RSA, SHA-256, PKCS#1)
Signature location: 01110100h-011101FFh
Key: RSA, 2048 bits
Signature: valid
```

The key and the signature are in the Security tab.

The info of a BIOS version, whose text is the version too:

```
BIOS version: A01XYZ.123.250131.07
Rollback version: 7
Build time: 14:25:36
```

## Layout

**Directory,** 40h bytes, all numbers big-endian:

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `CONTROLLER_DIRECTORY_HEADER` (10h bytes) | `CONTROLLER_DIRECTORY_SIGNATURE` (`NFHM`), version 1, major and minor version of the firmware |
| 10h | 3 times `CONTROLLER_DIRECTORY_ENTRY` (10h bytes) | offset and size of the data, and of the PFR header for it |

The offsets count from the start of the first directory, in its copy too. The first two entries lead to the
copies of the firmware, for the main and the backup region of the controller's own flash, the third to the
manifest. The PFR header is the signed part in front of the content of the Intel PFR block that the data lies in.
Both copies of the firmware lie in one block, so they have the same header. The entry of the manifest has zeros
there, although the manifest lies in such a block too.

The tag says what the update has in it. Only `NFHM` is known from real images, so the parser reads no other:

| Tag | Firmware | Manifest | OTP data | Cancels a key |
|-----|----------|----------|----------|---------------|
| `NFSA` | yes | | | |
| `NFMD` | | yes | | |
| `NFHM` | yes | yes | | |
| `NFKC` | | | | yes |
| `NOTP` | | | yes | |
| `NFHO` | yes | | yes | |
| `NFMO` | | yes | yes | |
| `NHMO` | yes | yes | yes | |

**Manifest,** all numbers little-endian:

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `CONTROLLER_MANIFEST_HEADER` (20h bytes) | `CONTROLLER_MANIFEST_SIGNATURE` (`OPFN`), revision and size of the manifest |
| 20h | lists, one after another | |

**List of ranges:**

| Part | Size | What |
|------|------|------|
| `CONTROLLER_RANGE_LIST_HEADER` | 14h | `CONTROLLER_RANGE_LIST_MARKER` (F701h), end, signature, number of ranges |
| first bytes | 4 for each range | where the ranges start in the flash |
| last bytes | 4 for each range | where they end, with this byte |
| key | 10Eh or nothing | an RSA-2048 public key in DER, as PKCS#1 has it |

The end of every list counts from offset `CONTROLLER_RANGE_LIST_END_OFFSET` (22h) of the manifest. The header has
the location of the signature in the flash, and a byte that says how the signature is made:

| Bits | What | Values |
|------|------|--------|
| 0 to 3 | kind | `CONTROLLER_SIGNATURE_NONE` (0), `CONTROLLER_SIGNATURE_RSA` (2) |
| 4 to 6 | hash | 0 is SHA-256 |
| 7 | padding | 0 is PKCS#1 v1.5 |

The controller takes SHA-256 and PKCS#1 for every other hash and padding too.

**BIOS version,** a page of `CONTROLLER_BIOS_VERSION_PAGE_SIZE` (1000h) bytes, zeros behind the header:

| Offset | Size | What |
|--------|------|------|
| 0 | 4 | `CONTROLLER_BIOS_VERSION_SIGNATURE` (`SGVI`) |
| 4 | 15h | the version as text, with a zero at its end |
| 19h | 7 | the build time, six digits and a zero |

The controller takes the two digits behind the dot at offset `CONTROLLER_ROLLBACK_VERSION_DOT` (17) of the
version as the number that must not go back.

## How it is found

The raw area search finds them by their tags.
- `controllerDirectorySize` wants version 1, and entries with data behind the directory.
- `controllerManifestSize` wants lists that start with the marker and fill the manifest exactly.
- `controllerBiosVersionSize` wants a version of printable characters, six digits, and a whole page.

## What is verified

**The signature of a list with a key:** RSA with PKCS#1 v1.5 padding and SHA-256, over the bytes of all ranges in
the order of the list. The signature isn't in the manifest, but at the location in the flash that the list names.
There, a file of the BIOS holds a copy of the header of AMI's signed capsule (`APTIO_SIGNED_CAPSULE_GUID`), and the
signature is the one in its certificate. The key in the list is the key of this certificate too.

It is verified once the address of the image is known (`verifyControllerManifests`).

The controller trusts the key because of the Intel PFR block that holds the manifest: the hash of the root key is
built into its firmware, the root key signs the signing key, and that signs the block. The info of the block says
if the firmware in the image has this hash. The controller doesn't verify a list without a key either.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| MCHP-001 | error | The signature of the flash ranges in the OPFN manifest is invalid | a range or the signature was changed |

A signature that can't be verified says why in the info of its list, and has no message.

## Decisions

| What we do | Why |
|------------|-----|
| The ranges are lines in the info, not items | all starts come first and then all ends, so no range has bytes of its own |
| Without a flash descriptor, the flash ends at 4 GB | that is where the processor starts |
| The size of the flash comes from the end of the last range | the manifest doesn't state it, and the ranges reach up to the end |
| A size that isn't a power of two is "not known" | then the last range ends somewhere else |
| The ranges of the list without a key aren't verified here | [AMI's hashed ROM layout](../ami/ami_hashed_rom_layout.md) in the image has hashes of them |
| The key is shown, but not judged | the signature of the Intel PFR block around the manifest covers it, and that is verified there |
| At most `MAX_VERIFIED_CONTROLLER_MANIFESTS` (16) manifests are verified | damaged data must not take forever |
| The bytes hashed count for the one limit of all formats, `MAX_HASHED_IMAGE_SIZES`, and the parts that one hash joins have at most `MAX_JOINED_SIZE` bytes | the same |

## Not done yet

- **The locations in the directory** aren't compared with what lies there.
- **The other tags of the directory.** They are waiting for an image that has one.

## Not known

- **What the letters of the directory tags stand for.** The contents fit H for the firmware, M for the manifest
  and O for OTP, but nothing says so.
- **What `SGVI` stands for.** The messages of the firmware call the page "Gvi" and never spell it out. The content
  fits "version info" for the last two letters.
- **Whose format it is.** The chip and the header of its firmware (`PHCM`) are Microchip's. The firmware calls
  itself NIGHTFURY, and `OPFN` read backwards is `NFPO`, so both tables probably belong to that software.
- **What the list without a key is for.** The controller skips it.
- **The location of the signature in the list without a key.** It is the same one as in the list with the key,
  but the signature doesn't cover the ranges of this list.
- **The bytes behind the revision of the manifest:** 01 00, and then 16 that look like a placeholder.

## For the image builder

```
range -> signature in the flash -> private key
```

- A range of the list with a key can't be changed without the private key.
- The signature itself lies in a range of the other list, so a new signature changes the hash of that range too.
- **Records:** each range with a verified signature has an `INTEGRITY_RECORD` with the mechanism
  `IntegrityMechanisms::ControllerRanges` (18). The ranges of the list without a key have none.
