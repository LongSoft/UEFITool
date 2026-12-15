# HII string packs

Older drivers of Intel keep their strings in a section of type 1Ch, the type that PI later gave to the dependency
expressions of MM drivers. The section holds string packs of the HII of Intel's Framework, one for each language.

- **Code:** `intel_string_packs.h` has the structure, `intel_string_packs.cpp` the parser,
  `intel_string_packs_tests.cpp` the tests.
- **Items:** none. The section is named "HII strings section", and its info shows the languages. The strings
  themselves aren't parsed.

## Example

```
Contents: HII string packs
Languages: eng, uqi
Zeros behind the list: 34932h (215346)
```

## Layout

A list of packs, each with this header:

| Offset | Size | What |
|--------|------|------|
| 0 | 4 | length of the pack |
| 4 | 2 | type: 2 for strings |
| 6 | 4 | offset of the language code in the pack, such as "eng" |
| 0Ah | 4 | offset of the printable name of the language, such as "English" |
| 0Eh | 4 | number of strings |
| 12h | 4 | attributes |

The offsets of the strings follow the header, 4 bytes each and counted from the start of the pack, then the strings
in UTF-16. The language code and its printable name are the first two strings. A header with a length of 0 ends the
list.

Some images keep only the languages that a board uses, updates as well as the flash of boards. The rest of the
section is zeros then, and the data checksum of its file no longer fits.

## How it is found

In every section of type 1Ch, before it is read as a dependency expression:
- every pack is a string pack that is longer than its header and ends in the section;
- its language code and printable name begin in the pack, and the code is 1 to 8 printable characters that end there;
- the header that ends the list follows the packs, and only zeros follow it.

Anything else is read as a dependency expression.

## What isn't verified

The strings, their offsets and the attributes.
