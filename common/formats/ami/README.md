# Formats of AMI

Formats of AMI's firmware, Aptio. Only the Aptio capsule header copy leads to another one: its map of the signed
areas is an AMI ROM layout, or a hashed ROM layout in newer images.

## Formats

| Format | What it is |
|--------|------------|
| [AMI DMI store](ami_dmi_store.md) | fields of the SMBIOS tables changed for one machine |
| [Aptio capsule header copy](ami_capsule_header.md) | the certificate that signs the image, and the areas it covers; it also verifies whole Aptio capsules |
| [AMI BIOS Guard package](ami_bios_guard_package.md) | an update in signed blocks, which BIOS Guard writes to the flash |
| [AMI Boot Guard settings](ami_boot_guard_settings.md) | what the build makes the manifests of Boot Guard from |
| [AMI firmware ID](ami_firmware_id.md) | which firmware the image holds, and when it was built |
| [AMI hash files](ami_hash_file.md) | hashes of parts of the image, which the firmware verifies |
| [AMI hashed ROM layout](ami_hashed_rom_layout.md) | areas of the image with their hashes, which the signature covers |
| [AMI ROM layout](ami_rom_layout.md) | areas the image was built with |
| [AMI sign-on](ami_sign_on.md) | the two messages the setup shows at start |
| [Microcode patch description table](ami_microcode_table.md) | how the microcode file is laid out |
| [NVAR stores](ami_nvar.md) | UEFI variables |
