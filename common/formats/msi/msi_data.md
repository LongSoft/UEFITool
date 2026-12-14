# MSI data in PE32 sections

MSI's firmware has PE32 sections that hold no executable: packs of pictures, and the data of a board (tag `$MsI$`).

- **Code:** `msi_data.h` has the structures with all their fields, `msi_data.cpp` tells what a section holds,
  `msi_data_tests.cpp` the tests.
- **Items:** none of its own. The section gets a text and a line in its info.

## Where it is

In PE32 sections of freeform files.

## Example

```
Name                   Type       Subtype        Text
PE32 image section     Section    PE32 image     MSI picture pack
PE32 image section     Section    PE32 image     MSI board data
```

The info of the first one ends with `Pictures: 2`, the one of the second with `Board: ms7788-0A`.

## Layout

A pack of pictures:

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `MSI_DATA_SIGNATURE` | 5 characters |
| 5 | 2 bytes | the number of pictures |
| 7 | `MSI_PICTURE_HEADER` (6 bytes) and a picture, for each | the number of the picture from 1 on, its size |

The data of a board:

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `MSI_DATA_SIGNATURE` | 5 characters |
| 5 | 7 bytes and a zero | not known |
| 0Dh | the name | up to 10h characters, such as `ms7788-0A` |

## How it is found

The parser of PE32 sections asks for it when a section doesn't begin like an executable. The pictures of a pack have
to be numbered from 1 on and have to fill the section, and the name of a board has to begin with `ms`.

## What is verified

Nothing.

## Messages

None. A section that is neither of both gets the message about its DOS signature (PE-003).

## Decisions

- **The section keeps its type**, because the firmware says it is a PE32 section. The text says what it holds.

## Not done yet

The pictures of a pack have no items.

## Not known

The bytes in front of the name of a board, and the data behind it.

## For the image builder

A picture of another size needs its new size in front of it, and nothing else in the section changes.
