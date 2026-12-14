# Firmware image descriptor

Firmware that can be updated with a capsule carries a description of itself: which kind of image it is, its version, and
the lowest version it can be replaced with. The code that installs an update compares the capsule with it.

- **Code:** `uefi_image_descriptor.h` has the structure, `uefi_image_descriptor.cpp` the parser,
  `uefi_image_descriptor_tests.cpp` the tests.
- **Items:** one for the descriptor.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `ImageDescriptor` | none | Firmware image descriptor, with the name of the image as text |

## Where it is

In a raw section of the file 90B2B846-CA6D-4D6E-A8D3-C140A8E110AC, in a volume that runs before the memory is set up. An
image has a copy for each place that needs it.

## Example

```
Name                        Type                        Text
Firmware image descriptor   Firmware image descriptor   ClientAmdPlatformFd
```

Its info:

```
Image type ID: 62AF20C0-7016-424A-9BF8-9CCC86584090
Image index: 1
Image ID: 4446324B44454E52h
Image ID name: ClientAmdPlatformFd
Version: 2h (2)
Version name: Unknown
Lowest supported version: 1h (1)
Package version: FFFFFFFFh
Package version name: Unknown
Image size: 4000000h
Supported attributes: 0Fh
  updatable
  reset required
  authentication required
  in use
Attribute settings: 0Fh
  updatable
  reset required
  authentication required
  in use
```

## Layout

| Part | What |
|------|------|
| `UEFI_IMAGE_DESCRIPTOR` | the tag `SFID`, both sizes, and the fields of the description |
| strings | names of 16-bit characters, at the offsets the structure has for them |

## Decisions

- **The header has exactly the size of the structure.** The tag alone has four letters, which turn up in other data too.
- **A name whose offset leads out of the descriptor has no line.** The other fields don't depend on it.
- **The result of the last update isn't shown.** Both fields are zero in an image, and are filled in at run time.

## For the image builder

The version is in the descriptor as a number and as a string. An image built with another version needs both, and an
update is refused by firmware whose lowest supported version is higher.
