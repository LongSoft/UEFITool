# Pages of Intel PFR update capsules

What an update capsule of Intel's platform firmware resilience (PFR) writes to the flash: the pages that change, and
maps that tell where they belong. The capsule itself is a [PFR block](intel_pfr.md).

- **Code:** `intel_pfr_update.h` has the header, `intel_pfr_update.cpp` the parser and the flash image it puts
  together, `intel_pfr_update_tests.cpp` the tests.
- **Items:** one item for the pages. Its header is the header with both maps, and its body the stored pages. Its
  unpacked data is the flash image, which is parsed like an opened one.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `PfrBlockEntry` | `UpdatePagesPfrBlockEntry` | PFR block entry, Update pages |

## Where it is

In the content of an update capsule, at once behind the last of the manifests. The capsules for the flash of the
chipset and for that of the BMC have the same layout.

## Example

```
Name                          Type             Subtype                      Text
Intel PFR block               PFR block        PCH update capsule
    Intel PFR block           PFR block        Platform firmware manifest
    Padding                   Padding          Empty (FFh)
    Intel PFR block           PFR block        Firmware volume manifest
    Update pages              PFR block entry  Update pages
        Intel image           Image            Intel
            Descriptor region Region           Descriptor
            BIOS region       Region           BIOS
            ME region         Region           ME
            PDR region        Region           PDR                          Not in the update
```

The info of the pages:

```
Version: 2
Page size: 1000h (4096)
Flash size: 4000000h (67108864)
Pages written: 3060
Pages erased: 3052
Pages left alone: 10272
```

The info of an item that the update leaves out, or a part of it, ends with its size:

```
Not in the update: 10000h (65536)
```

## Layout

| Part | Size | What |
|------|------|------|
| `PFR_UPDATE_HEADER` | 80h | the tag `PFR_UPDATE_SIGNATURE` (5F504243h, `CBP_`), version, page size, erased byte, number of pages, size of the stored pages, 64h zero bytes |
| map of the changed pages | a bit for each page | the pages that the update writes or erases |
| map of the stored pages | a bit for each page | those of them whose data follow |
| pages | 1000h each | the stored pages, in the order of the flash |

- The first page of a byte is its highest bit.
- A page that is changed but not stored is erased, so it's all FFh.
- A page in neither map is left alone, so the capsule doesn't tell what it holds.

## How it is found

By the tag. `pfrUpdatePagesSize` then wants pages of 1000h bytes, FFh as the erased byte, zeros in the reserved bytes,
only changed pages in the map of the stored ones, and a data size that is the number of stored pages.

## What is verified

The flash image is parsed as if it was opened, so its checksums and hashes are verified, and the messages are those
of any other image. The hashes of the flash ranges in the manifests of the capsule are verified in it, see [PFR
blocks](intel_pfr.md).

The checks that need the addresses of the whole flash aren't made in it: the FIT, Boot Guard and the signed manifests
of PFR in it. Extract the unpacked data of the pages and open them to see those.

## What the update leaves out

The missing pages are FFh in the flash image, which says nothing about the flash. So for an item with missing pages:

| What | How it shows |
|------|--------------|
| the whole item is missing | "Not in the update" as its text |
| its size | a line in the info with the number of missing bytes |
| a wrong checksum, hash or signature | "not verified" |
| messages | none, unless it is an image or a region that has only a part missing |

## Decisions

| What we do | Why |
|------------|-----|
| Only the capsule for the chipset's flash is put together | the flash of a BMC has no format we know, but for its boot loader |
| The flash image has a parser state of its own | the capsule can lie in the same flash, and the addresses, keys and hashed ranges of the two must not mix |
| The size of the flash image counts for the limit of unpacked data, and all limits of the opened image go on in it | the header can state a flash of 256 MB with hardly any pages |
| An image without the flash descriptor is parsed as data of any format | an update can leave the descriptor alone |
| At most `MAX_PFR_UPDATE_PAGES` (10000h) pages | larger flash isn't used |

## Not known

- What the version stands for. Only version 2 was seen, and any other is read the same way.

## For the image builder

Nothing in an update capsule can be changed. Its content is signed, and the pages are the ones the manifests have the
hashes of.
