# Build paths of modules

The linker writes the path of the debug file into each PE image it makes, and the path is kept when the image becomes a TE
image. It tells the name of the module, and how the source of the firmware is arranged.

- **Code:** `uefi_build_path.h` and `uefi_build_path.cpp` read the path, `uefi_build_path_tests.cpp` has the tests. The
  structures are with those of PE images in `common/peimage.h`.
- **Items:** none. The path is a line in the info of the image, and the name in it can become the text of the file.

## Example

The info of the PE32 section:

```
Build path: d:\code\Build\TigerLake\RELEASE_VS2015\X64\MdeModulePkg\Universal\PCD\Dxe\Pcd\DEBUG\PcdDxe.pdb
```

The info of its file, whose text is `PcdDxe`, if it has no UI section:

```
Module name: PcdDxe
```

## Layout

The debug directory is one of the data directories of the image: number 6 of a PE image, number 1 of a TE image. It is a
list of `EFI_IMAGE_DEBUG_DIRECTORY_ENTRY`. The one of type 2 leads to data that starts with a signature:

| Signature | Structure | Written by |
|-----------|-----------|------------|
| `RSDS` | `EFI_IMAGE_DEBUG_CODEVIEW_RSDS_ENTRY` | the linker of Microsoft's compilers |
| `NB10` | `EFI_IMAGE_DEBUG_CODEVIEW_NB10_ENTRY` | older ones, and EDK2's tools for other compilers |
| `MTOC` | `EFI_IMAGE_DEBUG_CODEVIEW_MTOC_ENTRY` | Apple's tools |

The path follows the structure and ends with a zero.

- In a PE image, the directory is found by its address through the section headers, and an entry has the file offset of its
  data.
- In a TE image, all addresses count from the start of the PE image it was made of. The file offsets in the entries are
  those of the PE image, so the address is used for the data as well.

## Decisions

- **The name in the UI section goes first.** It is the one the module was given, and the build path only has the name of a
  file. The text of a file comes from the path only if the file has no UI section.
- **A name that says nothing isn't shown as a name.** Some build systems name the file after a GUID or a hash. The path
  still has its line.
- **The path is shown as it is**, with the names of folders and people that are in it.
