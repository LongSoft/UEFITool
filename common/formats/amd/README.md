# Formats of AMD

Formats of AMD's platforms.

## Which format leads to which

- An [AMD image](amd_image.md) holds one ROM or several banks, each with an [embedded firmware
  structure](amd_efs.md) at an offset the PSP looks at.
- The embedded firmware structure leads to the [directories](amd_psp_directory.md) of the PSP and the BIOS, and to
  the [firmware of the chipset](amd_chipset_firmware.md).
- The directories lead to each other and to [files](amd_psp_file.md). The BIOS binary is one of them, and holds the
  UEFI volumes, compressed or not.
- Keys among those files [sign](amd_psp_signature.md) the others, and certify each other.
- [Microcode](amd_microcode.md) is a file a BIOS directory lists, and is also found in an executable of the BIOS
  and in raw areas.

## Formats

| Format | What it is |
|--------|------------|
| [AMD image](amd_image.md) | the flash of an AMD board, its ROMs and banks |
| [Embedded firmware structure](amd_efs.md) | where the PSP starts, with pointers to the directories |
| [Directories](amd_psp_directory.md) | tables of the files of the PSP and the BIOS |
| [Files](amd_psp_file.md) | what the directories list, the BIOS binary among them |
| [Configuration blocks](amd_apcb.md) | settings of the board for the PSP |
| [Signatures](amd_psp_signature.md) | the keys of the PSP, and the signatures of keys and files |
| [Chipset firmware](amd_chipset_firmware.md) | firmware of the controllers in AMD's chipsets |
| [Microcode](amd_microcode.md) | updates of the processor's microcode |
