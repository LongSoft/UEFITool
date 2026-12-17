# Dell component list

Dell's firmware keeps a list of the firmware components of the machine: the BIOS, the embedded controller, the ME
update, port controllers and more, each with a GUID, a version and a name.

- **Code:** `dell_component_list.h` has the structure of a record, `dell_component_list.cpp` the parser,
  `dell_component_list_tests.cpp` the tests.
- **Items:** one for each record, named by the component's name.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `DellComponent` | | Dell component, with the component's name as text |

## Where it is

In the raw section of the file F9538723-8852-4A1A-BB8D-439947891214, which is in compressed data. The records follow
each other and fill the section.

## Example

```
Name                  Type             Text
Raw section           Section
    Dell component    Dell component   System BIOS
    Dell component    Dell component   Embedded Controller
```

The info of a record:

```
Name: System BIOS
GUID: 7EC6C2B0-3FE3-42A0-A316-22DD0517C1E8
Version: A.14 (10.14.0.0)
```

## Layout

| Offset | Size | What |
|--------|------|------|
| 0 | 4 | 1 |
| 4 | 10h | GUID of the component |
| 14h | 2 each | the four parts of the version |
| 1Ch | 1 each | how each part of the version is written |
| 20h | 2 | length of the name in characters, without the zero at its end |
| 22h | | the name in UCS-2, with a zero at its end |

How a part of the version is written:

- `N`: a decimal number.
- `A`: a digit of base 36, so 10 is A and 23 is N.
- a space: the part isn't used, and holds 0.

## How it is found

By the GUID of its file. Only records that fill the raw section exactly, each with 1 in its first field and a zero at
the end of its name, are shown as components; any other data in the section is parsed as before.

## What is verified

Nothing. The list has no checksum.

## Messages

None.

## Decisions

- **No item for the list:** the records fill the raw section, so they are its children.
- **The version:** the info shows the parts as their kinds say, joined by dots, and the four numbers as stored in
  parentheses. How Dell's tools join the parts isn't known: Dell names its BIOS versions both `A14` and `1.9.0`.
- **Spaces at the end of a name** aren't shown.

## Not known

- What the first field means. It holds 1 in every record known, and a record with another value isn't parsed.
