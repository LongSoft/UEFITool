# Formats of Qualcomm

Boards with a Snapdragon processor start from signed ELF files. Each of them is one of the boot loaders, and some hold
FFS volumes: the first loader, and the UEFI image it starts.

## Formats

| Format | What it is |
|--------|------------|
| [Qualcomm image](qualcomm_image.md) | an ELF file with its segments, one of which has the hashes of the others |
| [Hash segment](qualcomm_hash_segment.md) | the hashes, metadata and signatures of an image |
| [VAR2 store](qualcomm_var2.md) | the UEFI variables, in the flash between the images |
