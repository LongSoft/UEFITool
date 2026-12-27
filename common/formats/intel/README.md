# Formats of Intel

Formats of Intel's platforms.

## Which format leads to which

- An [Intel image](intel_image.md) starts with a [flash descriptor](intel_flash_descriptor.md), which places its
  regions. The BIOS region holds the volumes, and the ME region the firmware of the ME.
- The [FIT](intel_fit.md) leads to the microcode, the startup ACM, the manifests of Boot Guard and the FSP boot manifest.
- The [FSP boot manifest](intel_fsp.md) covers what the ranges of a Boot Policy leave out, and ends with a [key
  signature](intel_key_signature.md), as the manifests of Boot Guard do.
- The [BIOS info table](intel_bios_info.md) says where the manifests of Boot Guard and the microcode are, as the
  [FIT](intel_fit.md) does.
- The hash of the key that signs [PFR blocks](intel_pfr.md) can be in the [firmware of a
  controller](../controllers/controller_firmware.md). The [pages](intel_pfr_update.md) of an update capsule make up an
  [Intel image](intel_image.md).
- The startup [ACM](intel_acm.md) starts the chain of [Boot Guard](intel_boot_guard.md), which the FIT leads to. The
  [key manifest](intel_key_manifest.md) is its next part, and can have the hash of the root key of PFR too. The [boot
  policy](intel_boot_policy.md) ends it. Platforms without a chipset read the hash that starts the chain from a
  [Platform Boot Policy](intel_platform_boot_policy.md) instead of fuses.
- [Microcode](intel_microcode.md) is found by the FIT, which has an entry for each update.
- A video BIOS, which is an [option ROM](../uefi/uefi_option_rom.md), holds a [video BIOS table](intel_vbt.md) too.
- An ME region starts with a [partition table](intel_fpt.md) or an [IFWI layout](intel_ifwi.md), whose data
  partition starts with a partition table and whose boot partitions with a [BPDT](intel_bpdt.md). The partitions of
  both tables lead to [CPD partitions](intel_cpd.md), and on ME 6 to 10 to [code partitions](intel_me_code.md) that
  start with a manifest.
- A CPD partition holds a [manifest](intel_me_manifest.md), whose [extensions](intel_cse_extension.md) say what the
  partition and its modules are, and hold [hashes](intel_cpd_hashes.md) of both. One of them covers a file of the [CSE
  file system](intel_cse_fs.md), which is in a data partition.
- Server flash without a PCH keeps an [$IMD image directory](intel_imd.md) in region 2 instead of an ME region.

## Formats

| Format | What it is |
|--------|------------|
| [Firmware interface table](intel_fit.md) | what the processor needs before the BIOS starts |
| [Intel PFR blocks](intel_pfr.md) | signed blocks of the platform firmware resilience |
| [Pages of Intel PFR update capsules](intel_pfr_update.md) | what an update of the platform firmware resilience writes to the flash |
| [Intel FSP boot manifest](intel_fsp.md) | hashes of the parts of the firmware support package |
| [FSP info header](intel_fsp_info.md) | what a component of the firmware support package is |
| [FSP settings](intel_fsp_settings.md) | the settings a component of the firmware support package was built with |
| [PPAM](intel_ppam.md) | the monitor in SMM that reports what SMM code can reach, and its signed manifest |
| [Intel key signature](intel_key_signature.md) | public key and signature at the end of a manifest |
| [BIOS Guard script](intel_bios_guard.md) | signed script the processor runs to write to the flash |
| [BIOS ID](intel_bios_id.md) | board, version and build time of the BIOS |
| [BIOS info table](intel_bios_info.md) | parts of the flash, for the BIOS itself |
| [HII string packs](intel_string_packs.md) | strings of older drivers, in sections of type 1Ch |
| [P-unit firmware](intel_punit_firmware.md) | code of the power unit of Cedarview processors |
| [Thunderbolt firmware](intel_thunderbolt_firmware.md) | firmware of Thunderbolt controllers and retimers, from their own flash chip |
| [Intel video BIOS table](intel_vbt.md) | settings of the board's displays |
| [Intel microcode](intel_microcode.md) | updates of the microcode in the processors |
| [Intel ACM](intel_acm.md) | signed modules of code, such as the one that starts Boot Guard |
| [Boot Guard](intel_boot_guard.md) | what its modules and manifests share |
| [Boot Guard key manifest](intel_key_manifest.md) | hashes of the keys that sign other parts |
| [Boot Guard boot policy](intel_boot_policy.md) | hashes of the parts of the BIOS that run first |
| [Platform Boot Policy](intel_platform_boot_policy.md) | the hash of the first key of Boot Guard, on platforms without a chipset |
| [ME region layouts](intel_ifwi.md) | how an ME region places its partitions |
| [ME partition tables](intel_fpt.md) | the partitions of an ME region |
| [BPDT](intel_bpdt.md) | the partitions of boot partitions and of some BIOS regions |
| [CPD partitions](intel_cpd.md) | code partition directories of ME 11 and later |
| [Intel ME manifests](intel_me_manifest.md) | signed manifests of ME, TXE and CSE firmware |
| [Hashes of CSE partitions](intel_cpd_hashes.md) | hashes a CSE partition holds of itself and its modules |
| [CSE manifest extensions](intel_cse_extension.md) | what a CSE manifest says about its partition and modules |
| [CSE file system](intel_cse_fs.md) | the files with the settings and the state of the CSE |
| [ME 6 to 10 code partitions](intel_me_code.md) | manifests and modules of code partitions before CSE |
| [Intel image](intel_image.md) | the regions of an Intel flash and the data between them |
| [Flash descriptor](intel_flash_descriptor.md) | the regions, masters, straps and flash chips of an Intel image |
| [$IMD image directories](intel_imd.md) | the parts and versions an image of server flash without a PCH was built from |
