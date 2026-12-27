CMAKE_MINIMUM_REQUIRED(VERSION 3.22)

PROJECT(UEFIExtract)

SET(CMAKE_CXX_STANDARD 11)
SET(CMAKE_CXX_STANDARD_REQUIRED ON)
SET(CMAKE_CXX_EXTENSIONS OFF)

IF(NOT TARGET uefitool_common)
 ADD_SUBDIRECTORY(../common "${CMAKE_BINARY_DIR}/common")
ENDIF()

SET(PROJECT_SOURCES
 uefiextract_main.cpp
 ffsdumper.cpp
 patternfinder.cpp
 findcommand.cpp
 utefcommand.cpp
 searchpattern.cpp
 ../common/console.cpp
)

ADD_EXECUTABLE(UEFIExtract ${PROJECT_SOURCES} uefiextract.manifest)

TARGET_LINK_LIBRARIES(UEFIExtract PRIVATE uefitool_common)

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
