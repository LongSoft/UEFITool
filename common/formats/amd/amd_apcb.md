# AMD platform configuration blocks (APCB)

The settings of a board for the firmware of the PSP: what memory is soldered on, how the ports are wired, and many single
values. The PSP reads them before it sets the memory up. A BIOS directory lists one or more of them, and mostly a backup
of each.

- **Code:** `amd_apcb.h` has the structures, `amd_apcb.cpp` the parser, `amd_apcb_tests.cpp` the tests.
- **Items:** one item for the block, one for each group and one for each entry. What follows the block in its file is
  padding.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `ApcbBlock` |  | APCB |
| `ApcbGroup` |  | APCB group |
| `ApcbEntry` |  | APCB entry |

## Where it is

At the start of the files of types 60h and 68h (the backup) that a BIOS [directory](amd_psp_directory.md) lists.

## Example

```
Name             Type          Text
APCB             APCB
  APCB group     APCB group    MEMG
    APCB entry   APCB entry    Type 30h (SPD information)
    APCB entry   APCB entry    Type 31h (DIMMs on the SMBus)
  APCB group     APCB group    TOKN
    APCB entry   APCB entry    Type 4h (4-byte values)
```

The info of the block, and of the last entry:

```
Version: 30h                            Type: 4h
Unique instance: 1234h                  Instance: 0h
Checksum: 5Ah, valid                    Context type: 2h
Group count: 2                          Context format: 1h
                                        Tokens: 2
                                          MemLrdimmCapable: 1h
                                          014FBF21h: 12345678h
                                        Size of a token with its value: 8h
                                        Key size: 4h
                                        Key position: 0h
                                        Priority mask: 20h (normal)
                                        Board mask: FFFFh
```

## Layout

| Structure | Size | What |
|-----------|------|------|
| `AMD_APCB_HEADER` | 20h | the signature `APCB`, the sizes of the header and of the block, a version and a checksum |
| extension | 60h | in version 30h, see below |
| `AMD_APCB_GROUP_HEADER` | 10h | the signature and ID of a group, and its size |
| `AMD_APCB_ENTRY_HEADER` | 10h | the group's ID again, the type and the size of an entry, and what it is for |

The groups fill the block behind its header, and the entries fill their group.

| Group | ID | For |
|-------|----|-----|
| `PSPG` | 1701h | the PSP |
| `CCXG` | 1702h | the processor cores |
| `DFG` | 1703h | the data fabric |
| `MEMG` | 1704h | the memory. The contents of the SPD chips of soldered memory are among its entries |
| `GNBG` | 1705h | the PCI Express ports and the graphics |
| `FCHG` | 1706h | the chipset part of the processor |
| `CBSG` | 1707h | the settings of the setup menu, in version 20h |
| `UNKN` | 1708h | the vendor of the board |
| `TOKN` | 3000h | single values, in version 30h |

An entry of `TOKN` is a list of tokens, each a number of four bytes and its value of four bytes, sorted by the numbers.
The type of the entry is the size of the values: 0 when they are only yes or no, else 1, 2 or 4 bytes. The number of a
token means the same in each of them.

The priority mask says which entry counts when several have the same setting:

| Bit | Priority |
|-----|----------|
| 01h | hard force |
| 02h | high |
| 04h | medium |
| 08h | event logging |
| 10h | low |
| 20h | normal |

The board mask says for which variants of the board an entry counts, one bit for each.

## How it is found

By the type of the file and the signature. All sizes have to fit, and each entry has to name its group. If anything
doesn't, the file is shown as it was.

## What is verified

The checksum, which makes the sum of all bytes of the block zero.

## Messages

Listed with the messages of AMD images (PSP-...) in `common/messages.md`.

## Decisions

- **A checksum of 0 isn't used.** Some tools leave it so in version 20h, and these boards start.
- **Tokens are listed only when they look as expected:** in the group `TOKN`, 8 bytes each, with a key of 4 bytes in
  front. Otherwise they are counted. A token without a known name shows its number.
- **The names are in a header of their own,** `common/third-party/amdapcb/amdapcbnames.h`, as they have another license.

## Not known

- The extension of the header, which begins with `ECB2`. All known blocks have the same bytes there, but for the last four.
  They are the signature backwards, `BCPA`, and `BCBA` in the blocks of many vendors.
- What the types and tokens without a name mean. A few blocks have 20h bytes of unknown data behind them.

## For the image builder

A changed block needs a new checksum. The size of the file is that of its entry in the directory, so there is room for a
larger block only up to its end.
