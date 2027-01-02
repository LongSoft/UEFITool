# Insyde FDC store

A copy of the settings that Insyde H2O firmware was delivered with. It has the stores of an NVRAM volume behind the header
of that volume.

- **Code:** `insyde_fdc.h` has the structure, `insyde_fdc.cpp` the parser, `insyde_fdc_tests.cpp` the tests.
- **Items:** one item for the store, with the variable stores in it below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `FdcStore` | | FDC store |

## Where it is

In an NVRAM volume behind the other stores, or between the volumes of an image.

## Example

```
Name                                      Type         Subtype    Text
Insyde FDC store                          FDC store
  VSS store                               VSS store
    8BE4DF61-93CA-11D2-AA0D-00E098032B8C  VSS entry    Auth       PK
```

## Layout

`INSYDE_FDC_STORE_HEADER` has the signature `_FDC`, the size of the store, and the header of the volume it was copied from.

A variable store keeps the size it has in that volume, which can be larger than the FDC store. It is as large as the rest
of the FDC store then.

## How it is found

By the signature `_FDC`, when the header of a volume follows where the structure has it. Between the volumes of an image,
the whole store has to fit as well.

## What is verified

Nothing. The store has no checksum, and the one of the volume's header in it isn't compared.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| FDC-001 | error | Insyde FDC store candidate at offset ... can't be parsed: its size ... is too small | its bytes are part of the padding around it |
| FDC-002 | error | Insyde FDC store at offset ... is cut at the end of the volume: its size is ... bytes, ... fit | the item ends where the volume does |

They are for stores in NVRAM volumes. Elsewhere, a store with a wrong size is part of the padding around it without a
message.

## Decisions

- **The header of the volume stays a part of the store's header.** There is no volume behind it, only its stores.
- **A store in an NVRAM volume may run past the end of the volume,** and is cut there. Elsewhere nothing tells its end.
