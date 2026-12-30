CMAKE_MINIMUM_REQUIRED(VERSION 3.22)

PROJECT(UEFITool LANGUAGES C CXX)

SET(CMAKE_CXX_STANDARD 11)
SET(CMAKE_CXX_STANDARD_REQUIRED ON)
SET(CMAKE_CXX_EXTENSIONS OFF)

FIND_PACKAGE(Qt6 REQUIRED COMPONENTS Widgets)

SET(PROJECT_FORMS
 uefitool.ui
 searchdialog.ui
 hexviewdialog.ui
 gotobasedialog.ui
 gotoaddressdialog.ui
 )

SET(PROJECT_HEADERS
 uefitool.h
 hexspinbox.h
 builderpanel.h
 changedtreemodel.h
 coveragedelegate.h
 searchdialog.h
 hexbars.h
 hexsearchbar.h
 hexoffsetbar.h
 hexviewdialog.h
 imagechanger.h
 hashesdialog.h
 pictureviewer.h
 jpegreader.h
 picturepixels.h
 gifreader.h
 pcxreader.h
 tgareader.h
 webpreader.h
 gotobasedialog.h
 gotoaddressdialog.h
)

INCLUDE(../common/sources.cmake)

IF(NOT TARGET uefitool_common)
 ADD_SUBDIRECTORY(../common "${CMAKE_BINARY_DIR}/common")
ENDIF()

# The C sources are in a library, and the GUI compiles the others with the types of Qt
LIST(FILTER COMMON_SOURCES EXCLUDE REGEX "\\.c$")

SET(PROJECT_SOURCES
 icons/uefitool.icns
 uefitool.rc
 uefitool_main.cpp
 uefitool.cpp
 uefitool_changes.cpp
 builderpanel.cpp
 searchdialog.cpp
 hexbars.cpp
 hexsearchbar.cpp
 hexoffsetbar.cpp
 hexviewdialog.cpp
 imagechanger.cpp
 hashesdialog.cpp
 pictureviewer.cpp
 jpegreader.cpp
 gifreader.cpp
 pcxreader.cpp
 tgareader.cpp
 webpreader.cpp
 hexlineedit.cpp
 ffsfinder.cpp
 hexspinbox.cpp
 changedtreemodel.cpp
 coveragedelegate.cpp
 ${COMMON_SOURCES}
 ${COMMON_BUILDER_SOURCES}
)

QT_ADD_RESOURCES(PROJECT_SOURCES
 uefitool.qrc
)

SET_SOURCE_FILES_PROPERTIES(icons/uefitool.icns PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")

ADD_EXECUTABLE(UEFITool ${PROJECT_HEADERS} ${PROJECT_FORMS} ${PROJECT_SOURCES})

TARGET_INCLUDE_DIRECTORIES(UEFITool PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

TARGET_LINK_LIBRARIES(UEFITool PRIVATE uefitool_c uefitool_webp Qt6::Widgets)

ADD_SUBDIRECTORY(QHexView)
TARGET_LINK_LIBRARIES(UEFITool PRIVATE QHexView)

# The warnings qmake turns on by default, and all of those about format strings, which uefitool.pro adds. So every
# build shows a new warning, not only the qmake one
IF(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
 TARGET_COMPILE_OPTIONS(UEFITool PRIVATE -Wall -Wextra -Wformat=2)
 TARGET_COMPILE_OPTIONS(QHexView PRIVATE -Wall -Wextra -Wformat=2)
ENDIF()

IF(APPLE)
 # Info.plist has the names that qmake fills in: the version of version.h, and the lowest macOS, which is the one
 # Qt supports if the build doesn't say
 SET(VERSION_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/../version.h")
 SET_PROPERTY(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${VERSION_HEADER}")
 FILE(STRINGS "${VERSION_HEADER}" VERSION_LINE REGEX "^#define PROGRAM_VERSION ")
 STRING(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" FULL_VERSION "${VERSION_LINE}")
 SET(MACOSX_DEPLOYMENT_TARGET "${CMAKE_OSX_DEPLOYMENT_TARGET}")
 IF(NOT MACOSX_DEPLOYMENT_TARGET)
  SET(MACOSX_DEPLOYMENT_TARGET "${QT_SUPPORTED_MIN_MACOS_VERSION}")
 ENDIF()
ENDIF()

SET_TARGET_PROPERTIES(UEFITool PROPERTIES
 WIN32_EXECUTABLE ON
 MACOSX_BUNDLE ON
 MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
 AUTOMOC ON
 AUTOUIC ON
)

IF(UNIX AND (NOT APPLE) AND (NOT CYGWIN))
 SET_TARGET_PROPERTIES(UEFITool PROPERTIES OUTPUT_NAME uefitool)
 INSTALL(FILES icons/uefitool_16x16.png   DESTINATION share/icons/hicolor/16x16/apps   RENAME uefitool.png)
 INSTALL(FILES icons/uefitool_32x32.png   DESTINATION share/icons/hicolor/32x32/apps   RENAME uefitool.png)
 INSTALL(FILES icons/uefitool_48x48.png   DESTINATION share/icons/hicolor/48x48/apps   RENAME uefitool.png)
 INSTALL(FILES icons/uefitool_64x64.png   DESTINATION share/icons/hicolor/64x64/apps   RENAME uefitool.png)
 INSTALL(FILES icons/uefitool_128x128.png DESTINATION share/icons/hicolor/128x128/apps RENAME uefitool.png)
 INSTALL(FILES icons/uefitool_256x256.png DESTINATION share/icons/hicolor/256x256/apps RENAME uefitool.png)
 INSTALL(FILES icons/uefitool_512x512.png DESTINATION share/icons/hicolor/512x512/apps RENAME uefitool.png)
 INSTALL(FILES uefitool.desktop DESTINATION share/applications)
ENDIF()

INSTALL(TARGETS UEFITool BUNDLE DESTINATION "/Applications" )
