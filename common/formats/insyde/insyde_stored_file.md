# Insyde stored file

A file that Insyde's firmware keeps in the flash, each with a header in front of it (tag `FDRS`). Known files are a
backup of the BIOS, the recovery capsule of the ME, and the hash of that capsule.

- **Code:** `insyde_stored_file.h` has the structures with all their fields, `insyde_stored_file.cpp` the parser and
  the checks, `insyde_stored_file_tests.cpp` the tests.
- **Items:** one item for each file. The volumes of the BIOS backup are below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `InsydeStoredFile` |  | Insyde stored file |

## Where it is

Between the volumes of the BIOS or in the PDR region of an Intel image, with erased bytes between the files.

## Example

```
Name                 Type                 Subtype   Text
Insyde stored file   Insyde stored file             MeHash.bin
Insyde stored file   Insyde stored file             MeRecov.Cap
Insyde stored file   Insyde stored file             BackupSbb.bin
    <volumes>        Volume               FFSv2
```

The info of the first one:

```
File name: MeHash.bin
State: FFFFFF3Fh
Capsule hash: valid
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `INSYDE_FILE_HEADER` (10h bytes) | signature, the sizes of the data and of the name, a state |
| 10h | the name | UTF-16 with a zero at the end |
| behind the name | the data | |

## How it is found

By `INSYDE_FILE_SIGNATURE` at any offset of a raw area. The name has to be printable, with its zero at the end, and the
data have to fit.

## What is verified

`MeHash.bin` holds the SHA-256 of the data of `MeRecov.Cap`, which is looked for among the items next to it. The info of
`MeHash.bin` says whether it is valid.

## Messages

| Number | Meaning |
|--------|---------|
| INS-001 | The stored hash isn't the one of the recovery capsule |

The numbers are listed in `../../messages.md`, as Insyde's smaller formats share their letters.

## Decisions

- **Only the backup of the BIOS is searched.** The recovery capsule stays data.
- **At most 16 files of an image are verified,** as damaged data must not take forever. The others say "the image
  has too many files with a hash".

## Not done yet

Nothing.

## Not known

What the bits of the state mean. It is FFFFFF3Fh in known images.

## For the image builder

A new recovery capsule needs its hash in `MeHash.bin`.
