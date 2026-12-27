# AMI DMI store

The SMBIOS fields that were changed for one machine, such as its serial numbers and its UUID. The firmware puts them in
place of the values of its SMBIOS table. In firmware as it is shipped, the store has no records.

- **Code:** `ami_dmi_store.h` has the structures with all their fields, `ami_dmi_store.cpp` the parser,
  `ami_dmi_store_tests.cpp` the tests.
- **Items:** a store with an item for each record. The blank rest is free space.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `AmiDmiStore` | none | AMI DMI store, without records |
| `AmiDmiStore` | `FourByteRecordsAmiDmiStore` and so on | AMI DMI store, 4-byte records (6-, 7- or 9-byte) |
| `AmiDmiEntry` |  | AMI DMI entry |

## Where it is

In the raw section of AMI's file FD44820B-F1AB-41C0-AE4E-0C55556EB9BD. Four blank bytes follow the store there.

## Example

```
Name                       Type            Subtype
AMI DMI store              AMI DMI store   9-byte records
    System UUID            AMI DMI entry
    System serial number   AMI DMI entry
    OEM string             AMI DMI entry
    Free space             Free space
```

The info of a record:

```
SMBIOS structure type: 1
Field offset: 7h
Flags: 80h (longer header)
Handle: 0001h
Value: To be filled by O.E.M.
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `AMI_DMI_STORE_HEADER` (8 bytes) | `AMI_DMI_STORE_SIGNATURE` (`BSA_`) and the size of the rest |
| 8 | `AMI_DMI_RECORD` (9 bytes) and its data, for each record | the field, the flags, the size of the header and of the data, and the handle of the structure |
| behind the last record | FFh bytes | up to the end of the store |

A record names its field by the type of the SMBIOS structure and the offset in that structure. In OEM strings, the
offset is the number of the string. The handle is that of the structure in the SMBIOS table.

Older firmware has records with shorter headers, behind the same store header:

| Structure | Fields |
|-----------|--------|
| `AMI_DMI_RECORD_4` (4 bytes) | the type, the field offset and the size of the data |
| `AMI_DMI_RECORD_6` (6 bytes) | the type, a UINT16 not known, the field offset and the size of the data |
| `AMI_DMI_RECORD_7` (7 bytes) | the same as the 6-byte one, and the flags |

The UINT16 isn't the handle of the structure: one value stands for structures of several types in one store.

The flags tell what the firmware does with a record: `AMI_DMI_WRITE_ONCE` keeps it from being changed again, two others stand for
a whole structure that is deleted or added, and `AMI_DMI_LONGER_HEADER` marks the 9-byte layout.

## How it is found

By the signature at any offset of a raw area. Every record has to have a header of 9 bytes and data that fit, and the
rest has to be blank. Records of the older layouts don't name the size of their headers, so a store that isn't in
the newest layout is in the one older layout that reads all of it in this way.

## What is verified

Nothing. The store has no checksum.

## Messages

None.

## Decisions

- **Values are shown in the info of their records**, as in Insyde's DMI store: the UUID of the system as one, a text
  as text without the zero AMI keeps at its end, and any other value as bytes. They are those of one machine, such
  as its serial numbers.
- **The name of a record is the SMBIOS field**, where the type and the offset are known. The names are those of the
  [SMBIOS table](../misc/smbios_table.md), which Insyde's DMI store uses too.
- **A store that two older layouts read is no store**, as its layout isn't known. A single record of the 6-byte
  layout reads in the 7-byte one too. The newest layout comes first, as its records name the size of their headers.
- **A store without records has no subtype**, as nothing tells its layout.
- **Headers in the data of other stores** are read up to `MAX_SEARCHED_DATA_SIZES` (16) times the size of the area, and
  then no more stores are looked for in it.

## Not done yet

Nothing.

## Not known

- What the UINT16 of the 6- and 7-byte layouts is.

## For the image builder

The firmware writes the store, so it stays at its place, as the NVRAM stores do. A new value needs a new record
at the end. Whether the firmware takes the last record of a field, or changes records in place, isn't known.
