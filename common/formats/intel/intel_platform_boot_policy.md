# Intel Platform Boot Policies

Platforms without a chipset have no fuses that could hold the hash of the key of [Boot Guard](intel_boot_guard.md). They
read it from this policy instead, which the FIT has an entry for.

- **Code:** `intel_platform_boot_policy.h` has the structures, `intel_platform_boot_policy.cpp` the parser,
  `intel_platform_boot_policy_tests.cpp` the tests.
- **Items:** none of its own yet. The FIT entry that leads to the policy shows its size and the result for its hash, the
  Security tab shows the rest.

## Where it is

Mostly in a raw file of its own. Only the FIT says where, with an entry of type 04h.

## Example

The info of the FIT entry, behind the fields of the entry itself:

```
Local offset: 00000000h
Total size: 58h (88)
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

Nothing in its bytes marks it, so the entry of the FIT alone leads to it. It has to fit in the item there.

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
