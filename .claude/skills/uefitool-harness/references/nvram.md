# NVRAM volumes

Read this before changing `common/nvramparser.cpp`, or a store that lies in NVRAM volumes. Each store format has
its own document in `common/formats/`; this page has what isn't about one format.

## How a volume is searched

- `NvramParser::parseNvramVolumeBody` asks the formats of `nvramFormats` and `variableStoreFormats`
  (`common/formats/formats.cpp`) at every byte. `looseNvramFormats` are those found in raw areas as well.
- What lies between two stores goes through `parseRawArea`, as a FIT or another volume can be there.
- The search in an NVRAM volume may say why a candidate isn't a store. In a raw area the same bytes are no store
  and have no message: program code holds the signatures, too.
- The same functions parse the body of an FDC store, which holds nothing but variable stores.

## Stores that are damaged or unusual

- **A chain of entries:** the entries in front of a damaged one stay, with a message that gives its offset and the
  reason, and a padding for the rest. All formats do it like that.
- **Nesting** is counted in items of the store's own kind. The same store lies at another depth in every image.
- **A size that was never written** (FFFFFFFFh): the store ends behind its last variable. A header without
  variables is an unused store and stays a part of the padding.
- **A store behind the files of a volume** is an item of the volume. Check a format that becomes findable in raw
  areas there as well.
- HP and Acer volumes have a header that says 8000h and a block map that says 10000h, with the FTW block of 2000h
  bytes at 7000h.

## Messages

- A message about a store gives the offset in the item it is attached to. A base means nothing inside
  compressed data, where snapshots show `base=-`.
- A store whose signature matched but that can't be parsed gets a message saying why: its size, its header,
  or what follows the header.

## Before you are done

List the paddings with data in them that are left inside the stores, over all baselines, and sort them by what
they begin and end with (`harness.py query`). What many of them share is a part of the format that nobody parsed
yet, such as the GUIDs of deleted variables in an NVAR store.
