# FSP info header

Intel's firmware support package (FSP) is code that sets up the processor, the memory and the chipset. It comes as one
or several components, each a few volumes. The info header describes a component and says where its functions are.

- **Code:** `intel_fsp_info.h` has the structures, `intel_fsp_info.cpp` the parser, `intel_fsp_info_tests.cpp` the
  tests.
- **Items:** one item for the info header with the two headers behind it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `FspInfoHeader` | `FspTInfoHeader` and the others | FSP info header, with the image ID as text |

| Subtype | Component |
|---------|-----------|
| `WholeFspInfoHeader` | an FSP that isn't split, as before header revision 3 |
| `FspTInfoHeader` | FSP-T, sets up temporary memory |
| `FspMInfoHeader` | FSP-M, sets up the memory |
| `FspSInfoHeader` | FSP-S, sets up the rest of the silicon |
| `FspOInfoHeader` | FSP-O, the part of the board's manufacturer |
| `UnknownFspInfoHeader` | any other number, such as 4 for FSP-I, which sets up SMM from version 2.4 of the specification on |

## Where it is

In a raw section of the raw file 912740BE-2284-4734-B971-84B027353F0C, which is the first file in the first volume of a
component.

## Example

```
Name              Type              Subtype   Text
FSP info header   FSP info header   FSP-T     $ADLFSP$
```

Its info:

```
Spec version: 2.3
Header revision: 6
Image ID: $ADLFSP$
Image revision: 12.0.101.112
Image size: 10000h (65536)
Image base: FFEF0000h
Image attributes: 0003h (graphics, dispatch mode)
Component attributes: 1003h (release, official)
Configuration offset: 5E3Ch
Configuration size: E0h (224)
TempRamInit offset: 3DBh
Producer ID: OEMPRO
Producer revision: 1h
Producer data size: 14h (20)
Patches: 0
```

## Layout

| Structure | What |
|-----------|------|
| `INTEL_FSP_INFO_HEADER` | the tag `FSPH`, the component, its size and address, and the offsets of its functions |
| `INTEL_FSP_EXTENDED_HEADER` | the tag `FSPE`, who built the component, and data of theirs |
| `INTEL_FSP_PATCH_TABLE` | the tag `FSPP` and the number of patches, each a `UINT32` behind it |

- All offsets count from the start of the component. A function that a component doesn't have is at offset 0, and has no
  line in the info.
- What the offsets lead to can lie in a volume behind the one with the header. It stays in its place when an image
  is changed, and so does the header.
- The info header grew with its revisions: 48h bytes up to revision 4, then 4Ch, 50h and 58h. Its own length says which
  fields are there.
- From revision 6 on, the revision and the build number of the component have 16 bits. Their high bytes are in a field
  of their own.
- The length in the patch table covers the patches in some components, and only the table in others.

## How it is found

By the tag `FSPH`, with a length of 48h to 100h bytes, reserved bytes that are zero, and a revision. The other two
headers belong to the item if they follow right behind and fit in the data.

## Decisions

- **The three headers are one item.** They describe the same component, and none has data of its own that could be
  parsed.
- **A wrong image base is no message.** A component that runs from memory, or that is moved before it starts, has the
  address it was built for, and not the one it has in the flash.

## Not known

- FSP-I has no subtype of its own, and its [settings](intel_fsp_settings.md) aren't found, as no image with one is
  known.
- What the producer's data behind the extended header means.
