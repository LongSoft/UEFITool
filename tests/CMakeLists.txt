CMAKE_MINIMUM_REQUIRED(VERSION 3.22)

PROJECT(UEFITool_tests LANGUAGES C CXX)

# Standalone test project: cmake -S tests -B <build> [options]
# The common code is built once as a static library shared by all test executables.

OPTION(UEFITOOL_TESTS_USE_QT "Build the common code against Qt Core instead of our own types" OFF)
SET(UEFITOOL_TESTS_QT_MAJOR 6 CACHE STRING "Qt major version of the Qt build, 5 or 6")
OPTION(UEFITOOL_TESTS_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
OPTION(UEFITOOL_TESTS_SANITIZE_THREADS "Build with ThreadSanitizer, which can't be together with the others" OFF)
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

INCLUDE(${COMMON}/sources.cmake)
# The image builder too, which not every program has
LIST(APPEND COMMON_SOURCES ${COMMON_BUILDER_SOURCES})

ADD_LIBRARY(uefitool_common STATIC ${COMMON_SOURCES})
# The warnings qmake turns on by default, so every build shows a new warning, not only the qmake one
IF(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  TARGET_COMPILE_OPTIONS(uefitool_common PUBLIC -Wall -Wextra)
ENDIF()
# The decoder of WebP pictures, which only the picture window needs, with the options of the library above
ADD_LIBRARY(uefitool_webp STATIC EXCLUDE_FROM_ALL ${COMMON_WEBP_SOURCES})
TARGET_INCLUDE_DIRECTORIES(uefitool_webp PRIVATE ${COMMON}/third-party/libwebp)
TARGET_COMPILE_OPTIONS(uefitool_webp PRIVATE $<TARGET_PROPERTY:uefitool_common,INTERFACE_COMPILE_OPTIONS>)
# Apple clang checks the bounds annotations of the decompressors, hashes and crypto, which read image data with
# raw pointers, and traps on a violation. Other compilers don't have the flag, and it is C only.
INCLUDE(CheckCCompilerFlag)
CHECK_C_COMPILER_FLAG(-fbounds-safety UEFITOOL_HAVE_BOUNDS_SAFETY)
IF(UEFITOOL_HAVE_BOUNDS_SAFETY)
  SET_SOURCE_FILES_PROPERTIES(
    ${COMMON}/third-party/LZMA/LzmaDecompress.c
    ${COMMON}/crypto/sha1.c ${COMMON}/crypto/sha256.c ${COMMON}/crypto/sha512.c ${COMMON}/crypto/sm3.c
    ${COMMON}/crypto/modular.c
    ${COMMON}/crypto/rsa.c
    ${COMMON}/crypto/ecdsa.c
    ${COMMON}/crypto/xmss.c
    ${COMMON}/crypto/lms.c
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
  # The vendored LZMA SDK loads and stores unaligned words on purpose on CPUs that allow it and has no switch to
  # stop that. Its encoder, built only for the split-code fuzz target, also works out a position slot from a match
  # distance of 0 with undefined operations, and reads the slot only for long distances
  SET_SOURCE_FILES_PROPERTIES(${COMMON}/third-party/LZMA/SDK/C/Bra.c ${COMMON}/third-party/LZMA/SDK/C/Bra86.c
                              ${COMMON}/third-party/LZMA/SDK/C/CpuArch.c ${COMMON}/third-party/LZMA/SDK/C/LzmaDec.c
                              ${COMMON}/third-party/LZMA/SDK/C/LzFind.c
                              PROPERTIES COMPILE_OPTIONS -fno-sanitize=alignment)
  SET_SOURCE_FILES_PROPERTIES(${COMMON}/third-party/LZMA/SDK/C/LzmaEnc.c
                              PROPERTIES COMPILE_OPTIONS -fno-sanitize=undefined)
  # The inverse transform of libwebp overflows for coefficients that only a damaged picture has. The result is a
  # wrong color, which is limited to a byte
  SET_SOURCE_FILES_PROPERTIES(${COMMON}/third-party/libwebp/src/dsp/dec.c
                              PROPERTIES COMPILE_OPTIONS -fno-sanitize=signed-integer-overflow)
ENDIF()

IF(UEFITOOL_TESTS_SANITIZE_THREADS)
  TARGET_COMPILE_OPTIONS(uefitool_common PUBLIC -fsanitize=thread -fno-omit-frame-pointer)
  TARGET_LINK_OPTIONS(uefitool_common PUBLIC -fsanitize=thread)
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
  # Targets that wrap the input into an image where the NVRAM, ME, FIT or AMD parser finds it, and the targets
  # of the joiner of split code, of the verifier of PKCS#7 signatures, of the packers of Deflate, LZ4 and
  # Zstandard and of the readers of pictures
  FOREACH(WRAPPED nvram me fit amd splitcode pkcs7 deflate lz4 zstd jpeg pictures)
    STRING(TOUPPER ${WRAPPED} WRAPPED_UPPER)
    ADD_EXECUTABLE(uefitool_${WRAPPED}_fuzzer fuzz/wrapped_fuzzer.cpp)
    TARGET_COMPILE_DEFINITIONS(uefitool_${WRAPPED}_fuzzer PRIVATE FUZZ_TARGET_${WRAPPED_UPPER})
    TARGET_LINK_LIBRARIES(uefitool_${WRAPPED}_fuzzer PRIVATE uefitool_common)
    TARGET_LINK_OPTIONS(uefitool_${WRAPPED}_fuzzer PRIVATE -fsanitize=fuzzer)
  ENDFOREACH()
  TARGET_SOURCES(uefitool_jpeg_fuzzer PRIVATE ../UEFITool/jpegreader.cpp)
  TARGET_SOURCES(uefitool_pictures_fuzzer PRIVATE ../UEFITool/gifreader.cpp ../UEFITool/pcxreader.cpp
                 ../UEFITool/tgareader.cpp ../UEFITool/webpreader.cpp)
  TARGET_LINK_LIBRARIES(uefitool_pictures_fuzzer PRIVATE uefitool_webp)
  # The target of the lists of changes, on an image made with the helpers of the unit tests, whose checks are off
  ADD_EXECUTABLE(uefitool_changelist_fuzzer fuzz/changelist_fuzzer.cpp unit/image_helpers.cpp
                 unit/parsed_image.cpp)
  TARGET_COMPILE_DEFINITIONS(uefitool_changelist_fuzzer PRIVATE
                             DOCTEST_CONFIG_DISABLE DOCTEST_CONFIG_EVALUATE_ASSERTS_EVEN_WHEN_DISABLED
                             DOCTEST_CONFIG_ASSERTS_RETURN_VALUES)
  TARGET_LINK_LIBRARIES(uefitool_changelist_fuzzer PRIVATE uefitool_common)
  TARGET_LINK_OPTIONS(uefitool_changelist_fuzzer PRIVATE -fsanitize=fuzzer)
  # The split-code target packs an input with the image builder's LZMA encoder when it saves it as an image
  SET(LZMA_ENCODER_SOURCES ${COMMON_BUILDER_SOURCES})
  LIST(FILTER LZMA_ENCODER_SOURCES INCLUDE REGEX "/LZMA/")
  TARGET_SOURCES(uefitool_splitcode_fuzzer PRIVATE ${LZMA_ENCODER_SOURCES})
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
ADD_EXECUTABLE(uefitool_snapshot snapshot/snapshot.cpp snapshot/layoutlog.cpp snapshot/replacelog.cpp)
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
               unit/parsed_image.cpp unit/hashed_images.cpp unit/qualcomm_images.cpp unit/cbfs_images.cpp
               unit/ubytearray_tests.cpp unit/ustring_tests.cpp
               unit/treemodel_tests.cpp unit/parserinvariants_tests.cpp unit/utility_tests.cpp
               unit/certificate_chains.cpp unit/certificates_tests.cpp
               unit/crypto_tests.cpp unit/bytereader_tests.cpp unit/databases_tests.cpp
               unit/ffsparser_tests.cpp unit/resolver_tests.cpp unit/formats_tests.cpp
               unit/messages_tests.cpp unit/nvramparser_tests.cpp
               unit/parsercontext_tests.cpp
               unit/integritychecks_tests.cpp
               unit/wantedsamples_tests.cpp
               unit/protectedranges_tests.cpp
               unit/resumemodules_tests.cpp
               unit/iteminfo_tests.cpp
               unit/ffsbuilder_tests.cpp unit/builderfields_tests.cpp
               unit/builderlayout_tests.cpp unit/roomsteps_tests.cpp
               unit/layout_tests.cpp unit/microcodelayout_tests.cpp
               unit/cbfslayout_tests.cpp
               unit/startorder_tests.cpp unit/fileorder_tests.cpp
               unit/volumeversion_tests.cpp unit/largeitems_tests.cpp
               unit/renewedhashes_tests.cpp
               unit/microcodebuild_tests.cpp unit/microcodecount_tests.cpp
               unit/hashbuild_tests.cpp unit/tablebuild_tests.cpp
               unit/compressedbiosbuild_tests.cpp
               unit/rebaseimage_tests.cpp
               unit/buildeffects_tests.cpp
               unit/buildoutcome_tests.cpp unit/buildreport_tests.cpp
               ../UEFIBuild/arguments.cpp unit/builderarguments_tests.cpp
               ../common/console.cpp unit/console_tests.cpp
               ../UEFITool/jpegreader.cpp unit/jpegreader_tests.cpp
               ../UEFITool/gifreader.cpp ../UEFITool/pcxreader.cpp ../UEFITool/tgareader.cpp
               ../UEFITool/webpreader.cpp unit/picturereaders_tests.cpp
               unit/files_tests.cpp
               ../UEFIBuild/uefibuild.cpp unit/uefibuild_tests.cpp
               unit/buildsession_tests.cpp
               unit/changelist_tests.cpp
               unit/utef_json_tests.cpp
               unit/utef_names_tests.cpp
               unit/utef_changes_tests.cpp
               unit/utef_outcome_tests.cpp
               unit/utef_places_tests.cpp
               unit/utef_treewriter_tests.cpp
               unit/cbfsbuild_tests.cpp
               unit/itemcopies_tests.cpp
               unit/listfiles_tests.cpp
               unit/listresolver_tests.cpp
               unit/treecomparison_tests.cpp
               ${COMMON}/compression/deflate_tight_tests.cpp
               ${COMMON}/compression/intel_split_code_tests.cpp
               ${COMMON}/compression/lz4_pack_tests.cpp
               ${COMMON}/compression/lz4_tests.cpp
               ${COMMON}/compression/zstandard_pack_tests.cpp
               ${COMMON}/compression/zstandard_tests.cpp
               ${COMMON}/compression/packing_tests.cpp
               ${COMMON}/compression/tiano_tests.cpp
               ${COMMON}/compression/tiano_tight_tests.cpp
               ${COMMON}/formats/absolute/absolute_agent_tests.cpp
               ${COMMON}/formats/amd/amd_apcb_tests.cpp
               ${COMMON}/formats/amd/amd_chipset_firmware_tests.cpp
               ${COMMON}/formats/amd/amd_efs_tests.cpp
               ${COMMON}/formats/amd/amd_image_tests.cpp
               ${COMMON}/formats/amd/amd_microcode_tests.cpp
               ${COMMON}/formats/amd/amd_psp_directory_tests.cpp
               ${COMMON}/formats/amd/amd_psp_file_tests.cpp
               ${COMMON}/formats/amd/amd_psp_signature_tests.cpp
               ${COMMON}/formats/ami/ami_boot_guard_settings_tests.cpp
               ${COMMON}/formats/ami/ami_capsule_header_tests.cpp
               ${COMMON}/formats/ami/ami_dmi_store_tests.cpp
               ${COMMON}/formats/ami/ami_firmware_id_tests.cpp
               ${COMMON}/formats/ami/ami_hash_file_tests.cpp
               ${COMMON}/formats/ami/ami_hashed_rom_layout_tests.cpp
               ${COMMON}/formats/ami/ami_microcode_table_tests.cpp
               ${COMMON}/formats/ami/ami_nvar_tests.cpp
               ${COMMON}/formats/ami/ami_rom_layout_tests.cpp
               ${COMMON}/formats/ami/ami_sign_on_tests.cpp
               ${COMMON}/formats/apple/apple_sysf_tests.cpp
               ${COMMON}/formats/asus/asus_backup_store_tests.cpp
               ${COMMON}/formats/asus/asus_controller_firmware_tests.cpp
               ${COMMON}/formats/asus/asus_gpnv_tests.cpp
               ${COMMON}/formats/coreboot/coreboot_archive_tests.cpp
               ${COMMON}/formats/coreboot/coreboot_cbfs_tests.cpp
               ${COMMON}/formats/coreboot/coreboot_flash_map_tests.cpp
               ${COMMON}/formats/coreboot/coreboot_gbb_tests.cpp
               ${COMMON}/formats/coreboot/coreboot_vboot_tests.cpp
               ${COMMON}/formats/controllers/controller_firmware_tests.cpp
               ${COMMON}/formats/controllers/cypress_firmware_tests.cpp
               ${COMMON}/formats/controllers/ene_firmware_tests.cpp
               ${COMMON}/formats/controllers/infineon_firmware_tests.cpp
               ${COMMON}/formats/controllers/ite_firmware_tests.cpp
               ${COMMON}/formats/controllers/microchip_firmware_tests.cpp
               ${COMMON}/formats/controllers/microchip_manifest_tests.cpp
               ${COMMON}/formats/controllers/nuvoton_firmware_tests.cpp
               ${COMMON}/formats/controllers/parade_firmware_tests.cpp
               ${COMMON}/formats/controllers/smsc_firmware_tests.cpp
               ${COMMON}/formats/controllers/smsc_keyboard_firmware_tests.cpp
               ${COMMON}/formats/controllers/ti_firmware_tests.cpp
               ${COMMON}/formats/dell/dell_component_list_tests.cpp
               ${COMMON}/formats/dell/dell_dvar_tests.cpp
               ${COMMON}/formats/dell/dell_hash_table_tests.cpp
               ${COMMON}/formats/dell/dell_record_table_tests.cpp
               ${COMMON}/formats/dell/dell_signature_tests.cpp
               ${COMMON}/formats/dell/dell_sist_block_tests.cpp
               ${COMMON}/formats/dell/dell_volume_hash_table_tests.cpp
               ${COMMON}/formats/dell/dell_wlan_firmware_tests.cpp
               ${COMMON}/formats/fujitsu/fujitsu_flash_map_tests.cpp
               ${COMMON}/formats/fujitsu/fujitsu_packed_tests.cpp
               ${COMMON}/formats/hp/hp_boot_block_tests.cpp
               ${COMMON}/formats/hp/hp_boot_copy_tests.cpp
               ${COMMON}/formats/hp/hp_controller_firmware_tests.cpp
               ${COMMON}/formats/hp/hp_copy_table_tests.cpp
               ${COMMON}/formats/hp/hp_flash_log_tests.cpp
               ${COMMON}/formats/hp/hp_hash_table_tests.cpp
               ${COMMON}/formats/hp/hp_hash_table_signature_tests.cpp
               ${COMMON}/formats/hp/hp_range_table_tests.cpp
               ${COMMON}/formats/hp/hp_rom_layout_tests.cpp
               ${COMMON}/formats/hp/hp_signature_page_tests.cpp
               ${COMMON}/formats/hp/hp_signature_tests.cpp
               ${COMMON}/formats/hp/hp_version_block_tests.cpp
               ${COMMON}/formats/hp/hp_volume_blocks_tests.cpp
               ${COMMON}/formats/hp/hp_volume_signature_tests.cpp
               ${COMMON}/formats/huawei/huawei_controller_firmware_tests.cpp
               ${COMMON}/formats/insyde/insyde_dmi_store_tests.cpp
               ${COMMON}/formats/insyde/insyde_fdc_tests.cpp
               ${COMMON}/formats/insyde/insyde_flash_device_map_tests.cpp
               ${COMMON}/formats/insyde/insyde_keyboard_firmware_tests.cpp
               ${COMMON}/formats/insyde/insyde_sbb_digest_tests.cpp
               ${COMMON}/formats/insyde/insyde_software_list_tests.cpp
               ${COMMON}/formats/insyde/insyde_key_file_tests.cpp
               ${COMMON}/formats/insyde/insyde_stored_file_tests.cpp
               ${COMMON}/formats/insyde/insyde_version_table_tests.cpp
               ${COMMON}/formats/intel/intel_acm_tests.cpp
               ${COMMON}/formats/intel/intel_bios_guard_tests.cpp
               ${COMMON}/formats/intel/intel_bios_id_tests.cpp
               ${COMMON}/formats/intel/intel_string_packs_tests.cpp
               ${COMMON}/formats/intel/intel_bios_info_tests.cpp
               ${COMMON}/formats/intel/intel_boot_guard_tests.cpp
               ${COMMON}/formats/intel/intel_cpd_tests.cpp
               ${COMMON}/formats/intel/intel_cpd_hashes_tests.cpp
               ${COMMON}/formats/intel/intel_bpdt_tests.cpp
               ${COMMON}/formats/intel/intel_cse_extension_tests.cpp
               ${COMMON}/formats/intel/intel_cse_fs_tests.cpp
               ${COMMON}/formats/intel/intel_fit_tests.cpp
               ${COMMON}/formats/intel/intel_fpt_tests.cpp
               ${COMMON}/formats/intel/intel_ifwi_tests.cpp
               ${COMMON}/formats/intel/intel_image_tests.cpp
               ${COMMON}/formats/intel/intel_imd_tests.cpp
               ${COMMON}/formats/intel/intel_flash_descriptor_tests.cpp
               ${COMMON}/formats/intel/intel_fsp_tests.cpp
               ${COMMON}/formats/intel/intel_fsp_info_tests.cpp
               ${COMMON}/formats/intel/intel_fsp_settings_tests.cpp
               ${COMMON}/formats/intel/intel_ppam_tests.cpp
               ${COMMON}/formats/intel/intel_punit_firmware_tests.cpp
               ${COMMON}/formats/intel/intel_boot_policy_tests.cpp
               ${COMMON}/formats/intel/intel_key_manifest_tests.cpp
               ${COMMON}/formats/intel/intel_key_signature_tests.cpp
               ${COMMON}/formats/intel/intel_me_manifest_tests.cpp
               ${COMMON}/formats/intel/intel_me_code_tests.cpp
               ${COMMON}/formats/intel/intel_pfr_tests.cpp
               ${COMMON}/formats/intel/intel_pfr_update_tests.cpp
               ${COMMON}/formats/intel/intel_platform_boot_policy_tests.cpp
               ${COMMON}/formats/intel/intel_microcode_tests.cpp
               ${COMMON}/formats/intel/intel_thunderbolt_firmware_tests.cpp
               ${COMMON}/formats/intel/intel_vbt_tests.cpp
               ${COMMON}/formats/lenovo/lenovo_area_table_tests.cpp
               ${COMMON}/formats/lenovo/lenovo_flash_map_tests.cpp
               ${COMMON}/formats/lenovo/lenovo_lenv_tests.cpp
               ${COMMON}/formats/lenovo/lenovo_obb_digest_tests.cpp
               ${COMMON}/formats/lenovo/lenovo_tcpa_block_tests.cpp
               ${COMMON}/formats/lenovo/lenovo_tpm_firmware_tests.cpp
               ${COMMON}/formats/lenovo/lenovo_vpd_tests.cpp
               ${COMMON}/formats/microsoft/microsoft_region_list_tests.cpp
               ${COMMON}/formats/microsoft/microsoft_slic_tests.cpp
               ${COMMON}/formats/misc/fasr_manifest_tests.cpp
               ${COMMON}/formats/misc/picture_list_tests.cpp
               ${COMMON}/formats/misc/pictures_tests.cpp
               ${COMMON}/formats/misc/sounds_tests.cpp
               ${COMMON}/formats/misc/smbios_table_tests.cpp
               ${COMMON}/formats/msi/msi_data_tests.cpp
               ${COMMON}/formats/phoenix/phoenix_cmdb_tests.cpp
               ${COMMON}/formats/phoenix/phoenix_cmos_map_tests.cpp
               ${COMMON}/formats/phoenix/phoenix_key_file_tests.cpp
               ${COMMON}/formats/phoenix/phoenix_evsa_tests.cpp
               ${COMMON}/formats/phoenix/phoenix_flash_map_tests.cpp
               ${COMMON}/formats/phoenix/phoenix_hash_file_tests.cpp
               ${COMMON}/formats/phoenix/phoenix_volume_tests.cpp
               ${COMMON}/formats/qualcomm/qualcomm_hash_segment_tests.cpp
               ${COMMON}/formats/qualcomm/qualcomm_image_tests.cpp
               ${COMMON}/formats/qualcomm/qualcomm_var2_tests.cpp
               ${COMMON}/formats/sony/sony_picture_tests.cpp
               ${COMMON}/formats/uefi/uefi_acpi_tests.cpp
               ${COMMON}/formats/uefi/uefi_capsule_tests.cpp
               ${COMMON}/formats/uefi/uefi_build_path_tests.cpp
               ${COMMON}/formats/uefi/uefi_depex_tests.cpp
               ${COMMON}/formats/uefi/uefi_trusted_key_hash_tests.cpp
               ${COMMON}/formats/uefi/uefi_fmp_capsule_tests.cpp
               ${COMMON}/formats/uefi/uefi_pkcs7_tests.cpp
               ${COMMON}/formats/uefi/uefi_secure_boot_keys_tests.cpp
               ${COMMON}/formats/uefi/uefi_ftw_tests.cpp
               ${COMMON}/formats/uefi/uefi_image_descriptor_tests.cpp
               ${COMMON}/formats/uefi/uefi_default_settings_tests.cpp
               ${COMMON}/formats/uefi/uefi_nsdb_tests.cpp
               ${COMMON}/formats/uefi/uefi_option_rom_tests.cpp
               ${COMMON}/formats/uefi/uefi_pe_tests.cpp
               ${COMMON}/formats/uefi/uefi_package_offsets_tests.cpp
               ${COMMON}/formats/uefi/uefi_pcd_database_tests.cpp
               ${COMMON}/formats/uefi/uefi_startup_ap_tests.cpp
               ${COMMON}/formats/uefi/uefi_volume_template_tests.cpp
               ${COMMON}/formats/uefi/uefi_volume_tests.cpp
               ${COMMON}/formats/uefi/uefi_section_tests.cpp
               ${COMMON}/formats/uefi/uefi_file_tests.cpp
               ${COMMON}/formats/uefi/uefi_volume_entry_tests.cpp
               ${COMMON}/formats/uefi/uefi_vss_tests.cpp)
TARGET_LINK_LIBRARIES(uefitool_unit_tests PRIVATE uefitool_common uefitool_webp)
IF(UEFITOOL_TESTS_USE_QT)
  # The searches and threads of the GUI, which only Qt builds have
  SET_TARGET_PROPERTIES(uefitool_unit_tests PROPERTIES AUTOMOC ON)
  FIND_PACKAGE(Threads REQUIRED)
  TARGET_LINK_LIBRARIES(uefitool_unit_tests PRIVATE Threads::Threads)
  TARGET_SOURCES(uefitool_unit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/unit/ffsfinder_tests.cpp
                 ${CMAKE_CURRENT_SOURCE_DIR}/unit/changedtreemodel_tests.cpp
                 ${CMAKE_CURRENT_SOURCE_DIR}/unit/imagechanger_tests.cpp
                 ${CMAKE_CURRENT_SOURCE_DIR}/unit/threads_tests.cpp
                 ${CMAKE_CURRENT_SOURCE_DIR}/../UEFITool/changedtreemodel.cpp
                 ${CMAKE_CURRENT_SOURCE_DIR}/../UEFITool/imagechanger.cpp
                 ${CMAKE_CURRENT_SOURCE_DIR}/../UEFITool/ffsfinder.cpp)
ENDIF()
TARGET_COMPILE_DEFINITIONS(uefitool_unit_tests PRIVATE UEFITOOL_LEAKED_KEYS="${COMMON}/leakedkeys.pem"
                                                       UEFITOOL_UTEF_SCHEMA="${COMMON}/utef/utef.schema.json"
                                                       UEFITOOL_UTEF_EXAMPLES="${COMMON}/utef/examples")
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
  ADD_TEST(NAME guids_${UEFITOOL_BACKEND}
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/../guids.py check)
ENDIF()
IF(Python3_FOUND AND UEFITOOL_CORPUS)
  # Full corpus trees of the Qt builds, with the model test of the same parse where Qt Test is found, and the log
  # of each image built anew from its tree. Every snapshot holds the parser's own tree contract check, and the
  # plain builds' trees come from their brute-force run below, as a brute-force tree holds the normal one
  IF(UEFITOOL_BACKEND STREQUAL qt)
    SET(MODELTEST_WORK)
    IF(TARGET uefitool_modeltest)
      SET(MODELTEST_WORK --modeltest-work ${CMAKE_CURRENT_BINARY_DIR}/modeltest-corpus-work)
    ENDIF()
    ADD_TEST(NAME snapshot_qt
      COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/snapshot/snapshots.py check
              --tool $<TARGET_FILE:uefitool_snapshot> --backend qt
              --work ${CMAKE_CURRENT_BINARY_DIR}/snapshot-work ${MODELTEST_WORK}
              --buildlog-work ${CMAKE_CURRENT_BINARY_DIR}/buildlog-corpus-work)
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
              --timeout 300 --work ${CMAKE_CURRENT_BINARY_DIR}/crafted-work
              --buildlog-work ${CMAKE_CURRENT_BINARY_DIR}/buildlog-crafted-work)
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
