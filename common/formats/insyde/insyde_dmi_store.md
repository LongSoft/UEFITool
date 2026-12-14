# Insyde DMI store

The fields of the SMBIOS tables that were changed for one machine, such as its serial numbers, its UUID and the name
of the product (tag `$DMI`). The BIOS puts them in place of the values it was built with.

- **Code:** `insyde_dmi_store.h` has the structures with all their fields, `insyde_dmi_store.cpp` the parser,
  `insyde_dmi_store_tests.cpp` the tests.
- **Items:** a table with an item for each record. A padding holds the blank rest.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `DirectoryTable` | `InsydeDmiStore` | Table, Insyde DMI records |
| `DirectoryTableEntry` | `InsydeDmiStore` | Table entry, Insyde DMI records |

## Where it is

Mostly once in an image, between the volumes of the BIOS. It can also lie in an NVRAM volume, in Fujitsu's packed
data, in the BIOS NV storage of an AMD image, or in the partition of the ME that holds the NVRAM of the BIOS.

## Example

```
Name                       Type          Subtype
Insyde DMI store           Table         Insyde DMI records
    System serial number   Table entry   Insyde DMI records
    System serial number   Table entry   Insyde DMI records
    OEM string             Table entry   Insyde DMI records
    Padding                Padding       Empty (FFh)
```

The info of a record:

```
SMBIOS structure type: 1
Field offset: 7h
State: 00h (replaced)
Value: OLD
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | 4 bytes | `INSYDE_DMI_STORE_SIGNATURE` |
| 4 | `INSYDE_DMI_RECORD` (5 bytes) and a value, for each record | the field, the state, the size with the header |
| behind the last record | FFh bytes | up to `INSYDE_DMI_STORE_SIZE` (1000h) |

A record names its field by the type of the SMBIOS structure and the offset in that structure. A value that changes
is written as a new record. The flash can be programmed without an erase that way: the state of the old record goes
from `INSYDE_DMI_RECORD_VALID` (FFh) to `INSYDE_DMI_RECORD_REPLACED` (0).

## How it is found

By the signature at any offset of a raw area. Every record has to have one of the two states and a size that fits, and
the rest has to be blank.

## What is verified

Nothing. The store has no checksum.

## Messages

None.

## Decisions

- **Values are shown in the info of their records.** The UUID of the system is shown as one, a value of printable
  characters as text, and any other one as bytes.
- **The name of a record is the SMBIOS field**, where the type and the offset are known.
- **A store without records has no children.**

## Not done yet

Nothing.

## Not known

Nothing.

## For the image builder

A new value needs a new record at the end, and the old one gets the other state.
