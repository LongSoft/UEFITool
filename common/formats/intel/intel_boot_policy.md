# Intel Boot Guard boot policies

The last part of the chain of [Boot Guard](intel_boot_guard.md). The boot policy says which ranges of the flash are the
initial boot block (IBB), the code that runs first, and has the hashes of it. The startup ACM verifies them and only then
lets the processor run that code. Everything behind the IBB is the BIOS's own task.

- **Code:** `intel_boot_policy.h` has the structures with all their fields, `intel_boot_policy.cpp` the parser,
  `intel_boot_policy_tests.cpp` the tests.
- **Items:** one item for each policy, with an item for each element below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `BootGuardBootPolicy` | | Boot Guard boot policy |
| `BootPolicyElement` | | IBB element, TXT element, Platform configuration data element, PFR element, Platform manufacturer data element, Key signature or Unknown element |

## Where it is

In a raw area: a raw file or section, or between the volumes. The FIT has an entry for it.

## Example

```
Name                                    Type
Boot Guard boot policy                  Boot Guard boot policy
  IBB element                           Boot policy element
  TXT element                           Boot policy element
  Platform configuration data element   Boot policy element
  Platform manufacturer data element    Boot policy element
  Key signature                         Boot policy element
```

The info of the policy, when the FIT lists it:

```
Version: 23h
BPM revision: 01h
BP SVN: 00h
ACM SVN: 02h
NEM data size: 0040h
Boot policy signature: valid
Boot policy key hash: valid
```

The Security tab shows the rest of the policy that the FIT lists: the settings, hashes and ranges of its elements, the key
and the signature.

## Layout

A policy is a header and a chain of elements. The last one has the signature `__PMSG__` and is followed by a
[key signature](intel_key_signature.md).

| Version | Header | Header of an element | What is signed |
|---------|--------|----------------------|----------------|
| below 20h | `INTEL_BOOT_POLICY_V1_HEADER` | `INTEL_BOOT_POLICY_V1_ELEMENT_HEADER`, without a size | up to the `__PMSG__` element |
| 20h and more | `INTEL_BOOT_POLICY_V2_HEADER`, with the offset of the key signature | `INTEL_BOOT_POLICY_V2_ELEMENT_HEADER`, with its size | up to the key signature, with the `__PMSG__` element |

In version 1 only what is in an element tells where it ends, so a policy with an unknown element there isn't read.

| Element | What |
|---------|------|
| `__IBBS__` | the IBB: addresses, hashes and settings |
| `__TXTS__` | settings of Intel TXT, version 2 only |
| `__PCDS__` | platform configuration data, version 2 only |
| `__PFRS__` | platform firmware resilience, version 2 only |
| `__PMDA__` | data of the platform manufacturer: ranges with a hash each, as Microsoft asks for |
| `__PMSG__` | the key signature |

The platform configuration data has parts in it, each with `INTEL_BOOT_POLICY_PCD_PART_HEADER`.

### The IBB

- **Hashes:** version 1 has one, of SHA-256. Version 2 has one for each algorithm, and all of them cover the same
  segments. Some images have old hashes of other algorithms beside a right one of SHA-256. The parser calls the IBB
  invalid if one hash is wrong, as it isn't known which one the ACM takes.
- **Segments:** all segments with the flags 0 are hashed together, in the order of the list.
- **Several IBBs:** a policy of version 2 can have more than one IBB element, each with its number, its segments and its
  hashes.
- **Post-IBB hash:** of the part that the IBB verifies itself. The policy doesn't say which range that is, so the
  parser takes the outermost volume with the DXE core.
- **OBB hash:** of the BIOS behind the IBB, version 2 only. The policy doesn't say which range that is.

### The policy of a second boot block

A second boot block, which a [top swap](intel_fit.md) exchanges with the topmost one, has a FIT and a boot policy of its
own. The segments of this policy are addresses for after the swap: the one of the boot block is that of the topmost block,
where the second one is then. The other segments are a backup of the volumes that the first policy covers.

The policy's info says what came out:

| Line | Meaning |
|------|---------|
| `IBB hash after a top swap: valid` | the backup is there, and it is protected |
| `IBB hash after a top swap: invalid` | a volume is where the backup belongs, but the hash is that of other bytes |
| `IBB hash after a top swap: not verified`, `no backup at ...` | erased bytes or other data are there |
| `IBB hash after a top swap: not verified`, `the segment at ... isn't whole in the image` | the place is outside of the image, or the swap would take the segment apart |
| `IBB hash after a top swap: not verified`, `there is too much to hash` | the segments are larger than any image needs |

### The ranges of the manufacturer

| Version | In policies of version | Entry |
|---------|------------------------|-------|
| 1 | 1 | address, size and a SHA-256 hash |
| 2 | 1 and 2 | address, size and a hash with its algorithm |
| 3 | 2 | a tag of 4 letters too |

A list of version 2 can give each range twice, with a SHA-1 hash and a SHA-256 one. Each hash takes as many bytes as its
header says. In policies of version 1 the size in front of the list counts everything behind it.

### The range of the platform configuration data

The part `__BSIS__` holds settings for the FSP, such as those of FSP-T. An `INTEL_BOOT_POLICY_BSIS_RANGE` can follow them: a
volume behind the IBB, with a hash of it for each algorithm. The part can end in front of the last hash, the one of SM3.

## How it is found

By `__ACBP__`, at any offset of a raw area. Code that looks for manifests holds these bytes too, so the elements have to
lead to a key signature.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| BP-001 | error | Boot Policy without IBB segments | nothing of the BIOS is protected |
| BP-002 | error | Boot Policy without IBB hashes | the same, version 2 only |
| BP-004 | error | Unable to parse Boot Policy | the FIT leads to something else, or the policy is damaged |

Those about its signature and its key are in [intel_boot_guard.md](intel_boot_guard.md), those about its ranges in
[messages.md](../../messages.md), under RANGE.

## Decisions

- **Only the policy that the FIT lists counts.** If it lists several that differ, none is checked, see
  [FIT](intel_fit.md).
- **A missing backup is no fault.** Many images have the second boot block and its policy, but not the volumes that belong
  to them. An update can write them later. So only a volume in their place with another hash gets a message.
- **The hash of no data** as a Post-IBB hash means that there is no such range.
- **The SM3 hash of four zero bytes** as an IBB hash is a placeholder. The hashes of the other algorithms count.

## Not done yet

The element for PFR is shown without its fields, and the configuration data only with the names of its parts and its hashed
range.

## Not known

- The range of the OBB, so its hash isn't verified.
- What the settings in `__BSIS__` mean. They name the address of the volume with the PEI modules and FED40000h, but its
  code can be linked for neither of them.

## For the image builder

A change in a range that the policy covers needs a new hash and a new signature. So without the private key nothing in
these ranges can be changed. Next to the integrity records of these ranges, the policy has one of its own signed part,
and a signature block record of the key and the signature behind it.
