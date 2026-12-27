# Qualcomm VAR2 store

The store of the UEFI variables on boards with a Snapdragon processor (tag `VAR2`), with a page of 4 KB in front of
it and behind it that has its checksums (tag `DStr`).

- **Code:** `qualcomm_var2.h` has the structures with all their fields, `qualcomm_var2.cpp` the parser,
  `qualcomm_var2_tests.cpp` the tests.
- **Items:** one item for each page and one for the store. Below the store is a group for each vendor GUID, with
  the variables that have this GUID.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `DstrPage` |  | DStr page |
| `Var2Store` |  | VAR2 store |
| `Var2Entry` | `GroupVar2Entry` | VAR2 entry, Group |
| `Var2Entry` | `VariableVar2Entry` | VAR2 entry, Variable |

## Where it is

In the flash between the [images of Qualcomm](qualcomm_image.md), outside of any volume. There is a store for each
kind of variable, and two copies of each lie side by side, every one between two pages of its own:

| Attributes | Variables |
|------------|-----------|
| 03h | that only the firmware reads |
| 27h | that are written with a signature and a time, such as the keys of Secure Boot |
| 07h | that the operating system reads too |
| 0Fh | records of hardware errors |

## Example

```
Name                                     Type           Subtype      Text
DStr page                                DStr page
VAR2 store                               VAR2 store
  D719B2CB-3D3A-4596-A3BC-DAD00E67656F   VAR2 entry     Group
    D719B2CB-3D3A-4596-A3BC-DAD00E67656F VAR2 entry     Variable     dbx
      SHA-256 hashes                     Signature list
  77FA9ABD-0359-4D32-BD60-28F4E78F784B   VAR2 entry     Group
    77FA9ABD-0359-4D32-BD60-28F4E78F784B VAR2 entry     Variable     CurrentPolicy
  Free space                             Free space
DStr page                                DStr page
```

The info of a page and of its store:

```
Version: 1.5                               Version: 2.1
Generation: 2Eh                            Used size: 10Ch (268)
Generation modulo 4: 2                     Attributes: 00000027h
Store size: 2000h (8192)                     NonVolatile
Used pages: 1                                BootService
Store CRC32: 1DCEE5B3h, valid                Runtime
Header CRC32: E35E954Ah, valid               TimeBasedAuthWrite
Unknown: 1h                                Newer copy: Yes
Unknown data: 40h bytes at 2Ch, not zero
```

And that of two variables:

```
Variable name: dbx                                    Variable name: CurrentPolicy
Variable GUID: D719B2CB-3D3A-4596-A3BC-DAD00E67656F   Variable GUID: 77FA9ABD-0359-4D32-BD60-28F4E78F784B
Time: 2021-03-04T05:06:07                             Time: 1970-01-01T00:00:00
                                                      Unknown data: 20h bytes at the end
```

## Layout

All numbers have their lowest byte first.

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `DSTR_PAGE_HEADER` (6Ch bytes) | the generation, the size of the store in pages, and two checksums; zeros fill the page |
| 1000h | `VAR2_STORE_HEADER` (14h bytes) | the size of the store, how much of it is used, and the attributes of all its variables |
| 1014h | `VAR2_GROUP_HEADER` (14h bytes) | the size of the first group and its vendor GUID |
| 1028h | `VAR2_VARIABLE_HEADER` (12h bytes) | the sizes of the first variable, of its data and of its name |
| 103Ah | | the name in UTF-16, with a zero at its end |
| aligned to 4 bytes | | the data |
| aligned to 4 bytes | `VAR2_TIME` (8 bytes) | when it was signed, only with bit 5 of the attributes |

The other variables and groups follow without gaps, up to the used size. Behind that come zeros, or what is left of
older variables, which means nothing anymore. The same page stands behind the store once more.

- **Size of a variable:** the header with 2 bytes for the first letter and the name with all its letters, rounded
  up to 4 bytes, then the data, rounded up as well, and the time. The first letter counts twice, so 4 bytes can be
  left at the end.
- **Leftovers:** the 8 bytes behind the size of a variable, the bytes that align its name and data, and those at
  its end aren't cleared. They hold any other data.
- **Time:** a zero, second, minute, hour, day, month and year. It can be 1970-01-01. A dbx can have
  no valid date there, but the first 8 bytes of its own data once more.
- **Generation:** the firmware writes the two copies of a store in turn, and each write takes the next number. So
  the two hold successive states, and the one with the higher generation is newer. The field in front has the
  lowest two bits of the same number.

An empty store is only a header.

## How it is found

By the tag of a page in a raw area. The store has to follow it with version 2.1 and with sizes that fit, and the
page has to state its size. A store without such a page in front, as that is damaged, is found by its own tag. The
page behind is taken when it belongs to the store.

A page whose own checksum is right is an item even when no usable store belongs to it, as when the header of the
store is damaged. Then the store is a padding, up to the same page behind it. Without a right checksum the page is
a padding too, as other data can have the same letters.

## What is verified

- **Store CRC32:** over the used bytes of the store, in both pages.
- **Header CRC32:** over the fields of the page in front of it, 28h bytes, in both pages.

The tree tells which copy is newer only by pages whose checksums are both right.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| VAR2-001 | error | DStr page header checksum is invalid | The page was damaged |
| VAR2-002 | error | VAR2 store doesn't match the checksum in its DStr page | The store was damaged, or a write was cut short |
| VAR2-003 | warning | DStr pages in front of a VAR2 store and behind it differ | A write was cut short |
| VAR2-004 | error | VAR2 group at offset ... doesn't fit in the used part of its store | It and all behind it become padding |
| VAR2-005 | error | VAR2 variable at offset ... doesn't fit in its group | It and the rest of the group become padding |
| VAR2-006 | warning | No usable VAR2 store belongs to the DStr page | The header of the store was damaged, and the store is a padding |

VAR2-001, VAR2-002 and VAR2-006 come only once when both pages are the same.

## Decisions

- **Both copies are shown in full**, as they can differ in any variable.
- **The page isn't a part of the store's item**, as it has fields of its own, and as only one of the two can be
  damaged.
- **The keys of Secure Boot** show their [lists](../uefi/uefi_secure_boot_keys.md) as in other stores.
- **What isn't known is named as such in the info**, but the leftovers in the variables aren't shown.

## Not known

- What the 40h bytes at 2Ch of the page are. Pages of version 1.4 have zeros there, and so has the page of an empty
  store with version 1.5.
- What the 20h bytes at the end of some variables with a time are, such as `CurrentPolicy`. They are the same on
  all known boards, and aren't the SHA-256 hash of the data.
- What the 1 at offset 8 of the page means.
- Which copy the firmware reads when the checksums of the newer one are wrong.

## For the image builder

Pages and stores stay in their place, as the firmware writes them at run time. Their variables can't be changed:
the builder doesn't calculate the two checksums anew.
