# NVRAM store layouts the NVRAM parser meets

`common/nvramparser.cpp` parses NVRAM volumes and the stores in them: VSS and VSS2, FDC, FTW, EVSA, NVAR,
Phoenix and Insyde formats, and Apple's. Read this before changing it.

## VSS and VSS2 stores

- **Unused stores:** a header whose size is FFFFFFFFh, followed only by empty bytes, is a store never written.
  Insyde NVRAM volumes have them, and so does Apple's second `$SVS` store.
- **Size never written:** Insyde also leaves the size unwritten on a main store that holds variables. Such a
  store ends where the FTW store starts. Take it as a store only when a variable's start (`AA55h`) follows the
  header: bytes that are merely not empty can be anything.

- **`$EVS` block:** a VSS or VSS2 store with default settings ends in 14 bytes: the signature, a UINT16 with the
  block's size, and a UINT64 with the SKU ID the settings are for. The header's second
  reserved field repeats the size and the low byte of the ID, and the first one is the default ID: 0 or 1, for
  two sets of defaults of one SKU.

## Insyde FDC stores

- An FDC store (2000h or 3000h bytes) copies the main NVRAM volume's header and a VSS header that gives the
  whole main store's size, while its own variables end inside the FDC. Bound the VSS store by the FDC, not by
  the size its header gives.

## HP and Acer NVRAM volumes

- The volume header says 8000h and the block map 10000h, with a 2000h FTW block at 7000h.

## Messages

- A message about a store gives the offset in the item it is attached to. A base means nothing inside
  compressed data, where snapshots show `base=-`.
- A store whose signature matched but that can't be parsed gets a message saying why: its size, its header,
  or what follows the header.
