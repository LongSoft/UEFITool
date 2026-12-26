# Formats of Phoenix

Phoenix SecureCore firmware comes in two forms. Older images have a flash directory instead of FFS volumes. Newer ones have
FFS volumes, and a file with the hashes of parts of the flash.

## Formats

| Format | What it is |
|--------|------------|
| [Phoenix volumes](phoenix_volume.md) | ranges, files, variables and blocks of older images |
| [Phoenix hash files](phoenix_hash_file.md) | hashes of parts of the flash in newer images |
| [Phoenix flash map](phoenix_flash_map.md) | ranges of the flash in newer images |
| [EVSA store](phoenix_evsa.md) | UEFI variables |
| [Phoenix's key file](phoenix_key_file.md) | key that updates are verified with |
| [CMOS map](phoenix_cmos_map.md) | places of settings in the CMOS memory |
| [CMDB store](phoenix_cmdb.md) | chunks and strings of unknown meaning |
