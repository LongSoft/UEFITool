# AMI Boot Guard settings

What the build of AMI firmware makes the manifests of Intel Boot Guard from: the values of the boot policy, and the
addresses of the parts of the image that its hashes cover. The build leaves them in the image. The processor doesn't
read them, it reads the [boot policy](../intel/intel_boot_policy.md) that was made from them.

- **Code:** `ami_boot_guard_settings.h` has the structures, `ami_boot_guard_settings.cpp` the parser,
  `ami_boot_guard_settings_tests.cpp` the tests.
- **Items:** one for the settings of each boot block. The end mark is the tail of the last one.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `AmiBootGuardSettings` | `PrimaryAmiBootGuardSettings`, `BackupAmiBootGuardSettings` | AMI Boot Guard settings |

## Where it is

In the raw section of the file 4B14BD9E-1112-4DA0-BBF3-6B34CE39E772. The primary settings come first, those of the
backup follow in images with a second boot block for a [top swap](../intel/intel_fit.md), and the end mark is last.

## Example

```
Name                      Type                      Subtype
AMI Boot Guard settings   AMI Boot Guard settings   Primary
AMI Boot Guard settings   AMI Boot Guard settings   Backup

Version: 4
Boot policy version: 25h
PBET value: 0Fh
IBB flags: 00000190h
MCH BAR: FEDC0000h
VT-d BAR: FA000000h
Boot block: FFF80000h, 80000h bytes
IBB start: FFAA0000h
Further range: FF9C0000h, E0000h bytes
ACPI base offset: 1800h
Power management base: FE000000h
Signing script: NOUSE
```

## Layout

All fields up to 108h, `AMI_BOOT_GUARD_SETTINGS`, are at the same place in the versions 1, 3 and 4:

| Offset | Size | What |
|--------|------|------|
| 0 | 8 | signature, `_BTGPARV` for the primary settings and `_BTGDUAL` for the backup |
| 8h | 1 | version |
| Fh | 1 | version of the boot policy |
| 14h | 1 | PBET value |
| 15h | 4 | IBB flags |
| 19h | 4 | MCH BAR |
| 1Dh | 4 | VT-d BAR |
| 31h | 4 + 4 | address and size of the boot block |
| 39h | 4 | address at which the IBB starts, 0 if it is only the boot block |
| 79h | 4 | ACPI base offset |
| 7Dh | 4 | power management base |
| 100h | 4 + 4 | address and size of a further range |

The settings end with a field of 300 bytes for the path of the script that signs the manifests, which starts at 110h in
version 1, at 115h in version 3 and at 12Fh in version 4. `NOUSE` stands there when no script is used. The end mark,
`AMI_BOOT_GUARD_END`, is `_BTGTAIL` with three zeros behind it.

- **How the fields are known:** by their values, which are those of the boot policy in the same image. Only the low four
  bits of the IBB flags can differ from it.
- **The further range** ends where the IBB starts in most settings, or where the boot block starts if the IBB is only
  that. It is likely what the firmware verifies itself later.
- **The backup** has the same values as the primary settings, apart from the addresses. These are for the
  second boot block and the volumes that belong to it.

## How it is found

By the signature together with a known version, anywhere in a raw area. The whole settings have to be there.

## What is verified

Nothing. The structure has no checksum. A difference between the settings and the boot policy isn't reported, as only
the policy counts.

## Messages

None.

## Decisions

- **Only the versions 1, 3 and 4.** The versions from 16 up are older. They have other sizes and other places for
  the fields, which aren't known, so they stay plain data.

## Not known

- **The other fields**, among them 48 bytes at CAh that are the same in all settings of these versions.
- **What a structure with the signature `_BTGPARA` holds.** It is older too, and stays plain data.
