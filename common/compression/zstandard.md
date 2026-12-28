# Zstandard

A compression with about the ratio of LZMA that unpacks much faster. coreboot images can use it for any packed file.

- **Code:** `zstandard.cpp` has the unpacking and `zstandard_pack.cpp` the packing, which only the image builder needs. Both call the
  [library of the project](../third-party/README.md#zstd). The tests are in `zstandard_tests.cpp` and `zstandard_pack_tests.cpp`.
- **Used by:** [CBFS](../formats/coreboot/coreboot_cbfs.md).
- **Specification:** [RFC 8878](https://www.rfc-editor.org/rfc/rfc8878).

## Layout

A stream is one or more frames. Each has a signature (`28 B5 2F FD`), a header, blocks, and a checksum of the data if the header says so.
The header can have the size of the data and the number of a dictionary. Frames that begin with `5x 2A 4D 18` hold no packed data and are
skipped.

## Unpacking

- **The call is the one coreboot makes:** all frames at once, into memory of a known size. So everything it takes unpacks here as well,
  and nothing else does. A stream fails if it is cut, has a wrong checksum, needs a dictionary, or has bytes behind its last frame that
  are no frame.
- **The memory** is that of the unpacked data. `zstdSizeLimit` adds up what the headers of the frames state. For a frame without a size it
  takes the most that its blocks can hold. A file system states a size as well, and the smaller one counts.

## Packing

- **At the highest level,** 22, as coreboot's own tool does. Unchanged data pack to the same bytes, if the same version of the library
  packed them. There is no stronger setting to try.
- **One frame** with the size of the data in its header. It gets a checksum of the data if the old stream had one.
- **A shorter stream can't be filled up,** as unpackers take no bytes behind the end. So the size of the stream has to be stated
  somewhere, as a file system does.

## Not done yet

- Streams that need a dictionary aren't unpacked. coreboot doesn't unpack them either.
