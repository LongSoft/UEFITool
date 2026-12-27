# Picture lists

Pictures of a setup screen, one behind the other in a raw section. Firmware can have several such lists.

- **Code:** `picture_list.h` has the structure, `picture_list.cpp` the parser, `picture_list_tests.cpp` the tests.
- **Items:** a list with an item for each [picture](pictures.md). The header of a picture is its entry in the list,
  and the body is the picture itself.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `PictureList` |  | Picture list |

## Where it is

In the raw section of a freeform file.

## Example

```
Name              Type           Subtype   Text
Raw section       Section        Raw
  Picture list      Picture list
    WebP picture      Picture        WebP      416 x 259
    WebP picture      Picture        WebP      160 x 36
```

The info of the list:

```
Picture count: 9
```

## Layout

| Offset | What |
|--------|------|
| 0 | `PICTURE_LIST_ENTRY` (5 bytes): type 1 and the size of the picture |
| 5 | the picture |
| behind it | the next entry, without any alignment |
| the last 5 bytes | an entry of type 0 and size 0, the tail of the list |

## How it is found

Neither the type nor the size is enough to find a list by, so it has to fill a raw section: the data of each entry
have to be a whole picture of a kind the parser knows, and the entry without data has to end with the section. A
section that breaks one of these rules is searched for pictures like any other data.

## What is verified

Nothing. The list has no checksum.

## Messages

None.

## Not done yet

Nothing.

## Not known

Whether there are entries of other types. Nothing in the list says what each picture is for.

## For the image builder

A picture of the same size can be put in place of one. One of another size needs another size in its entry, which
the builder doesn't write, so it refuses that. The whole list can be replaced by one of any size.
