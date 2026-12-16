# Absolute agent

The Windows agent of Absolute Software's anti-theft service (Computrace), which the firmware keeps packed and can
install into Windows. Unpacked, it is a PE32 executable for x86.

- **Code:** `absolute_agent.h` has the structure with all its fields, `absolute_agent.cpp` the parser,
  `absolute_agent_tests.cpp` the tests.
- **Items:** one item for the agent. The unpacked executable is below it.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `AbsoluteAgent` |  | Absolute agent |

## Where it is

In the raw section of a file of its own (BDC16D7C-0109-4B4C-B1C8-CCCB82F2BFA2). The section holds the agent and
nothing else.

## Example

```
Name                  Type                  Subtype
Raw section           Section               Raw
    Absolute agent    Absolute agent
        PE32 image    Executable image      PE32
```

Its info:

```
Unknown: 402h
Compression algorithm: LZMA
LZMA dictionary size: 1000000h
Uncompressed size: D4B0h (54448)
```

## Layout

| Offset | Structure | What |
|--------|-----------|------|
| 0 | `ABSOLUTE_AGENT_HEADER` (8 bytes) | the size of the agent with this header, and `ABSOLUTE_AGENT_VALUE` (402h) |
| 8 | an LZMA stream | with the header of EDK2's LZMA sections: the properties, the dictionary size and the unpacked size |

## How it is found

By the value 402h at offset 4 of any raw area. The size in front of it has to fit the data, and an LZMA stream with
the default properties (5Dh), a dictionary size that is a power of two and a sensible unpacked size has to follow.

## What is verified

Nothing. There is no checksum or signature.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| ABS-001 | error | Absolute agent can't be unpacked | the stream is damaged |

## Decisions

- **The executable is an item of its own**, as it would be in a raw section.

## Not done yet

Nothing.

## Not known

- What the value 402h at offset 4 means. It is the same in every agent known.

## For the image builder

A change needs the agent packed again, which can change its size and the size of the section.
