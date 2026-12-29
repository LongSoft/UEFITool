# VSS and VSS2 stores

EDK2's stores of UEFI variables. Most firmware that doesn't use AMI's NVAR stores has them.

- **Code:** `uefi_vss.h` has the structures, `uefi_vss.cpp` the parser, `uefi_vss_tests.cpp` the tests.
- **Items:** one item for the store and one for every variable, with the free space behind them.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `VssStore` | | VSS store |
| `Vss2Store` | | VSS2 store |
| `VssEntry` | `StandardVssEntry` | VSS entry, Standard |
| `VssEntry` | `AuthVssEntry` | VSS entry, Auth |
| `VssEntry` | `AppleVssEntry` | VSS entry, Apple |
| `VssEntry` | `IntelVssEntry` | VSS entry, Intel |
| `VssEntry` | `InvalidVssEntry` | VSS entry, Invalid: a variable that was deleted or not written in full |

## Where they are

- In an NVRAM volume, where the first one is right behind the volume's header.
- In an [FDC store](../insyde/insyde_fdc.md) and an [NSDB store](uefi_nsdb.md), which are copies of such stores.
- Between the volumes of an image and in raw files, with the default settings.

## Example

```
Name                                    Type         Subtype   Text
VSS2 store                              VSS2 store
  8BE4DF61-93CA-11D2-AA0D-00E098032B8C  VSS entry    Auth      PK
  Invalid                               VSS entry    Invalid
  Free space                            Free space
```

## Layout

| | VSS store | VSS2 store |
|-|-----------|------------|
| Starts with | `$VSS`, or Apple's `$SVS` and `$NSS` | one of three GUIDs |
| Header | `VSS_VARIABLE_STORE_HEADER` | `VSS2_VARIABLE_STORE_HEADER` |
| Variables | right behind each other | aligned to 4 bytes of their address, but not in all stores with default settings |

[Default settings](uefi_default_settings.md) have a VSS2 store that starts 2 bytes off such an address. Two zeros align
its first variable, and belong to the header of the item.

The fields behind the signature are the same. Variables follow the header, and each starts with the bytes `AA 55`. The
first one without them ends the variables.

## Kinds of variables

The header of a variable doesn't say which kind it is. These are tried in this order:

| Structure | Subtype | What tells it |
|-----------|---------|---------------|
| `VSS_INTEL_VARIABLE_HEADER` | Intel | state FCh or F8h, only in VSS stores |
| `VSS_AUTH_VARIABLE_HEADER` | Auth | an attribute for authenticated or append writes, or sizes that can't be ones |
| `VSS_APPLE_VARIABLE_HEADER` | Apple | attribute `NVRAM_VSS_VARIABLE_APPLE_DATA_CHECKSUM`, only in VSS stores |
| `VSS_VARIABLE_HEADER` | Standard | everything else |

An authenticated variable has its monotonic counter where the others have their sizes. A counter of zero, or one that
was never written, tells it when the attributes don't.

## Size of the store

- A store in an NVRAM volume can have a size of FFFFFFFFh, which was never written. It ends with the blank bytes behind
  its last variable then. Without a variable it is an unused store, and stays a part of the padding around it.
- A store that was copied into an FDC store keeps the size it had, which can be larger than the FDC store. It is as
  large as the rest of the FDC store then.

## Trailer

Stores with default settings can end in a block of 14 bytes with the signature `$EVS`. It is the tail of the store's
item. The upper half of `Reserved1` in the header is its size then. The info of the store shows the ID of the board the
settings are for, and which set of defaults it is.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| VSS-001 | error | ... store candidate at offset ... can't be parsed: its size ... | its bytes are part of the padding around it |
| VSS-002 | error | ... store candidate at offset ... can't be parsed: its size was never written, and its entry at offset ... doesn't fit in the volume | nothing says where the store ends |
| VSS-005 | error | VSS entry at offset ... doesn't fit in its store | the rest of the store is a padding |
| VSS-006 | error | VSS entry data checksum is invalid | the data of an Apple variable were damaged. Many deleted ones have a wrong checksum too, which only their info says |

The first two are for stores in NVRAM volumes. Elsewhere, only a store with a size that fits and a variable right behind
its header is one, and everything else has no message.
