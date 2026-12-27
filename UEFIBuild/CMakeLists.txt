CMAKE_MINIMUM_REQUIRED(VERSION 3.22)

PROJECT(UEFIBuild)

SET(CMAKE_CXX_STANDARD 11)
SET(CMAKE_CXX_STANDARD_REQUIRED ON)
SET(CMAKE_CXX_EXTENSIONS OFF)

IF(NOT TARGET uefitool_common)
 ADD_SUBDIRECTORY(../common "${CMAKE_BINARY_DIR}/common")
ENDIF()

SET(PROJECT_SOURCES
 uefibuild_main.cpp
 uefibuild.cpp
 arguments.cpp
 ../common/console.cpp
)

ADD_EXECUTABLE(UEFIBuild ${PROJECT_SOURCES} uefibuild.manifest)

TARGET_LINK_LIBRARIES(UEFIBuild PRIVATE uefitool_builder)

# The warnings qmake turns on by default, so every build shows a new warning, not only the qmake one
IF(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
 TARGET_COMPILE_OPTIONS(UEFIBuild PRIVATE -Wall -Wextra)
ENDIF()

IF(UNIX)
 SET_TARGET_PROPERTIES(UEFIBuild PROPERTIES OUTPUT_NAME uefibuild)
ENDIF()

INSTALL(
 TARGETS UEFIBuild
 RUNTIME DESTINATION bin
)
