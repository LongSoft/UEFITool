# Intel firmware interface table (FIT)

Intel's processors read this table before they run any code of the BIOS. It says where the microcode updates, the
startup ACM and the manifests of [Boot Guard](intel_boot_guard.md) are.

- **Code:** `intel_fit.h` has the structures, `intel_fit.cpp` the parser, `intel_fit_tests.cpp` the tests.
- **Items:** the table, and one item for each entry. Types "FIT" and "FIT entry".

The parser works in three steps:

1. `parseIntelFit` adds the items, for every FIT the search finds. They show what the table itself says.
2. `followIntelFit` finds the FIT that the processor reads, once the addresses of the image are known. It adds to the
   items what the entries lead to, and verifies the parts of Boot Guard.
3. It then follows the microcode entries of all other FITs, see below.

## Where it is

- The FIT pointer is a 32-bit address, 40h bytes below 4 GB. In most images that is the end of the last VTF, the volume
  top file with the reset vector.
- Some images have reset code of their own behind the last volume, so the last VTF doesn't end at 4 GB. If its pointer
  leads to no FIT, the one at the end of the image is tried, and a message says so.
- The dump of a flash can lack the volume with the VTF. With a flash descriptor at its start it is a whole flash, so the
  pointer at its end is followed if it leads to a FIT, and the addresses of all items follow from it. An update can have
  the flash in parts, so there its end tells nothing.
- The FIT itself is mostly in a raw or padding file of its own. Some vendors have it in the data of an executable, which
  is split around it then.
- A second boot block, which a top swap exchanges with the first one, has a pointer and a FIT of its own. Its FIT says
  which pointer leads to it.

## FITs that the processor doesn't read first

For them, the references of their microcode entries are added, so that microcode can move and all entries still lead to
it. Of the other entries, only the [key manifest](intel_key_manifest.md) and the [boot policy](intel_boot_policy.md) of a
second boot block are followed. Their items say what came out, and the Security tab tells only of the first ones:

- **The FIT of a second boot block** is on a recovery path, as the processor reads it after a top swap. If its pointer
  holds the address the FIT has after the swap, the addresses of its entries are taken for then as well
  (`SwappedPhysicalAddress`). That only makes a difference for updates in the two boot blocks.
- **A FIT in a copy of the whole BIOS**, such as HP's backup of the boot block, has no pointer that leads to it. Its
  entries hold the addresses of the original. If an update lies as far from this FIT as the entry's target lies from a
  FIT with a pointer, the entry belongs to that update, and its reference has the distance between the two FITs
  (`copyDistance`). So the copy stays right when the updates of the original move, and the other way round. If all
  such entries of the FIT have the same distance, the ones without an update lead to the empty places of the copy.
- **Any other FIT without a pointer** is mostly a copy of the table alone. Its entries get a reference only if they
  lead to the start of an update. It doesn't prove that firmware finds the update there, so one that no other FIT names
  keeps its pin.

## Example

The FIT that the processor reads:

```
Entry count: 9
Version: 0100h
Checksum: 1Fh, valid
FIT address: FFF18030h
```

An entry for a microcode update. The lines from "Component size" on come from the update:

```
Type: 01h
Address: 00000000FFEA2000h
Size: 0h (0)
Version: 0100h
Checksum: 00h, not used
Component size: 4C00h (19456)
CPU signature: 000306C3h
Revision: 00000010h
Date: 2013-06-20
```

## Layout

The table is an array of `INTEL_FIT_ENTRY`, 16 bytes each:

| Offset | Size | Field |
|--------|------|-------|
| 0 | 8 | address of the component |
| 8 | 3 | its size, which many entries leave 0 |
| 0Bh | 1 | reserved |
| 0Ch | 2 | version, 0100h mostly |
| 0Eh | 1 | type in bits 0 to 6, bit 7 says that the checksum counts |
| 0Fh | 1 | checksum |

The first entry is the header. It has the signature `_FIT_   ` in place of the address, and the number of entries in
place of the size, itself included. Its checksum makes the sum of all bytes of the table zero.

| Type | What the entry leads to |
|------|-------------------------|
| 01h | a [microcode update](intel_microcode.md), or the empty room for one |
| 02h | the startup [ACM](intel_acm.md) |
| 03h | a diagnostic ACM |
| 04h | a [Platform Boot Policy](intel_platform_boot_policy.md) |
| 07h | a part of the BIOS that the startup ACM measures. Its size is in units of 16 bytes |
| 08h, 0Ah | a TPM or TXT policy, see below |
| 09h | a policy of the BIOS |
| 0Bh | the [key manifest](intel_key_manifest.md) of Boot Guard |
| 0Ch | the [boot policy](intel_boot_policy.md) of Boot Guard |
| 0Dh | the [FSP boot manifest](intel_fsp.md) |
| 30h to 70h | whatever the platform manufacturer wants |
| 7Fh | nothing, the entry isn't used |

