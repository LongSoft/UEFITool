# Offsets of strings and forms

A driver with a setup page or other texts for the user has them in packages inside of its code or data. Its file can have
a raw section that says where they are, so that tools find them without running the driver.

- **Code:** `uefi_package_offsets.h` has the structure, `uefi_package_offsets.cpp` the parser,
  `uefi_package_offsets_tests.cpp` the tests.
- **Items:** none. The info of the raw section shows the offsets.

## Example

```
Offsets of strings in the driver: 13EC0h
Offsets of forms in the driver: 15090h, 16210h
```

## Layout

Records of 24 bytes:

| Offset | Size | What |
|--------|------|------|
| 0 | 16 | what is there: 8913C5E0-33F6-4D86-9BF1-43EF89FC0666 for strings, D0BC7CB4-6A47-495F-AA11-710746DA06A2 for forms |
| 10h | 8 | offset in the file of the driver, which is the body of the PE32 section next to this one |

It is an offset in the file, not an address. Both are the same only where the file and the memory have the same alignment.

At the offset are 4 bytes with the size of all packages including these bytes, then the packages. Each starts with its
size in 3 bytes and its type in one: 04h for strings, 02h for forms. A driver has one package of strings for each
language, and one record for each of its files with forms.

## How it is found

By the size of the section, which has to be the one of 1 to 64 records, and by the GUIDs of all records.

## What isn't verified

Some firmware has offsets that lead to other data of the driver. The info shows them as they are, and there is no message,
because the driver itself doesn't use these records.
