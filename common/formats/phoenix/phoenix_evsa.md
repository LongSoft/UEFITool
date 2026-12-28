# EVSA store

The store of Phoenix SecureCore firmware for the UEFI variables. A variable doesn't have its GUID and its name itself, but
refers to entries with them, which other variables can share.

- **Code:** `phoenix_evsa.h` has the structures, `phoenix_evsa.cpp` the parser, `phoenix_evsa_tests.cpp` the tests.
- **Items:** one item for the store, with one for each entry and one for the rest below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `EvsaStore` | | EVSA store |
| `EvsaEntry` | `GuidEvsaEntry` | EVSA entry, GUID |
| `EvsaEntry` | `NameEvsaEntry` | EVSA entry, Name |
| `EvsaEntry` | `DataEvsaEntry` | EVSA entry, Data |
| `EvsaEntry` | `InvalidEvsaEntry` | EVSA entry, Invalid: a deleted variable, or one without its GUID or name |

## Where it is

- In NVRAM volumes, often several behind each other. The flash map leads to them.
- In the raw section of the file DAB78572-E8D1-4C3F-9A1E-F27E9CAF686D, which it fills. That store holds the default
  settings, so firmware only reads it, and the file can move.

## Example

```
Name                                    Type          Subtype    Text
Phoenix EVSA store                      EVSA store
  E5BBF7BE-2417-499B-97DB-39F4896391BC  EVSA entry    GUID
  SplashLogoPackage                     EVSA entry    Name
  E5BBF7BE-2417-499B-97DB-39F4896391BC  EVSA entry    Data       SplashLogoPackage
```

The info of the variable:

```
GUID: E5BBF7BE-2417-499B-97DB-39F4896391BC
Name: SplashLogoPackage
Type: EFh
Checksum: 22h, valid
Variable ID: 0000h
GUID ID: 0000h
Attributes: 00000007h (NonVolatile, BootService, Runtime)
```

## Layout

Every entry begins with the same header, and the store is an entry itself:

| Structure | Type | What |
|-----------|------|------|
| `EVSA_ENTRY_HEADER` | | type, checksum and size of the entry |
| `EVSA_STORE_ENTRY` | ECh | signature `EVSA` and size of the store |
| `EVSA_GUID_ENTRY` | EDh, E1h | ID, followed by the GUID |
| `EVSA_NAME_ENTRY` | EEh, E2h | ID, followed by the name in UCS-2 |
| `EVSA_DATA_ENTRY` | EFh, E3h | both IDs and the attributes, followed by the data |
| `EVSA_DATA_ENTRY` | 83h | a variable that was deleted |
| `EVSA_DATA_ENTRY_EXTENDED` | as above | with the size of the data in 4 bytes, if the attribute 10000000h is set |

Any other type ends the entries, so the blank bytes behind the last one do.

## What is verified

The checksums of the store and the entries, with the results in their info. A checksum covers as many bytes as the
entry's first header says. With an extended header that size can be anything: when it is smaller than the header or
runs past the data, the checksum isn't verified.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| EVSA-001 | error | Data variable with invalid GUID ID and invalid variable ID | neither the GUID nor the name of the variable is in the store |
| EVSA-002 | error | Data variable with invalid GUID ID | the GUID of the variable isn't in the store |
| EVSA-003 | error | Data variable with invalid variable ID | the name of the variable isn't in the store, or is empty |
| EVSA-004 | error | Phoenix EVSA store candidate at offset ... can't be parsed: ... | its size or the one of an entry is invalid. Its bytes are part of the padding around it then |
| EVSA-005 | error | Phoenix EVSA store checksum is invalid | the header of the store was changed |
| EVSA-006 | error | EVSA entry checksum is invalid | the entry was damaged. The checksum of a deleted variable is only in its info |
