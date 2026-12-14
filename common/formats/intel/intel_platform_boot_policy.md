# Intel Platform Boot Policies

Platforms without a chipset have no fuses that could hold the hash of the key of [Boot Guard](intel_boot_guard.md). They
read it from this policy instead, which the FIT has an entry for.

- **Code:** `intel_platform_boot_policy.h` has the structures, `intel_platform_boot_policy.cpp` the parser,
  `intel_platform_boot_policy_tests.cpp` the tests.
- **Items:** one item for each policy, without children. The FIT entry that leads to it shows its size and the result
  for its hash, the Security tab shows the rest.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `PlatformBootPolicy` | | Platform boot policy |

## Where it is

In a raw area: mostly in a raw file of its own, or between the volumes. The FIT has an entry of type 04h for it.

## Example

```
Name                   Type
Platform boot policy   Platform boot policy
```

Its info, when the FIT leads to the policy and the image has a key manifest:

```
Total size: 58h (88)
Element: BTGC, data size 3Ch
Key hash: valid
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `INTEL_PLATFORM_BOOT_POLICY_HEADER` | size of the whole policy, then 16 zero bytes |
| 14h | `INTEL_PLATFORM_BOOT_POLICY_ELEMENT` | signature and data size of the first element |
| 1Ch | | its data, and behind it the other elements in the same way |

| Element | What |
|---------|------|
| `BTGC` | `INTEL_PLATFORM_BOOT_POLICY_BTGC`: the hash of the key that the [key manifest](intel_key_manifest.md) is signed with |

## How it is found

By the signature of its first element, `BTGC`. That alone proves little, so the header has to have only zeros behind its
size, the element has to hold a key hash, and the elements have to fill the policy to its last byte.

What an entry of the FIT leads to is read as a policy in any case. If it has no item of its own, it has to fit in the
item there.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| PBP-001 | error | Platform Boot Policy key hash differs from the Key Manifest's public key hash | the manifest is signed with another key than the one the processor asks for |
| PBP-002 | error | Platform Boot Policy doesn't fit in its item | the FIT leads to something else, or the policy is damaged |
| PBP-003 | error | Platform Boot Policy element at ... runs past the policy | the elements in front of it are shown |

## Not known

- The first 12 bytes of the `BTGC` element.
- All other elements, such as `NACC`. They are shown with their signature and size.

## For the image builder

The FIT has the address of the policy, so it can only move together with its entry there.
