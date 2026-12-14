CMAKE_MINIMUM_REQUIRED(VERSION 3.22)

PROJECT(UEFIExtract)

SET(CMAKE_CXX_STANDARD 11)
SET(CMAKE_CXX_STANDARD_REQUIRED ON)
SET(CMAKE_CXX_EXTENSIONS OFF)

SET(PROJECT_SOURCES
 uefiextract_main.cpp
 ffsdumper.cpp
 uefidump.cpp
 ../common/guiddatabase.cpp
 ../common/keydatabase.cpp
 ../common/types.cpp
 ../common/filesystem.cpp
 ../common/descriptor.cpp
 ../common/ffs.cpp
 ../common/nvram.cpp
 ../common/nvramparser.cpp
 ../common/meparser.cpp
 ../common/ffsparser.cpp
 ../common/ffsbruteforce.cpp
 ../common/controllerfirmware.cpp
 ../common/embeddeddata.cpp
 ../common/phoenixvolume.cpp
 ../common/vendordata.cpp
 ../common/fspmanifest.cpp
 ../common/messages.cpp
 ../common/iteminfo.cpp
 ../common/parsercontext.cpp
 ../common/formats/formats.cpp
 ../common/formats/controllers/microchip_manifest.cpp
 ../common/formats/intel/intel_bios_info.cpp
 ../common/formats/intel/intel_pfr.cpp
 ../common/hprangetable.cpp
 ../common/parserinvariants.cpp
 ../common/resolver.cpp
 ../common/amd_microcode.cpp
 ../common/fitparser.cpp
 ../common/ffsreport.cpp
 ../common/peimage.cpp
 ../common/treeitem.cpp
 ../common/treemodel.cpp
 ../common/utility.cpp
 ../common/brotli/common/constants.c
 ../common/brotli/common/context.c
 ../common/brotli/common/dictionary.c
 ../common/brotli/common/platform.c
 ../common/brotli/common/shared_dictionary.c
 ../common/brotli/common/transform.c
 ../common/brotli/dec/bit_reader.c
 ../common/brotli/dec/decode.c
 ../common/brotli/dec/huffman.c
 ../common/brotli/dec/prefix.c
 ../common/brotli/dec/state.c
 ../common/brotli/dec/static_init.c
 ../common/LZMA/LzmaDecompress.c
 ../common/LZMA/SDK/C/Bra.c
 ../common/LZMA/SDK/C/Bra86.c
 ../common/LZMA/SDK/C/CpuArch.c
 ../common/LZMA/SDK/C/LzmaDec.c
 ../common/Tiano/EfiTianoDecompress.c
 ../common/ustring.cpp
 ../common/bstrlib/bstrlib.c
 ../common/bstrlib/bstrwrap.cpp
 ../common/generated/ami_nvar.cpp
 ../common/generated/apple_sysf.cpp
 ../common/generated/dell_dvar.cpp
 ../common/generated/edk2_vss.cpp
 ../common/generated/edk2_vss2.cpp
 ../common/generated/edk2_ftw.cpp
 ../common/generated/insyde_fdc.cpp
 ../common/generated/insyde_fdm.cpp
 ../common/generated/ms_slic_marker.cpp
 ../common/generated/ms_slic_pubkey.cpp
 ../common/generated/phoenix_flm.cpp
 ../common/generated/phoenix_evsa.cpp
 ../common/generated/intel_acbp_v1.cpp
 ../common/generated/intel_acbp_v2.cpp
 ../common/generated/intel_keym_v1.cpp
 ../common/generated/intel_keym_v2.cpp
 ../common/generated/intel_acm.cpp
 ../common/kaitai/kaitaistream.cpp
 ../common/crypto/sha1.c
 ../common/crypto/sha256.c
 ../common/crypto/sha512.c
 ../common/crypto/sm3.c
 ../common/crypto/modular.c
 ../common/crypto/rsa.c
 ../common/crypto/ecdsa.c
 ../common/zlib/adler32.c
 ../common/zlib/compress.c
 ../common/zlib/crc32.c
 ../common/zlib/deflate.c
 ../common/zlib/gzclose.c
 ../common/zlib/gzlib.c
 ../common/zlib/gzread.c
 ../common/zlib/gzwrite.c
 ../common/zlib/inflate.c
 ../common/zlib/infback.c
 ../common/zlib/inftrees.c
 ../common/zlib/inffast.c
 ../common/zlib/trees.c
 ../common/zlib/uncompr.c
 ../common/zlib/zutil.c
)

ADD_EXECUTABLE(UEFIExtract ${PROJECT_SOURCES} uefiextract.manifest)

# The warnings qmake turns on by default, so every build shows a new warning, not only the qmake one
IF(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
 TARGET_COMPILE_OPTIONS(UEFIExtract PRIVATE -Wall -Wextra)
ENDIF()

IF(UNIX)
 SET_TARGET_PROPERTIES(UEFIExtract PROPERTIES OUTPUT_NAME uefiextract)
ENDIF()

INSTALL(
 TARGETS UEFIExtract
 RUNTIME DESTINATION bin
)
