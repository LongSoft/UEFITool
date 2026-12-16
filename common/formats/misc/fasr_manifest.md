# FASR manifests

FASR (Firmware Attack Surface Reduction) lets a Windows PC start with a small signed part of its firmware. The manifest
says which events this part measures, and which values the PCRs of the TPM have afterwards (tag `_FSRCRT_`).

- **Code:** `fasr_manifest.h` has the structures with all their fields, `fasr_manifest.cpp` the parser,
  `fasr_manifest_tests.cpp` the tests.
- **Items:** one item for each manifest, without children. The FIT entry that leads to the first one shows how many
  there are, the Security tab shows the events and PCR values.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `FasrManifest` | | FASR manifest |

## Where it is

In a raw area of the flash, where a FIT entry of the platform manufacturer leads to it. The types of these entries tell
nothing, so the signature of the manifest does. Several manifests can follow each other.

## Example

```
Name            Type
FASR manifest   FASR manifest
FASR manifest   FASR manifest
```

The info of a manifest:

```
Version: 100h
Build time: 2024-08-16 00:37:32
Event count: 10
PCR count: 2
PCR values: valid
Signature size: 1109h
Signer: Project Mu Certified Boot Signer
Signature: valid
```

The info of the FIT entry, behind the fields of the entry itself:

```
Local offset: 00000000h
Manifests: 2
```

The Security tab, with shortened hashes:

```
FASR manifest found at base 5C0000h
Version: 100h
Build time: 2024-08-16 00:37:32
PCR0 (SHA256): 9D46..., matches its events
Event 0: PCR0, EV_NO_ACTION, SHA256: 0000..., StartupLocality 3
Event 1: PCR0, EV_S_CRTM_VERSION, SHA256: 1111..., v1
Signature size: 1109h
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `FASR_MANIFEST_HEADER` | signature, version, build time, offsets and counts |
| `PcrOffset` | `FASR_PCR_VALUE`, for each PCR | the value behind all events |
| `EventOffset` | `FASR_EVENT_HEADER`, for each event | PCR, type and algorithm, then the hash, the size of the data and the data |
| `SignatureOffset` | | the size of the signature as a UINT32, then the signature |

The records are those of a TPM's event log, with one SHA-256 hash each. The data of an event is often a string that
names what it measures.

## How it is found

By its signature. The size of the manifest follows from the place and the size of its signature, and has to fit in the
data.

## What is verified

The PCR values. Each PCR starts with zeros, and the hash of an event extends it: SHA-256 of the old value and the hash.
Events of the type `EV_NO_ACTION` extend nothing. One of them, `StartupLocality`, sets the last byte of the value that
PCR0 starts with.

The signature: a PKCS#7 SignedData over the manifest up to `SignatureOffset`. The info names the signer and says
whether the signature is valid, or why it isn't verified.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| FASR-001 | error | FASR manifest at ... doesn't fit in its item | it is damaged and has no item of its own |
| FASR-002 | error | Event ... of the FASR manifest at ... doesn't fit in it | the manifest is damaged, or has more than 1024 events |
| FASR-003 | error | Event ... of the FASR manifest at ... has hashes other than one SHA-256 | its size isn't known, so nothing behind it can be read |
| FASR-005 | error | PCR value ... of the FASR manifest at ... doesn't fit in it | the manifest is damaged, or has more values than the 24 PCRs of a TPM |
| FASR-006 | error | PCR value ... of the FASR manifest at ... has hashes other than one SHA-256 | as for FASR-003 |
| FASR-007 | error | PCR... of the FASR manifest at ... differs from the value its events give | one of them was changed |

## Not done yet

- The hashes of the events aren't compared with the parts of the image that they measure.

## For the image builder

A change in a measured part needs other hashes and a new signature. So without the private key nothing in these parts
can be changed.
