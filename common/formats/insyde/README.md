# Formats of Insyde

Insyde's firmware, InsydeH2O, keeps some data in the flash outside of files. Each format has a tag of its own, and none leads
to another one, except that a stored file with a hash belongs to the stored capsule next to it.

## Formats

| Format | What it is |
|--------|------------|
| [Insyde version table](insyde_version_table.md) | version of the BIOS and time of the build |
| [Insyde FDC store](insyde_fdc.md) | settings the firmware was delivered with |
| [Insyde flash device map](insyde_flash_device_map.md) | areas of the flash and their hashes |
| [Insyde DMI store](insyde_dmi_store.md) | fields of the SMBIOS tables changed for one machine |
| [Insyde's key file](insyde_key_file.md) | keys that updates are verified with |
| [Insyde software list](insyde_software_list.md) | list of the software the firmware is made of |
| [Insyde stored file](insyde_stored_file.md) | backup of the BIOS, capsule for the ME, and the hash of that capsule |
| [Insyde $HS2, $HCS and $HSS blocks](insyde_blocks.md) | small blocks behind the files of a volume |
| [Firmware of keyboard controllers in laptops with Insyde's BIOS](insyde_keyboard_firmware.md) | firmware of the keyboard controller |
| [Insyde's SBB digest](insyde_sbb_digest.md) | hash of the firmware in front of the boot block |
