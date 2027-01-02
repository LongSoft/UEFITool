# Dell DVAR store

Dell's store of variables. Every number in it is kept inverted, so a blank flash reads as zeros and a variable gets its
next state by clearing bits.

- **Code:** `dell_dvar.h` has the structures, `dell_dvar.cpp` the parser, `dell_dvar_tests.cpp` the tests.
- **Items:** one item for the store and one for every entry, with the free space behind them.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `DellDvarStore` | | DVAR store |
| `DellDvarEntry` | `NamespaceGuidDvarEntry` | DVAR entry, Namespace GUID |
| `DellDvarEntry` | `NameStringDvarEntry` | DVAR entry, Name |
| `DellDvarEntry` | `NameIdDvarEntry` | DVAR entry, Name ID |
| `DellDvarEntry` | `InvalidDvarEntry` | DVAR entry, Invalid |

## Where it is

In the raw areas of an image, such as a raw file or the space between its volumes.

## Example

```
Name                                    Type        Subtype         Text
Dell DVAR Store                         DVAR store
  417ACEE0-6FA9-4A82-99D7-F9B1DD271E48  DVAR entry  Namespace GUID  40
  Invalid                               DVAR entry  Invalid
  417ACEE0-6FA9-4A82-99D7-F9B1DD271E48  DVAR entry  Name ID         E30 (product name)
  Free space                            Free space
```

## Layout

`DVAR_STORE_HEADER` has the signature `DVAR`, the size of the whole store and its state. An image can have two stores. One of
them is active then, and the other one is inactive, with an older copy of the variables. The entries follow without gaps
until a blank byte in place of the state of the next one, or until the store ends.

An entry starts with `DVAR_ENTRY_HEADER`. These fields come behind it, each only in the entries that have it:

| Field | Size | When |
|-------|------|------|
| Namespace GUID | 16 bytes | flag `DVAR_ENTRY_FLAG_NAMESPACE_GUID` |
| Length and characters of the name | 1 byte, and as many as it says | flag `DVAR_ENTRY_FLAG_NAME_STRING` |
| Name ID | 1 or 2 bytes, by the type | flag `DVAR_ENTRY_FLAG_NAME_ID` |
| Data size | 1 or 2 bytes, by the type | always |
| Data | as many bytes as the data size says | always |

The GUID, the characters of the name and the data aren't inverted.

The type has two bits for the length of each of these fields, from the lowest ones on: data size, name or name ID, namespace ID and
attributes. A 0 stands for one byte and a 1 for two. Only four types are read, all with 0 for the
last two: 0 and 1 with a string for the name, and 0, 4 and 5 with a name ID.
The attributes are those of UEFI variables.

An entry whose data isn't current can have the flag `DVAR_ENTRY_FLAG_DATA_STALE`, with either kind of name. Its layout is the
same as without the flag. All that were seen are deleted ones with a string for a name.

## Namespaces

Entries name their vendor by the ID of a namespace. One entry of each namespace also holds its GUID, and the parser
gives that GUID to all others with the same ID as their name. It can stand behind them.

The state of an entry with a GUID is the one of its variable. Its GUID stays in use when the variable is deleted, so
such an entry is never shown as invalid.

## Names

Most entries have a number for a name. The text and the info show what the known ones are behind the number, such as
`445 (AC recovery)`. The tables of `dell_dvar_names.cpp` hold them. The ID of a namespace differs from image to image, so its GUID counts:

| Namespace | What it holds |
|-----------|---------------|
| 417ACEE0-6FA9-4A82-99D7-F9B1DD271E48 | the computer's identification and nearly all settings of the setup program |
| 9746C6F7-68D6-49E7-B101-D0284F2DC8B5 | data of the manufacturing |

The meaning is that of the setup program's question or of Dell's SMBIOS token with the same value. These hold data other than a setting:

| Name ID | Meaning | Data |
|---------|---------|------|
| E30h | product name | text up to the first zero |
| E31h | system ID | 2 bytes |
| 2618h | service tag | 7 characters |
| 617h, 61Bh | asset tag, ownership tag | text |
| 2502h, 2503h | manufacturing date, date of the first power-on | YYYYMMDD. The second one isn't always filled in |

## How it is found

By the signature `DVAR` at any place of a raw area. It is a word that turns up in other data as well, so the store has to
fit in the area, and its first entry in the store.

## What is verified

Nothing. The fields that are known have no checksum among them.

## Decisions

- **An entry that can't be read ends the list.** Its size isn't known then, so the rest of the store is a padding.
- **An entry whose data isn't current is invalid,** with the name and the state that it has in its info.

## Not known

- What the name IDs without a name mean. One that has different meanings on different computers has no name in the table either.
- The variables of all other namespaces.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| DVAR-001 | warning | DVAR entry with unknown state ... | the rest of the store is a padding |
| DVAR-002 | warning | DVAR entry with unknown flags ... | the rest of the store is a padding |
| DVAR-003 | warning | DVAR entry with unknown type ... | the rest of the store is a padding |
| DVAR-004 | error | ... variable with invalid namespace GUID | no entry of the store has the GUID of its namespace |
| DVAR-005 | error | DVAR entry at offset ... doesn't fit in its store | the rest of the store is a padding |
