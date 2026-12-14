# NVAR stores

AMI's stores of UEFI variables. A store is a file in a volume, so it has no header of its own.

- **Code:** `ami_nvar.h` has the structures, `ami_nvar.cpp` the parser, `ami_nvar_tests.cpp` the tests.
- **Items:** one item for every entry, with the free space and the GUID store behind them.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `NvarEntry` | `FullNvarEntry` | NVAR entry, Full: a variable with its data |
| `NvarEntry` | `LinkNvarEntry` | NVAR entry, Link: a variable whose newer data is in another entry |
| `NvarEntry` | `DataNvarEntry` | NVAR entry, Data: the newest data of a variable that another entry names |
| `NvarEntry` | `InvalidNvarEntry` | NVAR entry, Invalid: deleted |
| `NvarEntry` | `InvalidLinkNvarEntry` | NVAR entry, Invalid link: data that no valid entry links to |
| `NvarGuidStore` | | NVAR GUID store |

## Where they are

- In the files of these GUIDs, where one that isn't a store has a message:

| File | What it holds |
|------|---------------|
| CEF5B9A3-476D-497F-9FDC-E98143E0422C | the variables |
| 9221315B-30BB-46B5-813E-1B1BF4712BD3 | default settings, in a raw section |
| 77D3DC50-D42B-4916-AC80-8F469035D150 | default settings |
| AF516361-B4C5-436E-A7E3-A149A31B1461 | default settings |

- In any other raw file or raw section that starts with an entry.
- In the data of a variable, such as `StdDefaults`, which holds the default settings as a store.

## Example

```
Name                                        Type              Subtype   Text
CEF5B9A3-476D-497F-9FDC-E98143E0422C        File              Raw       NVAR store
  4599D26F-1A11-49B8-B91F-858745CFF824      NVAR entry        Full      StdDefaults
    C811FA38-42C8-4579-A9BB-60E94EDDFB34    NVAR entry        Full      AMITSESetup
    Free space                              Free space
    GUID store                              NVAR GUID store
  EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9      NVAR entry        Link      FTBBResetFlag
  EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9      NVAR entry        Data      FTBBResetFlag
```

## Layout

The entries follow each other without gaps. The first bytes that don't start with `NVAR` end them.

| Field | Where | What |
|-------|-------|------|
| `NVAR_ENTRY_HEADER` | at the start | size, attributes and the distance to the entry with newer data |
| GUID | behind the header | the GUID itself, or one byte with its index in the GUID store |
| Name | behind the GUID | ASCII or UCS-2, up to a zero |
| Data | behind the name | |
| `NVAR_EXTENDED_HEADER` | at the end | timestamp and hash of an authenticated variable, and a checksum |

- An entry with the attribute `NVRAM_NVAR_ENTRY_DATA_ONLY` has no GUID and no name. It has the ones of the entry that
  links to it.
- The size of the extended header is in the last two bytes of the entry. One that can't be right means there is none.
- The checksum makes the sum of the size, the attributes, the data and the extended header zero.
- The GUIDs stand at the end of the store, the first one last. Nothing tells how many there are: the entries tell the
  last one in use, and the GUIDs of deleted entries stay between it and the free space.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| NVAR-001 | error | GUID store with ... GUIDs doesn't fit into the rest of the NVAR store, ignored | an entry names a GUID that isn't there |
| NVAR-002 | error | File can't be parsed as NVAR variable store | a file that should be a store starts with something else |
| NVAR-003 | error | NVAR entry at offset ... can't be parsed: ... | the entries in front of it stay, and the rest of the store is a padding |

Files that only could be a store have none of these messages when they aren't one.
