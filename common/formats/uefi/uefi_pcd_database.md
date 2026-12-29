# PCD databases

PCDs (platform configuration database entries) are the settings a firmware is built with. Most of them become constants.
Those that can change while the firmware runs are in two databases, one for PEI and one for DXE.

- **Code:** `uefi_pcd_database.h` has the structures with all their fields, `uefi_pcd_database.cpp` the parser,
  `uefi_pcd_database_tests.cpp` the tests.
- **Items:** `PcdDatabase`, shown as "PCD database". Its header is the one of the database, its body all the rest.

## Where it is

In a raw section of the PEI module and of the DXE driver that give the settings to all others. It starts with the GUID
3C7D193C-682C-4C14-A68F-552DEA4F437E.

## Example

```
Version: 7
SKUs: 1
Tokens: 299
Public tokens: 184
Values not stored: 233h (563)
First token: 1
Tokens with a known name: 7
  PcdSmbiosVersion: 300h
  PcdAcpiDefaultOemId: DEFAULT
  PcdTpmInstanceGuid: 286BF25A-C2C3-408C-B3B4-25E6758B7317
  PcdCpuFeaturesSetting: 0000000000000000
  PcdFirmwareRevision: 0h (not stored)
  PcdPlatformBootTimeOut: 5h
    Default of variable: Timeout
  PcdNvStoreDefaultValueBuffer: VPD offset 618h
```

A database can have thousands of public tokens, and EDK2 names only a few of them. These are the ones in the info.
Nothing in an image says what the others are for.

What stands behind a name is the value of the token:
- a number, or the offset in the VPD region (vital product data) where the value is;
- data as a text, as a GUID when the name ends with "Guid", or as bytes, of which longer data show the first 8;
- the default value, when the token is kept in a variable, whose name is in the next line;
- "outside the database" or "unknown entry", for the tokens that the messages below are about.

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

Values that are zero aren't stored. Their offsets are behind `Length`, where the firmware has zeros when it runs.

## Local numbers

A token has a local number in the build. Only public tokens also have a number that stays the same, together with the
GUID of a token space.

The local numbers of the DXE database go on behind the last one of the PEI database. So their entries are only found
with the number of tokens of the PEI database:
- The number has to leave all public tokens inside of the DXE database.
- When two different numbers of PEI databases do, or none does, the info says so and lists no tokens.
- A database is the one for PEI in a PEI module, or in a file with the GUID of EDK2's PEI module, which can be a raw file
  with a copy.
- Some DXE databases have numbers that fit in only one way, so they need no PEI database.

A long list of tokens ends with "and N more", as other long lists do.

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
| PCD-001 | error | ... of the PCD database doesn't fit in it | the table is damaged, so the info lists no tokens |
| PCD-002 | error | Tokens that lead out of the PCD database: ... | the value, the GUID or the number of these tokens isn't in the database |
| PCD-003 | error | SKU differences of the PCD database at ... are invalid | an entry there has a size that doesn't fit |
| PCD-004 | warning | Tokens of an unknown kind in the PCD database: ... | the kind and the size of these tokens don't go together |

## Not done yet

- The values in the VPD region aren't shown, only their offsets.
- The changes of other SKUs are only counted.

## For the image builder

A changed value keeps its place. A longer text only fits up to the largest size of its token, and the size table has to
say the new one. Differences of other SKUs hold offsets in the database, so nothing in it can move without them.
