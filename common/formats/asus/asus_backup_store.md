# ASUS backup store

A block of the flash in which ASUS keeps what belongs to a single board, such as its serial numbers and network
addresses (tag `ASUSBKP$`).

- **Code:** `asus_backup_store.h` has the signature and the size, `asus_backup_store.cpp` the parser,
  `asus_backup_store_tests.cpp` the tests.
- **Items:** one item for the store, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `VendorData` | `AsusVendorData` | Vendor data, ASUS |

## Where it is

Mostly once in an image, between the volumes of the BIOS. It can also lie in the BIOS NV storage of an AMD image, or
in a partition of the ME that holds data of the BIOS.

## Example

```
Name                  Type          Subtype
ASUS backup store     Vendor data   ASUS
```

## Layout

| Offset | What |
|--------|------|
| 0 | `ASUS_BACKUP_SIGNATURE` and `ASUS_BACKUP_SIGNATURE2` |
| 8 | the data of the board |

## How it is found

By both signatures at any offset of a raw area. The store doesn't state its size, so it takes one block of the flash,
`ASUS_BACKUP_SIZE` (1000h).

## What is verified

Nothing.

## Messages

None.

## Decisions

- **Nothing from the store is shown**, not even its layout here, because it tells one machine and its owner from all
  others. Texts and reports of images are often published.

## Not done yet

Nothing, on purpose.

## Not known

Nothing that matters for the tree.

## For the image builder

The store stays as it is. An image for another board must keep the store of that board.
