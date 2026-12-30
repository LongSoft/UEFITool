CMAKE_MINIMUM_REQUIRED(VERSION 3.22)

PROJECT(UEFITool_common LANGUAGES C CXX)

# Libraries of the sources of common/, so programs that are built together compile them once. A program adds this
# folder with ADD_SUBDIRECTORY, unless another one has done so already.

# Makefiles and Ninja optimize nothing without a build type, and ignore the --config of cmake --build. The cache
# entry makes Release the default of the whole build, programs included
IF(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
 SET(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
ENDIF()

SET(CMAKE_CXX_STANDARD 11)
SET(CMAKE_CXX_STANDARD_REQUIRED ON)
SET(CMAKE_CXX_EXTENSIONS OFF)

INCLUDE(sources.cmake)

# The C sources, which are the same code with Qt and without it
SET(C_SOURCES ${COMMON_SOURCES})
LIST(FILTER C_SOURCES INCLUDE REGEX "\\.c$")
ADD_LIBRARY(uefitool_c STATIC ${C_SOURCES})

# The engine with our own types. The GUI compiles these sources itself, with the types of Qt
SET(CXX_SOURCES ${COMMON_SOURCES})
LIST(FILTER CXX_SOURCES EXCLUDE REGEX "\\.c$")
ADD_LIBRARY(uefitool_common STATIC EXCLUDE_FROM_ALL ${CXX_SOURCES})
TARGET_LINK_LIBRARIES(uefitool_common PUBLIC uefitool_c)

# Windows gives a 32-bit program 2 GB of memory unless it says that it can use more. Two trees of a large image
# come close to that. Programs of 64 bits say so by default
IF(MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 4)
 TARGET_LINK_OPTIONS(uefitool_c INTERFACE /LARGEADDRESSAWARE)
ENDIF()

# The image builder, for the programs that change images
ADD_LIBRARY(uefitool_builder STATIC EXCLUDE_FROM_ALL ${COMMON_BUILDER_SOURCES})
TARGET_LINK_LIBRARIES(uefitool_builder PUBLIC uefitool_common)

# The decoder of WebP pictures, for the GUI. Its files include each other from the top of its folder
ADD_LIBRARY(uefitool_webp STATIC EXCLUDE_FROM_ALL ${COMMON_WEBP_SOURCES})
TARGET_INCLUDE_DIRECTORIES(uefitool_webp PRIVATE "${CMAKE_CURRENT_LIST_DIR}/third-party/libwebp")

# The warnings qmake turns on by default, and all of those about format strings, which uefitool.pro adds. So every
# build shows a new warning, not only the qmake one
IF(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
 TARGET_COMPILE_OPTIONS(uefitool_c PRIVATE -Wall -Wextra -Wformat=2)
 TARGET_COMPILE_OPTIONS(uefitool_common PRIVATE -Wall -Wextra -Wformat=2)
 TARGET_COMPILE_OPTIONS(uefitool_builder PRIVATE -Wall -Wextra -Wformat=2)
 TARGET_COMPILE_OPTIONS(uefitool_webp PRIVATE -Wall -Wextra -Wformat=2)
ENDIF()
