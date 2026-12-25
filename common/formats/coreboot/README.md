# Formats of coreboot

Formats of coreboot images, which hold no UEFI volumes, or only those of a payload. Firmware of embedded controllers has a
flash map too.

## Formats

| Format | What it is |
|--------|------------|
| [CBFS](coreboot_cbfs.md) | file system with the stages, the payload and their data |
| [Coreboot archive](coreboot_archive.md) | files with names, such as pictures, in a CBFS file |
| [Flash map](coreboot_flash_map.md) | names, places and sizes of the areas of the flash |
| [Google binary block](coreboot_gbb.md) | the root key of Google's verified boot, with flags and the hardware ID |
| [Verified boot block](coreboot_vboot.md) | the key and the signatures of Google's verified boot |
