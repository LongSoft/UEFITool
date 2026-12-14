# PCD databases

PCDs (platform configuration database entries) are the settings a firmware is built with. Most of them become constants.
Those that can change while the firmware runs are in two databases, one for PEI and one for DXE.

- **Code:** `uefi_pcd_database.h` has the structures with all their fields, `uefi_pcd_database.cpp` the parser,
  `uefi_pcd_database_tests.cpp` the tests.
- **Items:** one item for each database, and below it one for each of its public tokens.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `PcdDatabase` | | PCD database |
| `PcdToken` | `ValuePcdToken` | its name, or the token space if EDK2 doesn't name it, with the token number as text |
| `PcdToken` | `DataPcdToken` | same |
| `PcdToken` | `VpdPcdToken` | same |
| `PcdToken` | `VariablePcdToken` | same |
| `PcdToken` | `UnknownPcdToken` | same |

## Where it is

In a raw section of the PEI module and of the DXE driver that give the settings to all others. It starts with the GUID
3C7D193C-682C-4C14-A68F-552DEA4F437E.

## Example

```
Name                                   Type           Subtype    Text
PCD database                           PCD database
  PcdVpdBaseAddress64                  PCD token      Value      30006h
  PcdNvStoreDefaultValueBuffer         PCD token      Data       30005h
  3F1406F4-002B-487A-8B69-74291B3616F4 PCD token      Value      FCD00001h
```

The info of a database:

```
Version: 7
SKUs: 1
Tokens: 299
Public tokens: 184
Values not stored: 233h (563)
First token: 1
```

The info of a token whose value is in a variable, with its default:

```
Token space: 914AEBE7-4635-459B-AA1C-11E219B03A10
Token number: 2Ch
Local token: 433
Data type: UINT16
Variable name: Timeout
Variable GUID: 8BE4DF61-93CA-11D2-AA0D-00E098032B8C
Variable offset: 0h
Attributes: 00000007h (NonVolatile, BootService, Runtime)
Default value: 0h
```

The last lines of other tokens:

```
Data type: BOOLEAN                Data type: bytes                Data type: bytes
Value: 0h (not stored)            Max size: 10h (16)              Max size: 750h (1872)
                                  Data size: 10h (16)             Data size: 750h (1872)
                                  Text: DEFAULT                   VPD offset: 618h
                                                                  SKUs with another offset: 23
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `PCD_DATABASE_START` | GUID, version, length |
| 18h | `PCD_DATABASE_TABLES` | offsets of the tables, number of tokens and GUIDs; 8 bytes later in version 6, 12 in version 7 |
| `PublicTokenOffset` | `PCD_PUBLIC_TOKEN`, for each public token | token space, number in it, local number |
| `LocalTokenOffset` | UINT32, for each token | kind, size and place of its value |
| `GuidOffset` | `EFI_GUID` | token spaces, and GUIDs of variables |
| `StringOffset` | | texts and other data |
| `SizeOffset` | `PCD_DATA_SIZE`, for each token that isn't a number | largest size and size |
| `SkuOffset` | | number of SKUs, and each SKU |
| `Length` | `PCD_SKU_DIFFERENCES`, for each SKU | what is different from the default one, only in version 7 |

The item's header is all up to the map of public tokens, its body the map, and its tail the rest.

Values that are zero aren't stored. Their offsets are behind `Length`, where the firmware has zeros when it runs.

## Local numbers

A token has a local number in the build. Only public tokens also have a number that stays the same, together with the
GUID of a token space. The others have no item, because nothing in an image names them.

The local numbers of the DXE database go on behind the last one of the PEI database. So their entries are only found
with the number of tokens of the PEI database:
- The number has to leave all public tokens inside of the DXE database.
- When two different numbers of PEI databases do, or none does, the info says so and the tokens have no values.
- A database is the one for PEI in a PEI module, or in a file with the GUID of EDK2's PEI module, which can be a raw file
  with a copy.
- Some DXE databases have numbers that fit only from 1 on, so they need no PEI database.

## Names

The parser knows the names of the tokens that EDK2's own packages declare. A name is only shown for a token of the declared
data type, because a few numbers had another meaning in older versions. Packages of vendors use their numbers again for
other tokens, so there is no list for them.

## How it is found

By its GUID. The version has to be one from 4 to 7, the length has to fit in the data, and there can't be more public
tokens than tokens.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| PCD-001 | error | ... of the PCD database doesn't fit in it | the table is damaged, so the database has no tokens |
| PCD-002 | error | Tokens that lead out of the PCD database: ... | the value, the GUID or the number of these tokens isn't in the database |
| PCD-003 | error | SKU differences of the PCD database at ... are invalid | an entry there has a size that doesn't fit |
| PCD-004 | warning | Tokens of an unknown kind in the PCD database: ... | the info of these tokens shows their entry |

## Not done yet

- VPD tokens show their offset in the VPD region, not what is there.
- The changes of other SKUs are only counted.

## For the image builder

A changed value keeps its place. A longer text only fits up to the largest size of its token, and the size table has to
say the new one. Differences of other SKUs hold offsets in the database, so nothing in it can move without them.
