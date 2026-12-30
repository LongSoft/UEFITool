# Third-party code

This folder holds the code of other projects that the engine and the GUI need. Every library is a copy of a
release, or of a later commit, so that UEFITool builds without anything else installed. Two more stand where they
are used: the hex view in `UEFITool/QHexView`, and the framework of the unit tests in `tests/third_party/doctest`.
The licenses are in `THIRD-PARTY-LICENSES.txt` at the top of the repository.

The code here keeps the style of its project: it is neither formatted nor checked by the repository's own rules.

| Folder | Project | Version | Used for |
|---|---|---|---|
| `amdapcb` | See `amdapcb/LICENSE` | - | Names of the entries and tokens of AMD's APCB blocks |
| `brotli` | [Brotli](https://github.com/google/brotli) | 1.2.1 | Sections compressed with Brotli |
| `csehuffman` | See `csehuffman/LICENSE` | - | Huffman tables of the modules of Intel ME 11 and later |
| `mehuffman` | See `mehuffman/LICENSE` | 2.4.2 | Huffman tables of the modules of Intel ME 6 to 10 |
| `libwebp` | [libwebp](https://github.com/webmproject/libwebp) | 1.6.0 | WebP pictures in the picture window |
| `LZMA/SDK` | [LZMA SDK](https://github.com/ip7z/7zip) | 26.06 | LZMA and the x86 filter |
| `LZMA` | [EDK2](https://github.com/tianocore/edk2) | adapted | LZMA streams of firmware sections |
| `xz` | [XZ Embedded](https://github.com/tukaani-project/xz-embedded) | commit `52f2742` | XZ streams |
| `zlib` | [zlib](https://github.com/madler/zlib) | 1.4 | zlib and GZip data, CRC-32 |
| `zstd` | [Zstandard](https://github.com/facebook/zstd) | 1.5.7 | Files of coreboot packed with Zstandard |
| `UEFITool/QHexView` | [QHexView](https://github.com/Dax89/QHexView) | 5.1.4 | The hex view of the GUI |
| `tests/third_party/doctest` | [doctest](https://github.com/doctest/doctest) | 2.5.3 | The unit tests |

## How changes are marked

A change of ours to a copied file has a comment that begins with `UEFITool:` and says why it is needed, so that a
search for `UEFITool:` finds them. The changes are also listed below. Three kinds have no marks in the code:
- the include paths of Brotli, because the same change is made at every place;
- `LZMA/*.c` and `LZMA/*.h`, which are adapted as a whole;
- lines that are only gone, and `Q_OS_MACOS` in QHexView.

## Updating a library

1. Compare the folder with the release it was copied from. Nothing but the changes listed here may differ.
2. Copy the files of the new release over the old ones, only those the folder already has and those they need.
3. Make the changes below again, unless the new release has them.
4. Change the version in the table, and the lists of files in `common/sources.cmake`, `common/meson.build` and
   `UEFITool/uefitool.pro` when files came or went.

An update of a library is a commit of its own.

## amdapcb

`amdapcbnames.h` holds the names of the types of APCB entries and of their tokens. The names are the only part that was
taken, the code that uses them is in `common/formats/amd/amd_apcb.cpp`. The names of the types were written out in words, and
a few long names of tokens are shorter here.

## brotli

The folders `common`, `dec`, `enc` and `include` of the project's `c` folder. `common/dictionary.bin` and its
compressed copy, `fuzz` and `tools` are left out. Only builds with the image builder need `enc`, which
it packs with, and `enc/static_init_lazy.cc` isn't built.

- **Include paths:** the project's `<brotli/...>` includes are relative paths here, so that no build needs an
  include folder for it.
- **`common/platform.h`:** `BROTLI_MODEL` is empty on IA-64 and LoongArch, and neither `BROTLI_MODEL` nor
  `BROTLI_COLD` is defined again when the build defines it. This is upstream's commit
  [`e230f47`](https://github.com/google/brotli/commit/e230f474b87134e8c6c85b630084c612057f253e), which came after
  the release.
- **`dec/bit_reader.h`:** three declarations have the `const` that their definitions have, and `BrotliFillBitWindow`
  marks `n_bits` as unused. MSVC warns of both otherwise.
- **`enc/hash_longest_match_quickly_inc.h`:** `min_score` is marked as unused, as only some of the variants made from
  this file read it.
- **`enc/encoder_static_init.c`:** a file of ours that includes `enc/static_init.c`. The decoder has a file of that
  name too, and qmake would give both the same object.

## csehuffman

`csehuffmantables.h` holds the two Huffman tables of the modules of Intel ME 11 and later as C arrays. The tables are
the only part that was taken, the code that uses them is in `common/utility.cpp`.

## mehuffman

`mehuffmantables.h` holds the Huffman tables of the modules of Intel ME 6 and of ME 7 to 10 as C arrays, in the form that
`csehuffmantables.h` has. The tables are the only part that was taken, the code that uses them is in
`common/utility.cpp`. A symbol that the project doesn't know has no bytes, and a module that needs one isn't unpacked.

- **Symbols:** one symbol for code and six for data were added to the tables of ME 6. The comment in the file lists them.

## libwebp

The decoder alone: the files that `libwebpdecoder` is made of, in the folders they have in the project's `src`,
without `idec_dec.c`, which decodes pictures that are still being loaded. The encoder, the tools for animations and
the files with code for single kinds of processors are left out. `encode.h` is only here because other files
include it.

- **`COPYING`:** the empty line at its end is gone.
- **`src/dsp/cpu.h`:** what says which of these processors the code is compiled for is taken back, as their files
  aren't here. The plain C code gives the same pixels.
- **Include folder:** the files include each other from the top of the folder, so a build that compiles them needs
  it as an include folder.

Only the GUI and the tests link the library, so its files are in a list of their own in `common/sources.cmake`, and
`common/meson.build` has none of them.

## LZMA

`SDK/C` holds the files of the SDK's `C` folder that LZMA and the x86 filter need.

- **`SDK/C/LzmaEnc.h`:** `Z7_ST` is defined, which leaves out the threads of the encoder.

`LzmaDecompress` is the call the engine makes, and `LzmaCompress` that of the unit tests and fuzzers, which alone
compile it: the image builder calls the encoder of the SDK itself. They began as EDK2's `LzmaCustomDecompressLib` and
BaseTools' `LzmaCompress`, and differ from them in this:
- **Memory:** the decoder allocates what it needs, so there is no scratch buffer to pass in.
- **Sizes:** a stream no longer than its header is refused, and so is an unpacked size above 4 GB. The decoder gives
  back how much it unpacked and from how many bytes, as a stream can end before the size in its header.
- **Bounds:** the decoder's parameters say how large the stream is (`common/bounds_safety.h`).
- **Dictionary size:** the caller of `LzmaCompress` chooses it.

## xz

The decoder of XZ streams with the LZMA2 filter: `xz.h` from the project's `linux/include/linux`, `xz_config.h` from
its `userspace`, and from `linux/lib/xz` the stream and LZMA2 decoders, the CRC-32 check and their headers. The BCJ
filters and the CRC-64 and SHA-256 checks are left out, because no firmware known uses them: a stream that needs one
fails. The commit is newer than the last version the project gave a number. Nothing is changed.

`xzDecompress` in `common/utility.cpp` is the call the engine makes.

## zlib

The C files of the library, without the project's folders of examples, tests and ports.

- **`gzguts.h`:** it includes `unistd.h` everywhere but on Windows, as macOS needs it.
- **`gzwrite.c`:** `gzprintf` and `gzvprintf` have the attribute for functions that take a format, so that `-Wformat=2`
  doesn't warn of them.

## zstd

From the project's `lib` folder: `zstd.h`, `zstd_errors.h`, and the files of `common`, `compress` and `decompress` that one
thread needs. The dictionary builder, the formats of versions before 1.0, the threads and the assembler are left out. Only
builds with the image builder need `compress`, which it packs with.

- **`common/portability_macros.h`:** `ZSTD_DISABLE_ASM` is defined, as the file with assembler isn't here.
- **`compress/zstd_compress.c`:** the definition of `ZSTD_convertBlockSequences` has the `const` that its declaration
  has, as MSVC warns of the difference.

`common/compression/zstandard.*` has the calls the engine makes.

## QHexView

- **Warnings:** two comparisons in `src/qhexview.cpp` have a cast, and the unused `vscroll` there and `len` in
  `src/model/qhexutils.cpp` are gone.
- **`src/qhexview.cpp`:** `positionFromLineCol` sets the column in every case, and macOS is told by `Q_OS_MACOS`.
- **`src/model/qhexutils.cpp`:** `isspace` is declared for the compiler of the Windows XP build.
- **`CMakeLists.txt`:** the example and the dialogs aren't built.

## doctest

The header alone, without changes.
