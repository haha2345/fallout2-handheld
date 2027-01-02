## Toolchain file for Nintendo Switch homebrew with devkitA64 & libnx.
##
## Based on the devkitPro template (as used by ryandeering/fallout2-ce-switch).
## Differences for fallout2-handheld:
##   * keeps exceptions and RTTI (the engine uses throw/catch and std::terminate)
##   * reads DEVKITPRO from the environment (works for user-space installs too)

set(CMAKE_SYSTEM_NAME "Generic")
set(CMAKE_SYSTEM_VERSION "DKA-NX")
set(CMAKE_SYSTEM_PROCESSOR "aarch64")

# Set this to TRUE so the project's CMakeLists.txt can check for Switch builds.
set(SWITCH TRUE)
set(NX TRUE)

## devkitPro ecosystem settings

if(NOT DEFINED ENV{DEVKITPRO})
    message(FATAL_ERROR "Please set DEVKITPRO to your devkitPro installation.")
endif()

file(TO_CMAKE_PATH "$ENV{DEVKITPRO}" DEVKITPRO)
if(NOT IS_DIRECTORY "${DEVKITPRO}")
    message(FATAL_ERROR "DEVKITPRO points to a missing directory: ${DEVKITPRO}")
endif()

set(DEVKITA64 "${DEVKITPRO}/devkitA64")
set(LIBNX "${DEVKITPRO}/libnx")
set(PORTLIBS "${DEVKITPRO}/portlibs/switch")

if(WIN32)
    set(_host_suffix ".exe")
else()
    set(_host_suffix "")
endif()

set(CMAKE_C_COMPILER "${DEVKITA64}/bin/aarch64-none-elf-gcc${_host_suffix}")
set(CMAKE_CXX_COMPILER "${DEVKITA64}/bin/aarch64-none-elf-g++${_host_suffix}")
set(CMAKE_LINKER "${DEVKITA64}/bin/aarch64-none-elf-ld${_host_suffix}" CACHE STRING "")
set(CMAKE_AR "${DEVKITA64}/bin/aarch64-none-elf-gcc-ar${_host_suffix}" CACHE STRING "")
set(CMAKE_AS "${DEVKITA64}/bin/aarch64-none-elf-as${_host_suffix}" CACHE STRING "")
set(CMAKE_NM "${DEVKITA64}/bin/aarch64-none-elf-gcc-nm${_host_suffix}" CACHE STRING "")
set(CMAKE_RANLIB "${DEVKITA64}/bin/aarch64-none-elf-gcc-ranlib${_host_suffix}" CACHE STRING "")

# devkitPro tools (nacptool, elf2nro, ...) live in tools/bin.
list(APPEND CMAKE_PROGRAM_PATH "${DEVKITPRO}/tools/bin")
list(APPEND CMAKE_PROGRAM_PATH "${DEVKITA64}/bin")

set(WITH_PORTLIBS ON CACHE BOOL "Use portlibs?")

if(WITH_PORTLIBS)
    set(CMAKE_FIND_ROOT_PATH "${DEVKITPRO}" "${DEVKITA64}" "${PORTLIBS}")
else()
    set(CMAKE_FIND_ROOT_PATH "${DEVKITPRO}" "${DEVKITA64}")
endif()

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

set(CMAKE_INSTALL_PREFIX "${PORTLIBS}" CACHE PATH "Install libraries to the portlibs directory")
set(CMAKE_PREFIX_PATH "${PORTLIBS}" CACHE PATH "Find libraries in the portlibs directory")

## Options for code generation

# Technically, the Switch does support shared libraries, but the toolchain doesn't.
set_property(GLOBAL PROPERTY TARGET_SUPPORTS_SHARED_LIBS FALSE)

add_definitions(-DSWITCH -D__SWITCH__)

set(ARCH "-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE")
# The engine is compiled with -std=c++17 (no GNU extensions => __STRICT_ANSI__),
# which makes newlib hide POSIX declarations (fileno, M_PI, LLONG_MAX, inet_ntop
# constants, ...). _GNU_SOURCE turns the full newlib API surface back on.
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -D_GNU_SOURCE -g -O2 -ffunction-sections -fdata-sections ${ARCH}" CACHE STRING "C flags")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${CMAKE_C_FLAGS}" CACHE STRING "C++ flags")
set(CMAKE_ASM_FLAGS "${CMAKE_ASM_FLAGS} -g ${ARCH}" CACHE STRING "ASM flags")

# Link every executable with the libnx specs (newlib syscalls, entry point, sections).
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -specs=${LIBNX}/switch.specs" CACHE STRING "Executable linker flags")

# The game's platform layer opens the SD card itself (src/win32.cc) and expects
# the default libnx initialisation (__appInit) to have run before main().
