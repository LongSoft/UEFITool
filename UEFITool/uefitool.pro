QT += core gui widgets

TARGET = UEFITool
TEMPLATE = app

# Built in the repository root, a binary without an extension would take the name of the UEFITool folder there
!win32:!app_bundle:equals(OUT_PWD, $$clean_path($$PWD/..)): DESTDIR = $$OUT_PWD/bin

CONFIG += c++11

# The macOS release targets 11.0; the default of Qt 5 is older than the C++ library of current SDKs supports
macx: QMAKE_MACOSX_DEPLOYMENT_TARGET = 11.0

HEADERS += uefitool.h \
 searchdialog.h \
 hexviewdialog.h \
 gotobasedialog.h \
 gotoaddressdialog.h \
 hexlineedit.h \
 ffsfinder.h \
 hexspinbox.h \
 ../common/fitparser.h \
 ../common/guiddatabase.h \
 ../common/keydatabase.h \
 ../common/nvram.h \
 ../common/nvramparser.h \
 ../common/meparser.h \
 ../common/ffsops.h \
 ../common/basetypes.h \
 ../common/bounds_safety.h \
 ../common/bytereader.h \
 ../common/descriptor.h \
 ../common/gbe.h \
 ../common/acpi.h \
 ../common/controllerfirmware.h \
 ../common/embeddeddata.h \
 ../common/phoenixvolume.h \
 ../common/fspmanifest.h \
 ../common/hprangetable.h \
 ../common/me.h \
 ../common/ffs.h \
 ../common/peimage.h \
 ../common/types.h \
 ../common/utility.h \
 ../common/messages.h \
 ../common/iteminfo.h \
 ../common/messagenumbers.h \
 ../common/records.h \
 ../common/ffsbuilder.h \
 ../common/ffsparser.h \
 ../common/parserinvariants.h \
 ../common/resolver.h \
 ../common/ffsreport.h \
 ../common/treeitem.h \
 ../common/intel_fit.h \
 ../common/intel_microcode.h \
 ../common/amdimagestate.h \
 ../common/parsercontext.h \
 ../common/formats/formats.h \
 ../common/formats/ami/ami_rom_layout.h \
 ../common/formats/asus/asus_backup_store.h \
 ../common/formats/controllers/microchip_manifest.h \
 ../common/formats/dell/dell_hash_table.h \
 ../common/formats/dell/dell_record_table.h \
 ../common/formats/dell/dell_signature.h \
 ../common/formats/dell/dell_sist_block.h \
 ../common/formats/fujitsu/fujitsu_packed.h \
 ../common/formats/hp/hp_boot_block.h \
 ../common/formats/hp/hp_copy_table.h \
 ../common/formats/hp/hp_flash_log.h \
 ../common/formats/hp/hp_signature.h \
 ../common/formats/hp/hp_signature_page.h \
 ../common/formats/hp/hp_version_block.h \
 ../common/formats/insyde/insyde_blocks.h \
 ../common/formats/insyde/insyde_dmi_store.h \
 ../common/formats/insyde/insyde_software_list.h \
 ../common/formats/insyde/insyde_stored_file.h \
 ../common/formats/insyde/insyde_version_table.h \
 ../common/formats/intel/intel_bios_info.h \
 ../common/formats/intel/intel_pfr.h \
 ../common/formats/lenovo/lenovo_area_table.h \
 ../common/formats/lenovo/lenovo_flash_map.h \
 ../common/formats/lenovo/lenovo_vpd.h \
 ../common/formats/msi/msi_data.h \
 ../common/formats/sony/sony_picture.h \
 ../common/amd_microcode.h \
 ../common/treemodel.h \
 ../common/LZMA/LzmaCompress.h \
 ../common/LZMA/LzmaDecompress.h \
 ../common/Tiano/EfiTianoDecompress.h \
 ../common/Tiano/EfiTianoCompress.h \
 ../common/ustring.h \
 ../common/ubytearray.h \
 ../common/umemstream.h \
 ../common/crypto/sha1.h \
 ../common/crypto/sha2.h \
 ../common/csehuffman/csehuffmantables.h \
 ../common/crypto/sm3.h \
 ../common/crypto/modular.h \
 ../common/crypto/rsa.h \
 ../common/crypto/ecdsa.h \
 ../common/generated/kaitai_ami_nvar.h \
 ../common/generated/kaitai_apple_sysf.h \
 ../common/generated/kaitai_dell_dvar.h \
 ../common/generated/kaitai_edk2_vss.h \
 ../common/generated/kaitai_edk2_vss2.h \
 ../common/generated/kaitai_edk2_ftw.h \
 ../common/generated/kaitai_insyde_fdc.h \
 ../common/generated/kaitai_insyde_fdm.h \
 ../common/generated/kaitai_ms_slic_marker.h \
 ../common/generated/kaitai_ms_slic_pubkey.h \
 ../common/generated/kaitai_phoenix_flm.h \
 ../common/generated/kaitai_phoenix_evsa.h \
 ../common/generated/kaitai_intel_acbp_v1.h \
 ../common/generated/kaitai_intel_acbp_v2.h \
 ../common/generated/kaitai_intel_keym_v1.h \
 ../common/generated/kaitai_intel_keym_v2.h \
 ../common/generated/kaitai_intel_acm.h \
 ../common/kaitai/kaitaistream.h \
 ../common/kaitai/kaitaistruct.h \
 ../common/kaitai/exceptions.h \
 ../common/zlib/zlib.h \
 ../common/zlib/crc32.h \
 ../version.h \
 QHexView/include/QHexView/model/buffer/qhexbuffer.h \
 QHexView/include/QHexView/model/buffer/qdevicebuffer.h \
 QHexView/include/QHexView/model/buffer/qmemorybuffer.h \
 QHexView/include/QHexView/model/buffer/qmappedfilebuffer.h \
 QHexView/include/QHexView/model/commands/hexviewcommand.h \
 QHexView/include/QHexView/model/commands/insertcommand.h \
 QHexView/include/QHexView/model/commands/removecommand.h \
 QHexView/include/QHexView/model/commands/replacecommand.h \
 QHexView/include/QHexView/model/qhexcursor.h \
 QHexView/include/QHexView/model/qhexchanges.h \
 QHexView/include/QHexView/model/qhexdelegate.h \
 QHexView/include/QHexView/model/qhexdocument.h \
 QHexView/include/QHexView/model/qhexmetadata.h \
 QHexView/include/QHexView/model/qhexoptions.h \
 QHexView/include/QHexView/model/qhexutils.h \
 QHexView/include/QHexView/qhexview.h

