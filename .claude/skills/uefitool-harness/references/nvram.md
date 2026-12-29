# NVRAM volumes

Read this before changing `common/nvramparser.cpp`, or a store that lies in NVRAM volumes. Each store format has a
document of its own in `common/formats/`.

## How a volume is searched

- `parseNvramStores` asks the formats of `nvramFormats` and `variableStoreFormats` (`common/formats/formats.cpp`)
  at every byte, also in the body of an FDC store. `looseNvramFormats` are those found in raw areas as well.
- What lies between two stores goes through `parseRawArea`, as a FIT or another volume can be there.
- In an NVRAM volume, the search may say why a candidate isn't a store. In a raw area it says nothing, as program
  code holds the signatures too.

## Damaged and unusual stores

- **An entry whose size can't be right:** the entries in front of it stay, with a message that gives its offset and
  the reason, and a padding for the rest. All formats do it like that.
- **Nesting** is counted in items of the store's own kind, as the same store lies at another depth in every image.
- **A size of FFFFFFFFh** was never written: the store ends behind its last variable. A header without variables is
  an unused store, and stays a part of the padding.
- **A store behind the files of a volume** is an item of the volume. Check there too when a format becomes findable
  in raw areas.
- HP and Acer have volumes whose header says 8000h and whose block map says 10000h, with the FTW block of 2000h
  bytes at 7000h.

## Messages

- A message gives the offset in the item it is attached to, as compressed data has no base.
- A store whose signature matched but that can't be parsed gets a message that says why.

## Before you are done

List the paddings with data that are left inside of the stores, over all baselines (`harness.py query`), and sort
them by what they begin and end with. What many share is a part of the format that nobody parsed yet.
