# FSP settings

The settings of a component of Intel's firmware support package (FSP), with the values the component was built with. The
boot loader copies them, changes what its board needs, and hands them to the component's functions. Intel calls them
the updatable product data (UPD).

- **Code:** `intel_fsp_settings.h` has the structures, `intel_fsp_settings.cpp` the parser, `intel_fsp_settings_tests.cpp`
  the tests.
- **Items:** one item for the settings. Its header is the part every platform has, and its body the settings of the
  platform.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `FspSettings` | `FspTSettings`, `FspMSettings` or `FspSSettings` | FSP settings, with the signature as text |

| Subtype | Component |
|---------|-----------|
| `FspTSettings` | FSP-T, sets up temporary memory |
| `FspMSettings` | FSP-M, sets up the memory |
| `FspSSettings` | FSP-S, sets up the rest of the silicon |

## Where it is

In the raw section of a raw file in a volume of the component, next to the file with the [FSP info header](intel_fsp_info.md).
The configuration offset and size in the info header lead to the same bytes. The files have one GUID for each
component:

| File | Component |
|------|-----------|
| 70BCF6A5-FFB1-47D8-B1AE-EFE5508E23EA | FSP-T |
| D5B86AEA-6AF7-40D4-8014-982301BC3D89 | FSP-M |
| E3CD9B18-998C-4F76-B65E-98B154E5446F | FSP-S |

## Example

```
Name           Type           Subtype   Text
FSP settings   FSP settings   FSP-M     ADLUPD_M
```

Its info:

```
Signature: ADLUPD_M
Header revision: 2
Architecture revision: 1
Stack base: FEF17F00h
Stack size: 28000h (163840)
```

## Layout

| Structure | What |
|-----------|------|
| `INTEL_FSP_SETTINGS_HEADER` | the signature and the revision of the header, then 23 reserved bytes |
| `INTEL_FSPM_ARCHITECTURE` | the part of FSP-M settings up to revision 2: the buffer of saved memory settings, the stack, the boot mode |
| `INTEL_FSPM_ARCHITECTURE2` | the same from revision 3 on, with addresses of 64 bits and a length |
| `INTEL_FSP_ARCHITECTURE` | the part of FSP-T and FSP-S settings: a revision and a length, then fields by revision |

- The signature is the code of the platform, then `UPD_` and the letter of the component: `ADLUPD_M`.
- FSP-M settings always begin with their architecture part. Those of FSP-T and FSP-S have one from header revision 2
  on.
- The platform's own settings follow, and end with the 16-bit value 55AAh. Their fields differ for every platform.
- The addresses of the architecture part, such as that of the saved memory settings, are for the boot loader to set.
  They are zero in the flash, apart from the stack.

## How it is found

By `UPD_` behind the platform code, the letter T, M or S, and reserved bytes that are zero, at the start of the data
that is searched. The settings fill that data: nothing in them gives their size, and the section holds nothing else.

## Decisions

- **The info shows the architecture part only.** The fields of the platform's settings have no names in the image.
- **Only the header revision says whether FSP-T and FSP-S settings have an architecture part.** Some settings with
  header revision 1 begin with one too, laid out as in later revisions. Nothing in the image tells those bytes apart
  from the platform's settings, so they stay in the body.
- **The terminator 55AAh is no condition.** Alignment bytes can follow it to the end of the section.

## Not known

The names and meaning of the platform's settings.
