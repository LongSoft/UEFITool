CMAKE_MINIMUM_REQUIRED(VERSION 3.22)

PROJECT(UEFITool_tests LANGUAGES C CXX)

# Standalone test project: cmake -S tests -B <build> [options]
# The common code is built once as a static library shared by all test executables.

OPTION(UEFITOOL_TESTS_USE_QT "Build the common code against Qt Core instead of bstrlib" OFF)
SET(UEFITOOL_TESTS_QT_MAJOR 6 CACHE STRING "Qt major version of the Qt build, 5 or 6")
OPTION(UEFITOOL_TESTS_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
OPTION(UEFITOOL_TESTS_FUZZ "Build only the libFuzzer target (implies coverage instrumentation)" OFF)
# Cached on the first configure, so the automatic reconfigure after a CMakeLists.txt change keeps the corpus tests
SET(UEFITOOL_CORPUS "$ENV{UEFITOOL_CORPUS}" CACHE PATH
    "Corpus root with images/, snapshots/, fuzz-regressions/ and crafted/")

# Library code must stay C++11 (Win32 v141_xp target), so tests do too
SET(CMAKE_CXX_STANDARD 11)
SET(CMAKE_CXX_STANDARD_REQUIRED ON)
SET(CMAKE_CXX_EXTENSIONS OFF)

IF(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  SET(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
ENDIF()

SET(COMMON ${CMAKE_CURRENT_SOURCE_DIR}/../common)

SET(COMMON_SOURCES
 ${COMMON}/guiddatabase.cpp
 ${COMMON}/keydatabase.cpp
 ${COMMON}/types.cpp
 ${COMMON}/filesystem.cpp
 ${COMMON}/descriptor.cpp
 ${COMMON}/ffs.cpp
 ${COMMON}/nvram.cpp
 ${COMMON}/nvramparser.cpp
 ${COMMON}/meparser.cpp
 ${COMMON}/ffsparser.cpp
 ${COMMON}/ffsbruteforce.cpp
 ${COMMON}/controllerfirmware.cpp
 ${COMMON}/embeddeddata.cpp
 ${COMMON}/phoenixvolume.cpp
 ${COMMON}/vendordata.cpp
 ${COMMON}/fspmanifest.cpp
 ${COMMON}/messages.cpp
 ${COMMON}/iteminfo.cpp
 ${COMMON}/parsercontext.cpp
 ${COMMON}/formats/formats.cpp
 ${COMMON}/formats/controllers/microchip_manifest.cpp
 ${COMMON}/formats/intel/intel_bios_info.cpp
 ${COMMON}/formats/intel/intel_pfr.cpp
 ${COMMON}/hprangetable.cpp
 ${COMMON}/parserinvariants.cpp
 ${COMMON}/resolver.cpp
 ${COMMON}/amd_microcode.cpp
 ${COMMON}/fitparser.cpp
 ${COMMON}/ffsreport.cpp
 ${COMMON}/peimage.cpp
 ${COMMON}/treeitem.cpp
 ${COMMON}/treemodel.cpp
 ${COMMON}/utility.cpp
 ${COMMON}/ustring.cpp
 ${COMMON}/brotli/common/constants.c
 ${COMMON}/brotli/common/context.c
 ${COMMON}/brotli/common/dictionary.c
 ${COMMON}/brotli/common/platform.c
 ${COMMON}/brotli/common/shared_dictionary.c
 ${COMMON}/brotli/common/transform.c
 ${COMMON}/brotli/dec/bit_reader.c
 ${COMMON}/brotli/dec/decode.c
 ${COMMON}/brotli/dec/huffman.c
 ${COMMON}/brotli/dec/prefix.c
 ${COMMON}/brotli/dec/state.c
 ${COMMON}/brotli/dec/static_init.c
 ${COMMON}/LZMA/LzmaDecompress.c
 ${COMMON}/LZMA/SDK/C/Bra.c
 ${COMMON}/LZMA/SDK/C/Bra86.c
 ${COMMON}/LZMA/SDK/C/CpuArch.c
 ${COMMON}/LZMA/SDK/C/LzmaDec.c
 ${COMMON}/Tiano/EfiTianoDecompress.c
 ${COMMON}/generated/ami_nvar.cpp
 ${COMMON}/generated/apple_sysf.cpp
 ${COMMON}/generated/dell_dvar.cpp
 ${COMMON}/generated/edk2_vss.cpp
 ${COMMON}/generated/edk2_vss2.cpp
 ${COMMON}/generated/edk2_ftw.cpp
 ${COMMON}/generated/insyde_fdc.cpp
 ${COMMON}/generated/insyde_fdm.cpp
 ${COMMON}/generated/ms_slic_marker.cpp
 ${COMMON}/generated/ms_slic_pubkey.cpp
 ${COMMON}/generated/phoenix_flm.cpp
 ${COMMON}/generated/phoenix_evsa.cpp
 ${COMMON}/generated/intel_acbp_v1.cpp
 ${COMMON}/generated/intel_acbp_v2.cpp
 ${COMMON}/generated/intel_keym_v1.cpp
 ${COMMON}/generated/intel_keym_v2.cpp
 ${COMMON}/generated/intel_acm.cpp
 ${COMMON}/kaitai/kaitaistream.cpp
 ${COMMON}/crypto/sha1.c
 ${COMMON}/crypto/sha256.c
 ${COMMON}/crypto/sha512.c
 ${COMMON}/crypto/sm3.c
 ${COMMON}/crypto/modular.c
 ${COMMON}/crypto/rsa.c
 ${COMMON}/crypto/ecdsa.c
 ${COMMON}/zlib/adler32.c
 ${COMMON}/zlib/compress.c
 ${COMMON}/zlib/crc32.c
 ${COMMON}/zlib/deflate.c
 ${COMMON}/zlib/gzclose.c
 ${COMMON}/zlib/gzlib.c
 ${COMMON}/zlib/gzread.c
 ${COMMON}/zlib/gzwrite.c
 ${COMMON}/zlib/inflate.c
 ${COMMON}/zlib/infback.c
 ${COMMON}/zlib/inftrees.c
 ${COMMON}/zlib/inffast.c
 ${COMMON}/zlib/trees.c
 ${COMMON}/zlib/uncompr.c
 ${COMMON}/zlib/zutil.c
)

IF(UEFITOOL_TESTS_USE_QT)
  # filesystem.cpp is non-Qt only (assigns std::vector<char> to UByteArray), the GUI doesn't build it either
  LIST(REMOVE_ITEM COMMON_SOURCES ${COMMON}/filesystem.cpp)
ELSE()
  LIST(APPEND COMMON_SOURCES ${COMMON}/bstrlib/bstrlib.c ${COMMON}/bstrlib/bstrwrap.cpp)
ENDIF()

ADD_LIBRARY(uefitool_common STATIC ${COMMON_SOURCES})
# The warnings qmake turns on by default, so every build shows a new warning, not only the qmake one
IF(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  TARGET_COMPILE_OPTIONS(uefitool_common PUBLIC -Wall -Wextra)
ENDIF()
# Apple clang checks the bounds annotations of the decompressors, hashes and crypto, which read image data with
# raw pointers, and traps on a violation. Other compilers don't have the flag, and it is C only.
INCLUDE(CheckCCompilerFlag)
CHECK_C_COMPILER_FLAG(-fbounds-safety UEFITOOL_HAVE_BOUNDS_SAFETY)
IF(UEFITOOL_HAVE_BOUNDS_SAFETY)
  SET_SOURCE_FILES_PROPERTIES(
    ${COMMON}/LZMA/LzmaDecompress.c ${COMMON}/Tiano/EfiTianoDecompress.c
    ${COMMON}/crypto/sha1.c ${COMMON}/crypto/sha256.c ${COMMON}/crypto/sha512.c ${COMMON}/crypto/sm3.c
    ${COMMON}/crypto/modular.c
    ${COMMON}/crypto/rsa.c
    ${COMMON}/crypto/ecdsa.c
    PROPERTIES COMPILE_OPTIONS -fbounds-safety)
ENDIF()
MESSAGE(STATUS "UEFITool tests: bounds safety ${UEFITOOL_HAVE_BOUNDS_SAFETY}")
# The standard library checks container indexes and ranges in every test build, which catches a wrong index
# inside an allocation that ASan can't see. libc++ and libstdc++ each ignore the other's macro.
TARGET_COMPILE_DEFINITIONS(uefitool_common PUBLIC
 _LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_EXTENSIVE
 _GLIBCXX_ASSERTIONS
)

IF(UEFITOOL_TESTS_USE_QT)
  FIND_PACKAGE(Qt${UEFITOOL_TESTS_QT_MAJOR} REQUIRED COMPONENTS Core)
  TARGET_LINK_LIBRARIES(uefitool_common PUBLIC Qt${UEFITOOL_TESTS_QT_MAJOR}::Core)
  SET(UEFITOOL_BACKEND qt)
ELSE()
  SET(UEFITOOL_BACKEND nonqt)
ENDIF()
MESSAGE(STATUS "UEFITool tests: ${UEFITOOL_BACKEND} backend, sanitizers ${UEFITOOL_TESTS_SANITIZE}")

IF(UEFITOOL_TESTS_SANITIZE)
  SET(SAN_FLAGS -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
  TARGET_COMPILE_OPTIONS(uefitool_common PUBLIC ${SAN_FLAGS})
  TARGET_LINK_OPTIONS(uefitool_common PUBLIC ${SAN_FLAGS})
  # The vendored LZMA SDK loads unaligned words on purpose on CPUs that allow it and has no switch to stop that
  SET_SOURCE_FILES_PROPERTIES(${COMMON}/LZMA/SDK/C/Bra.c ${COMMON}/LZMA/SDK/C/Bra86.c
                              ${COMMON}/LZMA/SDK/C/CpuArch.c ${COMMON}/LZMA/SDK/C/LzmaDec.c
                              PROPERTIES COMPILE_OPTIONS -fno-sanitize=alignment)
ENDIF()

IF(UEFITOOL_TESTS_FUZZ)
  # Fuzzing build (needs a clang with libFuzzer, which Apple's clang lacks): only the fuzz target is built
  # AFL++'s compiler instruments the code itself and replaces -fsanitize=fuzzer with its own driver, which
  # lacks the callbacks of libFuzzer's instrumentation
  IF(NOT CMAKE_CXX_COMPILER MATCHES "afl-")
    TARGET_COMPILE_OPTIONS(uefitool_common PUBLIC -fsanitize=fuzzer-no-link)
  ENDIF()
  ADD_EXECUTABLE(uefitool_treecheck_fuzzer fuzz/treecheck_fuzzer.cpp)
  TARGET_LINK_LIBRARIES(uefitool_treecheck_fuzzer PRIVATE uefitool_common)
  TARGET_LINK_OPTIONS(uefitool_treecheck_fuzzer PRIVATE -fsanitize=fuzzer)
  # The same target with the brute-force search on
  ADD_EXECUTABLE(uefitool_bruteforce_fuzzer fuzz/treecheck_fuzzer.cpp)
  TARGET_COMPILE_DEFINITIONS(uefitool_bruteforce_fuzzer PRIVATE FUZZ_BRUTE_FORCE)
  TARGET_LINK_LIBRARIES(uefitool_bruteforce_fuzzer PRIVATE uefitool_common)
  TARGET_LINK_OPTIONS(uefitool_bruteforce_fuzzer PRIVATE -fsanitize=fuzzer)
  # Targets that wrap the input into an image where the NVRAM, ME, FIT or AMD parser finds it
  FOREACH(WRAPPED nvram me fit amd)
    STRING(TOUPPER ${WRAPPED} WRAPPED_UPPER)
    ADD_EXECUTABLE(uefitool_${WRAPPED}_fuzzer fuzz/wrapped_fuzzer.cpp)
    TARGET_COMPILE_DEFINITIONS(uefitool_${WRAPPED}_fuzzer PRIVATE FUZZ_TARGET_${WRAPPED_UPPER})
    TARGET_LINK_LIBRARIES(uefitool_${WRAPPED}_fuzzer PRIVATE uefitool_common)
    TARGET_LINK_OPTIONS(uefitool_${WRAPPED}_fuzzer PRIVATE -fsanitize=fuzzer)
  ENDFOREACH()
  # Replays the regression and crafted inputs through the fuzz target, which shows reads of uninitialized fields
  ENABLE_TESTING()
  FIND_PACKAGE(Python3 3.9 COMPONENTS Interpreter)
  SET(REPLAY_DIRS)
  FOREACH(SET_DIR fuzz-regressions/images crafted/images)
    IF(UEFITOOL_CORPUS AND EXISTS ${UEFITOOL_CORPUS}/${SET_DIR})
      LIST(APPEND REPLAY_DIRS ${UEFITOOL_CORPUS}/${SET_DIR})
    ENDIF()
  ENDFOREACH()
  IF(Python3_FOUND AND REPLAY_DIRS)
    ADD_TEST(NAME fuzzreplay COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/fuzz/replay.py
                                     $<TARGET_FILE:uefitool_treecheck_fuzzer> ${REPLAY_DIRS})
    SET_TESTS_PROPERTIES(fuzzreplay PROPERTIES TIMEOUT 3600)
    ADD_TEST(NAME fuzzreplay_bruteforce COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/fuzz/replay.py
                                                $<TARGET_FILE:uefitool_bruteforce_fuzzer> ${REPLAY_DIRS})
    SET_TESTS_PROPERTIES(fuzzreplay_bruteforce PROPERTIES TIMEOUT 3600)
  ENDIF()
  RETURN()
ENDIF()

# Parses one image and writes a deterministic text dump of the parser output
ADD_EXECUTABLE(uefitool_snapshot snapshot/snapshot.cpp)
TARGET_LINK_LIBRARIES(uefitool_snapshot PRIVATE uefitool_common)
TARGET_COMPILE_DEFINITIONS(uefitool_snapshot PRIVATE UEFITOOL_LEAKED_KEYS="${COMMON}/leakedkeys.pem")

# Parses one image and lists violations of the invariants from common/parserinvariants.h
ADD_EXECUTABLE(uefitool_treecheck treecheck/treecheck.cpp)
TARGET_LINK_LIBRARIES(uefitool_treecheck PRIVATE uefitool_common)

# Writes items the parser detects on its own (volumes, BPDT stores, microcode...) out of images, as fuzzing seeds
ADD_EXECUTABLE(uefitool_seeds fuzz/seeds.cpp)
TARGET_LINK_LIBRARIES(uefitool_seeds PRIVATE uefitool_common)

# Checks the tree models of parsed images with Qt's QAbstractItemModelTester, Qt builds only
IF(UEFITOOL_TESTS_USE_QT)
  FIND_PACKAGE(Qt${UEFITOOL_TESTS_QT_MAJOR} COMPONENTS Test)
  IF(Qt${UEFITOOL_TESTS_QT_MAJOR}Test_FOUND)
    ADD_EXECUTABLE(uefitool_modeltest modeltest/modeltest.cpp)
    TARGET_LINK_LIBRARIES(uefitool_modeltest PRIVATE uefitool_common Qt${UEFITOOL_TESTS_QT_MAJOR}::Test)
    # The snapshot tool runs the same checks on the parse it dumps, so a corpus check parses each image once
    TARGET_LINK_LIBRARIES(uefitool_snapshot PRIVATE Qt${UEFITOOL_TESTS_QT_MAJOR}::Test)
    TARGET_COMPILE_DEFINITIONS(uefitool_snapshot PRIVATE UEFITOOL_SNAPSHOT_MODELTEST)
  ENDIF()
ENDIF()

# doctest unit tests for the shared low-level code, built and run on both backends
ADD_EXECUTABLE(uefitool_unit_tests unit/unit_main.cpp unit/image_helpers.cpp
               unit/ubytearray_tests.cpp unit/ustring_tests.cpp
               unit/treemodel_tests.cpp unit/parserinvariants_tests.cpp unit/utility_tests.cpp
               unit/crypto_tests.cpp unit/bytereader_tests.cpp unit/keydatabase_tests.cpp
               unit/ffsparser_tests.cpp unit/resolver_tests.cpp unit/formats_tests.cpp
               unit/messages_tests.cpp
               unit/parsercontext_tests.cpp
               unit/iteminfo_tests.cpp
               ${COMMON}/formats/controllers/microchip_manifest_tests.cpp
               ${COMMON}/formats/intel/intel_bios_info_tests.cpp
               ${COMMON}/formats/intel/intel_pfr_tests.cpp)
TARGET_LINK_LIBRARIES(uefitool_unit_tests PRIVATE uefitool_common)
IF(UEFITOOL_TESTS_USE_QT)
  # The searches of the GUI, which only Qt builds have
  TARGET_SOURCES(uefitool_unit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/unit/ffsfinder_tests.cpp
                 ${CMAKE_CURRENT_SOURCE_DIR}/../UEFITool/ffsfinder.cpp)
ENDIF()
TARGET_COMPILE_DEFINITIONS(uefitool_unit_tests PRIVATE UEFITOOL_LEAKED_KEYS="${COMMON}/leakedkeys.pem")
IF(TARGET uefitool_modeltest)
  # Qt builds also check the model signals of every insertion mode with QAbstractItemModelTester
  TARGET_LINK_LIBRARIES(uefitool_unit_tests PRIVATE Qt${UEFITOOL_TESTS_QT_MAJOR}::Test)
  TARGET_COMPILE_DEFINITIONS(uefitool_unit_tests PRIVATE UNIT_TESTS_QTTEST)
ENDIF()

# Corpus snapshot check; needs UEFITOOL_CORPUS (images/, snapshots/<backend>/) at the first configure
ENABLE_TESTING()
ADD_TEST(NAME unit_${UEFITOOL_BACKEND} COMMAND uefitool_unit_tests)
FIND_PACKAGE(Python3 3.9 COMPONENTS Interpreter)
# The newest release in the AppStream metadata must be the one version.h names
IF(Python3_FOUND)
  ADD_TEST(NAME version_${UEFITOOL_BACKEND}
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/../version.py check)
ENDIF()
IF(Python3_FOUND AND UEFITOOL_CORPUS)
  # Full corpus trees of the Qt builds, with the model test of the same parse where Qt Test is found. Every
  # snapshot holds the parser's own tree contract check, and the plain builds' trees come from their brute-force
  # run below, as a brute-force tree holds the normal one
  IF(UEFITOOL_BACKEND STREQUAL qt)
    SET(MODELTEST_WORK)
    IF(TARGET uefitool_modeltest)
      SET(MODELTEST_WORK --modeltest-work ${CMAKE_CURRENT_BINARY_DIR}/modeltest-corpus-work)
    ENDIF()
    ADD_TEST(NAME snapshot_qt
      COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/snapshot/snapshots.py check
              --tool $<TARGET_FILE:uefitool_snapshot> --backend qt
              --work ${CMAKE_CURRENT_BINARY_DIR}/snapshot-work ${MODELTEST_WORK})
    SET_TESTS_PROPERTIES(snapshot_qt PROPERTIES TIMEOUT 3600
      ENVIRONMENT "UEFITOOL_CORPUS=${UEFITOOL_CORPUS}")
  ENDIF()
  # Model consistency for views on the former fuzzer findings and the crafted images
  IF(TARGET uefitool_modeltest)
    FOREACH(SET_NAME fuzzregress crafted)
      IF(SET_NAME STREQUAL fuzzregress)
        SET(SET_DIR ${UEFITOOL_CORPUS}/fuzz-regressions)
      ELSE()
        SET(SET_DIR ${UEFITOOL_CORPUS}/crafted)
      ENDIF()
      IF(EXISTS ${SET_DIR}/images)
        ADD_TEST(NAME modeltest_${SET_NAME}
          COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/snapshot/snapshots.py check
                  --tool $<TARGET_FILE:uefitool_modeltest> --corpus ${SET_DIR} --backend modeltest-qt
                  --timeout 300 --work ${CMAKE_CURRENT_BINARY_DIR}/modeltest-${SET_NAME}-work)
        SET_TESTS_PROPERTIES(modeltest_${SET_NAME} PROPERTIES TIMEOUT 3600)
      ENDIF()
    ENDFOREACH()
  ENDIF()
  # Crafted images for bugs the corpus doesn't reach, with full tree snapshots
  SET(CRAFTED ${UEFITOOL_CORPUS}/crafted)
  IF(EXISTS ${CRAFTED}/images)
    ADD_TEST(NAME crafted_${UEFITOOL_BACKEND}
      COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/snapshot/snapshots.py check
              --tool $<TARGET_FILE:uefitool_snapshot> --corpus ${CRAFTED} --backend ${UEFITOOL_BACKEND}
              --timeout 300 --work ${CMAKE_CURRENT_BINARY_DIR}/crafted-work)
    SET_TESTS_PROPERTIES(crafted_${UEFITOOL_BACKEND} PROPERTIES TIMEOUT 3600)
  ENDIF()
  # Former fuzzer findings must stay free of invariant violations, crashes and hangs
  SET(REGRESSIONS ${UEFITOOL_CORPUS}/fuzz-regressions)
  IF(EXISTS ${REGRESSIONS}/images)
    ADD_TEST(NAME fuzzregress_${UEFITOOL_BACKEND}
      COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/snapshot/snapshots.py check
              --tool $<TARGET_FILE:uefitool_treecheck> --corpus ${REGRESSIONS}
              --backend treecheck-${UEFITOOL_BACKEND} --timeout 60
              --work ${CMAKE_CURRENT_BINARY_DIR}/fuzzregress-work)
    SET_TESTS_PROPERTIES(fuzzregress_${UEFITOOL_BACKEND} PROPERTIES TIMEOUT 3600)
  ENDIF()
  # Brute-force mode: full trees of the corpus and the crafted images, and no invariant violations or model
  # failures on the former fuzzer findings
  IF(UEFITOOL_BACKEND STREQUAL nonqt)
    ADD_TEST(NAME bruteforce_nonqt
      COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/snapshot/snapshots.py check
              --tool $<TARGET_FILE:uefitool_snapshot> --tool-arg=--brute-force
              --backend bruteforce-nonqt --work ${CMAKE_CURRENT_BINARY_DIR}/bruteforce-work)
    SET_TESTS_PROPERTIES(bruteforce_nonqt PROPERTIES TIMEOUT 3600
      ENVIRONMENT "UEFITOOL_CORPUS=${UEFITOOL_CORPUS}")
    IF(EXISTS ${CRAFTED}/images)
      ADD_TEST(NAME bruteforce_crafted_nonqt
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/snapshot/snapshots.py check
                --tool $<TARGET_FILE:uefitool_snapshot> --tool-arg=--brute-force --corpus ${CRAFTED}
                --backend bruteforce-nonqt --timeout 300
                --work ${CMAKE_CURRENT_BINARY_DIR}/bruteforce-crafted-work)
      SET_TESTS_PROPERTIES(bruteforce_crafted_nonqt PROPERTIES TIMEOUT 3600)
    ENDIF()
    IF(EXISTS ${REGRESSIONS}/images)
      ADD_TEST(NAME bruteforce_fuzzregress_nonqt
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/snapshot/snapshots.py check
                --tool $<TARGET_FILE:uefitool_treecheck> --tool-arg=--brute-force --corpus ${REGRESSIONS}
                --backend bruteforce-treecheck-nonqt --timeout 60
                --work ${CMAKE_CURRENT_BINARY_DIR}/bruteforce-fuzzregress-work)
      SET_TESTS_PROPERTIES(bruteforce_fuzzregress_nonqt PROPERTIES TIMEOUT 3600)
    ENDIF()
  ENDIF()
  IF(TARGET uefitool_modeltest)
    FOREACH(SET_NAME crafted fuzzregress)
      IF(SET_NAME STREQUAL crafted)
        SET(SET_DIR ${CRAFTED})
      ELSE()
        SET(SET_DIR ${REGRESSIONS})
      ENDIF()
      IF(EXISTS ${SET_DIR}/images)
        ADD_TEST(NAME bruteforce_modeltest_${SET_NAME}
          COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/snapshot/snapshots.py check
                  --tool $<TARGET_FILE:uefitool_modeltest> --tool-arg=--brute-force --corpus ${SET_DIR}
                  --backend bruteforce-modeltest-qt --timeout 300
                  --work ${CMAKE_CURRENT_BINARY_DIR}/bruteforce-modeltest-${SET_NAME}-work)
        SET_TESTS_PROPERTIES(bruteforce_modeltest_${SET_NAME} PROPERTIES TIMEOUT 3600)
      ENDIF()
    ENDFOREACH()
  ENDIF()
ELSE()
  MESSAGE(STATUS "UEFITool tests: UEFITOOL_CORPUS is not set, corpus snapshot test disabled")
ENDIF()
