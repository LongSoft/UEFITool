# Formats of UEFI

Formats that EDK2 or the UEFI specifications define and that any vendor can use. Volumes hold files, files hold sections,
and sections hold volumes, executables, dependency expressions and the other formats here. Default settings and an NSDB store
hold a VSS2 store, and an FMP capsule can hold a PKCS#7 signature.

Each format's header has its structures and GUIDs. UEFI's certificates, which signed sections, capsules and
volume entries hold, are in `uefi_section.h`, with the names of the section types; the names of the file types
and the reset vector at the end of the volume top file are in `uefi_file.h`. The GUID helpers and 24-bit sizes
are in `common/utility.h`.

## Formats

| Format | What it is |
|--------|------------|
| [Volumes](uefi_volume.md) | the containers of the firmware's files |
| [Files](uefi_file.md) | drivers, applications and data in a volume, named by a GUID |
| [Sections](uefi_section.md) | the parts of a file, compressed, signed or plain |
| [ACPI tables](uefi_acpi.md) | what the firmware tells the operating system about the platform |
| [Dependency expressions](uefi_depex.md) | which drivers a driver waits for |
| [PE32 and TE images](uefi_pe.md) | executables of drivers and applications |
| [Option ROMs](uefi_option_rom.md) | drivers for a device from before UEFI |
| [Capsules](uefi_capsule.md) | updates of the firmware, with the image and a header |
| [FMP capsules](uefi_fmp_capsule.md) | updates for the firmware management protocol |
| [PKCS#7 signatures](uefi_pkcs7.md) | signatures in UEFI certificates, of data kept apart from them |
| [Secure Boot keys](uefi_secure_boot_keys.md) | the certificates and hashes that Secure Boot trusts or forbids |
| [Firmware image descriptors](uefi_image_descriptor.md) | what an update is matched against |
| [FTW store](uefi_ftw.md) | what the firmware was about to write to the flash |
| [Default settings](uefi_default_settings.md) | default settings for several boards, with a section for each |
| [NSDB store](uefi_nsdb.md) | default settings for variants of a board |
| [Offsets of strings and forms](uefi_package_offsets.md) | where a driver has its texts and setup pages |
| [PCD databases](uefi_pcd_database.md) | settings the firmware was built with |
| [Startup AP data](uefi_startup_ap.md) | jump that starts the other processors |
| [VSS and VSS2 stores](uefi_vss.md) | UEFI variables |
| [Volume templates](uefi_volume_template.md) | the headers of an empty NVRAM volume |
| [Volume entries](uefi_volume_entry.md) | name, used size and signature of a volume |
| [Build paths](uefi_build_path.md) | where a module was built, and its name |
| [Trusted key hashes](uefi_trusted_key_hash.md) | the keys a module accepts for RSA2048/SHA256 signatures |