SOURCES += uefitool_main.cpp \
 uefitool.cpp \
 searchdialog.cpp \
 hexviewdialog.cpp \
 hexlineedit.cpp \
 ffsfinder.cpp \
 hexspinbox.cpp \
 ../common/fitparser.cpp \
 ../common/guiddatabase.cpp \
 ../common/keydatabase.cpp \
 ../common/nvram.cpp \
 ../common/nvramparser.cpp \
 ../common/meparser.cpp \
 ../common/ffsops.cpp \
 ../common/types.cpp \
 ../common/descriptor.cpp \
 ../common/ffs.cpp \
 ../common/peimage.cpp \
 ../common/utility.cpp \
 ../common/ffsbuilder.cpp \
 ../common/ffsparser.cpp \
 ../common/ffsbruteforce.cpp \
 ../common/controllerfirmware.cpp \
 ../common/embeddeddata.cpp \
 ../common/phoenixvolume.cpp \
 ../common/fspmanifest.cpp \
 ../common/messages.cpp \
 ../common/iteminfo.cpp \
 ../common/parsercontext.cpp \
 ../common/formats/formats.cpp \
 ../common/formats/ami/ami_rom_layout.cpp \
 ../common/formats/asus/asus_backup_store.cpp \
 ../common/formats/controllers/microchip_manifest.cpp \
 ../common/formats/dell/dell_hash_table.cpp \
 ../common/formats/dell/dell_record_table.cpp \
 ../common/formats/dell/dell_signature.cpp \
 ../common/formats/dell/dell_sist_block.cpp \
 ../common/formats/fujitsu/fujitsu_packed.cpp \
 ../common/formats/hp/hp_boot_block.cpp \
 ../common/formats/hp/hp_copy_table.cpp \
 ../common/formats/hp/hp_flash_log.cpp \
 ../common/formats/hp/hp_signature.cpp \
 ../common/formats/hp/hp_signature_page.cpp \
 ../common/formats/hp/hp_version_block.cpp \
 ../common/formats/insyde/insyde_blocks.cpp \
 ../common/formats/insyde/insyde_dmi_store.cpp \
 ../common/formats/insyde/insyde_software_list.cpp \
 ../common/formats/insyde/insyde_stored_file.cpp \
 ../common/formats/insyde/insyde_version_table.cpp \
 ../common/formats/intel/intel_bios_info.cpp \
 ../common/formats/intel/intel_pfr.cpp \
 ../common/formats/lenovo/lenovo_area_table.cpp \
 ../common/formats/lenovo/lenovo_flash_map.cpp \
 ../common/formats/lenovo/lenovo_vpd.cpp \
 ../common/formats/msi/msi_data.cpp \
 ../common/formats/sony/sony_picture.cpp \
 ../common/hprangetable.cpp \
 ../common/parserinvariants.cpp \
 ../common/resolver.cpp \
 ../common/amd_microcode.cpp \
 ../common/ffsreport.cpp \
 ../common/treeitem.cpp \
 ../common/treemodel.cpp \
 ../common/brotli/common/constants.c \
 ../common/brotli/common/context.c \
 ../common/brotli/common/dictionary.c \
 ../common/brotli/common/platform.c \
 ../common/brotli/common/shared_dictionary.c \
 ../common/brotli/common/transform.c \
 ../common/brotli/dec/bit_reader.c \
 ../common/brotli/dec/decode.c \
 ../common/brotli/dec/huffman.c \
 ../common/brotli/dec/prefix.c \
 ../common/brotli/dec/state.c \
 ../common/brotli/dec/static_init.c \
 ../common/LZMA/LzmaCompress.c \
 ../common/LZMA/LzmaDecompress.c \
 ../common/LZMA/SDK/C/CpuArch.c \
 ../common/LZMA/SDK/C/Bra.c \
 ../common/LZMA/SDK/C/Bra86.c \
 ../common/LZMA/SDK/C/LzFind.c \
 ../common/LZMA/SDK/C/LzmaDec.c \
 ../common/LZMA/SDK/C/LzmaEnc.c \
 ../common/Tiano/EfiTianoDecompress.c \
 ../common/Tiano/EfiTianoCompress.c \
 ../common/Tiano/EfiTianoCompressLegacy.c \
 ../common/ustring.cpp \
 ../common/crypto/sha1.c \
 ../common/crypto/sha256.c \
 ../common/crypto/sha512.c \
 ../common/crypto/sm3.c \
 ../common/crypto/modular.c \
 ../common/crypto/rsa.c \
 ../common/crypto/ecdsa.c \
 ../common/generated/kaitai_ami_nvar.cpp \
 ../common/generated/kaitai_apple_sysf.cpp \
 ../common/generated/kaitai_dell_dvar.cpp \
 ../common/generated/kaitai_edk2_vss.cpp \
 ../common/generated/kaitai_edk2_vss2.cpp \
 ../common/generated/kaitai_edk2_ftw.cpp \
 ../common/generated/kaitai_insyde_fdc.cpp \
 ../common/generated/kaitai_insyde_fdm.cpp \
 ../common/generated/kaitai_ms_slic_marker.cpp \
 ../common/generated/kaitai_ms_slic_pubkey.cpp \
 ../common/generated/kaitai_phoenix_flm.cpp \
 ../common/generated/kaitai_phoenix_evsa.cpp \
 ../common/generated/kaitai_intel_acbp_v1.cpp \
 ../common/generated/kaitai_intel_acbp_v2.cpp \
 ../common/generated/kaitai_intel_keym_v1.cpp \
 ../common/generated/kaitai_intel_keym_v2.cpp \
 ../common/generated/kaitai_intel_acm.cpp \
 ../common/kaitai/kaitaistream.cpp \
 ../common/zlib/adler32.c \
 ../common/zlib/compress.c \
 ../common/zlib/crc32.c \
 ../common/zlib/deflate.c \
 ../common/zlib/gzclose.c \
 ../common/zlib/gzlib.c \
 ../common/zlib/gzread.c \
 ../common/zlib/gzwrite.c \
 ../common/zlib/inflate.c \
 ../common/zlib/infback.c \
 ../common/zlib/inftrees.c \
 ../common/zlib/inffast.c \
 ../common/zlib/trees.c \
 ../common/zlib/uncompr.c \
 ../common/zlib/zutil.c \
 QHexView/src/model/buffer/qhexbuffer.cpp \
 QHexView/src/model/buffer/qdevicebuffer.cpp \
 QHexView/src/model/buffer/qmemorybuffer.cpp \
 QHexView/src/model/buffer/qmappedfilebuffer.cpp \
 QHexView/src/model/commands/hexviewcommand.cpp \
 QHexView/src/model/commands/insertcommand.cpp \
 QHexView/src/model/commands/removecommand.cpp \
 QHexView/src/model/commands/replacecommand.cpp \
 QHexView/src/model/qhexcursor.cpp \
 QHexView/src/model/qhexdelegate.cpp \
 QHexView/src/model/qhexdocument.cpp \
 QHexView/src/model/qhexmetadata.cpp \
 QHexView/src/model/qhexutils.cpp \
 QHexView/src/qhexview.cpp

INCLUDEPATH += QHexView/include/

FORMS += uefitool.ui \
 searchdialog.ui \
 hexviewdialog.ui \
 gotobasedialog.ui \
 gotoaddressdialog.ui

RESOURCES += uefitool.qrc
RC_FILE = uefitool.rc
ICON = icons/uefitool.icns
QMAKE_BUNDLE_DATA += ICONFILE
QMAKE_INFO_PLIST = Info.plist
