# Sounds

WAVE sounds, such as the one some boards play at startup.

- **Code:** `sounds.h` has the structures, `sounds.cpp` the parser, `sounds_tests.cpp` the tests.
- **Items:** one item for each sound, without children.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `Sound` |  | Sound |

## Where it is

In raw sections and raw files, one sound in each.

## Example

```
Name         Type    Text
WAVE sound   Sound   5.0 s
```

The info:

```
Duration: 5.0 s
Encoding: PCM
Channels: 2
Sample rate: 48000 Hz
Bits per sample: 16
```

## Layout

`RIFF_HEADER` (12 bytes), then chunks: `RIFF_CHUNK` (8 bytes) with a name and a size, and the data. The next chunk starts at an
even offset. All numbers have their lowest byte first.

| Chunk | What |
|-------|------|
| `fmt ` | `WAVE_FORMAT`: encoding, channels, samples per second and their size |
| `data` | the samples |
| others | texts and settings of the program that made the sound |

## How it is found

By `RIFF_SIGNATURE` at any offset of a raw area, with `WAVE` behind the size. There have to be a format and data, and
the sound ends with the last chunk that fits. The size in the header can be 4 bytes larger than that.

## What is verified

Nothing. The format has no checksum.

## Messages

None.

## Not done yet

Encodings other than PCM are shown by their number, as no image has one.

## Not known

Nothing.

## For the image builder

A sound has no address and can be replaced by one of another size.
