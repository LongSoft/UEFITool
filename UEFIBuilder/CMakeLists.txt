CMAKE_MINIMUM_REQUIRED(VERSION 3.22)

PROJECT(UEFIBuilder)

SET(CMAKE_CXX_STANDARD 11)
SET(CMAKE_CXX_STANDARD_REQUIRED ON)
SET(CMAKE_CXX_EXTENSIONS OFF)

IF(NOT TARGET uefitool_common)
 ADD_SUBDIRECTORY(../common "${CMAKE_BINARY_DIR}/common")
ENDIF()

SET(PROJECT_SOURCES
 uefibuilder_main.cpp
 uefibuilder.cpp
 arguments.cpp
 console.cpp
 files.cpp
)

ADD_EXECUTABLE(UEFIBuilder ${PROJECT_SOURCES} uefibuilder.manifest)

TARGET_LINK_LIBRARIES(UEFIBuilder PRIVATE uefitool_builder)

# The warnings qmake turns on by default, so every build shows a new warning, not only the qmake one
IF(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
 TARGET_COMPILE_OPTIONS(UEFIBuilder PRIVATE -Wall -Wextra)
ENDIF()

IF(UNIX)
 SET_TARGET_PROPERTIES(UEFIBuilder PROPERTIES OUTPUT_NAME uefibuilder)
ENDIF()

INSTALL(
 TARGETS UEFIBuilder
 RUNTIME DESTINATION bin
)
