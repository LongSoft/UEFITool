# Intel microcode

Updates of the microcode in Intel's processors. The firmware holds one for each kind of processor the board takes.

- **Code:** `intel_microcode.h` has the structures with all their fields, `intel_microcode.cpp` the parser,
  `intel_microcode_tests.cpp` the tests.
- **Items:** one item for each update, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `IntelMicrocode` | none | Intel microcode |

## Where it is

- **In raw areas:** mostly in a raw file or section, one update after the other.
- **In an NVRAM volume,** next to the stores.
- **In a volume of its own** on Apple's boards: its header, empty bytes up to 100h, then the updates. Its file system GUID
  is Apple's or all zeros.

The FIT has an entry for each update the processor can load from it.

## Example

```
Name               Type               Subtype   Text
Intel microcode    Intel microcode
```

Its info:

```
Date: 2020-06-15
CPU signature: 000906A3h
Revision: 0000042Ah
Minimal update revision: 00000000h
CPU platform ID: 00000080h
Checksum: 5E2C1D34h, valid
Extended header entries: 1
Extended header checksum: 9A0C2F11h, valid
CPU signature #1: 000906A2h
CPU platform ID #1: 00000080h
Checksum #1: 5E2C1D35h, valid
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `INTEL_MICROCODE_HEADER` | revision, date, processor, platforms, checksum and both sizes |
| 30h | | the data, which are encrypted: `DataSize` bytes |
| behind the data | `INTEL_MICROCODE_EXTENDED_HEADER` | number of further processors and a checksum; not in every update |
| behind that | `INTEL_MICROCODE_EXTENDED_HEADER_ENTRY` | signature, platforms and checksum of each of them |

`TotalSize` covers all of it and is a multiple of 400h.

Old updates leave both sizes at 0. They have 2000 bytes of data and no further processors, so they are 800h bytes long.

## How it is found

By the first DWORD of the header, which is 1, at any offset of a raw area. As 1 is a common number, the other fields have to
make sense too: the revision of the loader is 1, the date is one from 1990 to 2049 in BCD, and both sizes fit together.
An update with both sizes at 0 has to have the right checksum as well.

## What is verified

- **The checksum of the update:** all its DWORDs sum up to 0.
- **The checksum of the table** with further processors: its DWORDs sum up to 0.
- **The checksum of each of those processors:** it is the one the update would have with that processor in its header and
  without the table.

Intel's signature is inside the encrypted data, so it can't be verified.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| UCODE-001 | error | Invalid microcode checksum ..., should be ... | the update was changed, or its checksum is wrong |
| UCODE-002 | error | Extended header of size ... (...) found, but it's damaged or has unknown format | the bytes behind the data aren't a table of processors |
| UCODE-003 | error | Invalid checksum in the extended header of the microcode | the one of the table of processors, or of one of the processors |

An update whose sizes contradict each other becomes a padding, with the message RAW-003.

UCODE-001 and UCODE-003 are right for an update that was made useless on purpose. Its processor is changed to one that
doesn't exist, such as 000C0662h to 00FF0662h, in the header, in the data and in the table, and the checksums stay the
old ones. With the old number in all three places they are right again.

## Decisions

- **The item has no header of its own:** the whole update is its body, because the checksum covers all of it.
- **At most 16 further processors are listed,** the rest is only counted, with those of a wrong checksum, which get the
  message all the same. The number of them is bounded only by the size of the update.

## Not done yet

Nothing.

## Not known

What the data hold.

## For the image builder

- An update is never changed, only replaced as a whole. Updates can also be added and removed.
- A new one goes next to the update that the user chose, or to the first empty place with enough room that the FIT of
  that update lists already. A place that only the FIT of another copy of the BIOS lists isn't for it. It has to be a
  whole update with the right checksum. Without gaps between the old ones it begins at a multiple of 400h, else it is
  aligned as they are.
- Only an update that a FIT leads to can go, and not the last one of a FIT. Those behind it move up if they follow it
  without a gap. In slots with gaps they stay, and its slot is empty.
- If the new one has another size, the updates behind it move, and the entries of every [FIT](intel_fit.md) follow
  them. An update moves only if an entry of a FIT leads to it, as nothing else tells how firmware finds it.
- An update moves by a multiple of the largest power of two that the addresses of all updates next to it share, so
  that slots of the same size stay slots. AMI's [table](../ami/ami_microcode_table.md) can ask for more.
- The room comes from the empty bytes behind the updates, and then from the pad files behind the file they are in.
  Empty bytes in front of data that the parser doesn't know count too, and the data stay where they are. So does the
  part of an empty pad file in front of the first place that something points at, such as an entry of a FIT for an
  update that is added later.
- An update stays in front of a block that a top swap exchanges, and doesn't get from one of these blocks into the
  other. After a swap, other bytes are at its addresses. The FIT pointer of a second boot block shows how large the
  blocks are.
- An update keeps its size where the builder can't move what follows it: in packed data, in a coreboot file and in a
  microcode volume of Apple. The last item of a raw file or section is the exception. The same goes for updates for AMD
  processors, which are often a part of an executable.