An entry of another type with address 0 and size 0 is empty: there is room for the component, and none was put in.
Such an entry leads nowhere, and that isn't an error. Address 0 with a size is one.

An entry of a TPM or TXT policy of version 0 has no address. The policy is one bit behind an index register, and the
entry has the I/O ports, the index, the width of the access and the number of the bit (`INTEL_FIT_INDEX_IO_ADDRESS`).

## Entries of the platform manufacturer

Their types tell nothing, so the data has to prove what it is:

- [FASR manifests](../misc/fasr_manifest.md) are told by their signature.
- Microcode updates are told by their header and their checksum. The processor doesn't load them from such an entry.
- A range that the boot policy lists for the platform manufacturer gives its tag to the entry with the same address and
  size, such as "PMDA region _DXE". A region `_FBM` starts with a list of ranges, which the entry shows.

## How it is found

By its signature, at any offset of a raw area. Code that looks for a FIT has the signature too, so the header has to be
right: version 0100h, type 0, 2 to 256 entries, and no second header among them. The checksum proves nothing. Real
tables have it wrong, or say that it doesn't count.

The FIT that the pointer leads to is found by its address alone. If it is damaged, its messages are on the item it is
in. A wrong checksum of another FIT is only in its info, as the processor doesn't read it.

## Several manifests of one kind

A FIT lists one key manifest and one boot policy, and more are a fault of the image. Which of them the ACM and the CSME
take is up to them. So the first one that is in the image is verified if all of them have the same bytes, and none if
they differ. Never add a rule that takes the first or the last one. They are compared as far as they say themselves, as
the size in their entries could be too small and hide a difference.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| FIT-001 | warning | ... area at base ... is empty (...) | the entry leads to the room for a module or manifest, and there is none |
| FIT-002 | error | Not enough space to contain the whole FIT table | the header counts more entries than fit in the item |
| FIT-003 | error | FIT header size is 0 | |
| FIT-004 | error | Invalid FIT table checksum ..., should be ..., it was calculated with the ChecksumValid bit clear | a fault of the tool that built the image |
| FIT-005 | error | Invalid FIT table checksum ..., should be ... | the table was changed, or a tool got it wrong |
| FIT-006 | error | Invalid FIT header type | |
| FIT-007 | error | The FIT lists ... Key Manifests where one is allowed | see above |
| FIT-008 | error | The FIT lists ... Boot Policies where one is allowed | see above |
| FIT-009 | error | Second FIT header found, the table is damaged | the entries behind it aren't followed |
| FIT-010 | error | FIT entry #... not found in the image | no item is at its address, such as in packed data |
| FIT-011 | error | FIT entry #... of type ... points to ..., outside of the opened image | a part of the flash is missing, or the entry is wrong. Not for an empty entry. A warning in a capsule, which can hold the parts of the flash in another order |
| FIT-012 | info | FIT table candidate found, too small to contain real FIT | |
| FIT-013 | info | FIT table candidate found, but not referenced from the last VTF | a FIT that a second boot block leads to says so in its info instead |
| FIT-014 | info | FIT found at address ... | the one the processor reads, and the quickest way to it |
| FIT-015 | warning | ACM entry of the FIT leads to ... at base ..., and there is no ACM | the entry leads to a volume or to a FIT |
| FIT-016 | error | The FIT counts ... entries, at most 256 are followed | no real table is as long, and none of its entries is followed |

The messages about what the entries lead to are in the documents of those formats.

## Not known

- Types 06h, 10h, 1Ah to 1Dh and 2Ch to 2Fh have a name, but nothing of what they lead to is shown.
- What the entries of types 03h and 09h lead to isn't read either.

## For the image builder

- The FIT pointer and the address of each entry are references, which have to follow the parts they lead to. The
  builder does that for microcode updates, in every FIT. Everything else that an entry leads to stays in its place.
- An entry can lead to an empty place, where an update can be added later. No update moves over it, and the address
  stays.
- A new update gets an entry right beside that of its neighbour, in every FIT that has one. It is a copy with the new
  address, and states a size and a checksum only if the old one does. The entry of an update that goes is taken out.
- The FIT stays where it is. A new entry takes the place of an unused one (type 7Fh), or the empty bytes right behind
  the table. Without either, there is no room for it. Entries that go leave empty bytes. This is so in a volume too, where
  a FIT can lie between other data instead of files.
- The CPU reads the FIT before it runs any code, so the FIT and the startup ACM are on the recovery path.
- The checksum has to be calculated again after any change, unless bit 7 of the type says that it doesn't count.
