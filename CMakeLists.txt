cmake_minimum_required(VERSION 3.13)
project(arqDOS C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
add_compile_options(-Wall -Wextra -Wno-unused-parameter)

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^arm" AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
	include(CheckCSourceCompiles)
	check_c_source_compiles("#if !defined(__ARM_ARCH) || __ARM_ARCH < 7 || __ARM_ARCH_PROFILE == 'M'
#error not ARMv7-A or later
#endif
int main(void) { return 0; }" ARQ_DOS_THUMB2)
	# Thumb-2's smaller machine code improves i-cache locality and cuts the binary's size
	if(ARQ_DOS_THUMB2)
		add_compile_options(-mthumb)
		add_link_options(-mthumb)
	endif()
endif()

# Arqulators, from the arqulators submodule (git submodule update --init): libretro.h and the libretro
# core's files, and the app.
if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/arqulators/CMakeLists.txt)
	message(FATAL_ERROR "arqDOS builds with the arqulators submodule: git submodule update --init")
endif()
add_subdirectory(arqulators)

add_library(arq_dos STATIC src/pc/pc.c src/pc/board.c src/pc/cga.c src/pc/ega.c src/pc/font.c src/pc/speaker.c src/pc/sound.c
	src/pc/bios.c src/pc/video.c src/pc/dos.c src/pc/disk.c src/pc/shell.c src/pc/xms.c src/pc/mouse.c)
target_link_libraries(arq_dos PUBLIC arqulators-x86 arqulators-intelio arqulators-mc6845 arqulators-opl4)
target_include_directories(arq_dos PUBLIC src)
target_compile_options(arq_dos PRIVATE -O3 -falign-functions=64)
include(CheckIPOSupported)
check_ipo_supported(RESULT ipo)
if(ipo)
	set_property(TARGET arq_dos PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
endif()

# The libretro core, with Arqulators' libretro pieces
add_library(arq_dos_libretro SHARED libretro/libretro.c)
if(ANDROID)
	set_target_properties(arq_dos_libretro PROPERTIES OUTPUT_NAME arq_dos_libretro_android)
endif()
target_link_libraries(arq_dos_libretro arq_dos arqulators-libretro arqulators-zip ZLIB::ZLIB m)
set_target_properties(arq_dos_libretro PROPERTIES PREFIX "")
target_link_options(arq_dos_libretro PRIVATE -Wl,--version-script=${ARQULATORS_LINK_SCRIPT} -Wl,--no-undefined)

# arq_dos, the standalone app: Arqulators' (arqulators/app) with the core linked in, named by app.cmake
option(ARQ_DOS_APP "Build arq_dos, the standalone SDL2 app" OFF)
if(ARQ_DOS_APP)
	arqulators_app(arq_dos-app DESCRIPTOR ${CMAKE_CURRENT_SOURCE_DIR}/app.cmake
		SOURCES libretro/libretro.c app/hooks.c INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/libretro
		LIBS arq_dos arqulators-libretro arqulators-zip)
endif()

# Drives the libretro core like a frontend and checks save states replay exactly
add_executable(coretest tests/coretest.c)
target_include_directories(coretest PRIVATE arqulators/libretro)
target_link_libraries(coretest ZLIB::ZLIB dl)

# The tests that need no files
enable_testing()
add_executable(pctest tests/pctest.c)
target_link_libraries(pctest arq_dos)
add_test(NAME pc COMMAND pctest)
add_executable(dostest tests/dostest.c)
target_link_libraries(dostest arq_dos)
add_test(NAME dos COMMAND dostest)
add_test(NAME dos286 COMMAND dostest 286)
add_test(NAME dos386 COMMAND dostest 386)
add_executable(hightest tests/hightest.c)
target_link_libraries(hightest arq_dos)
add_test(NAME high COMMAND hightest)
add_test(NAME high386 COMMAND hightest 386)
add_executable(mousetest tests/mousetest.c)
target_link_libraries(mousetest arq_dos)
add_test(NAME mouse COMMAND mousetest)
add_test(NAME mouse286 COMMAND mousetest 286)
add_test(NAME mouse386 COMMAND mousetest 386)
add_executable(egatest tests/egatest.c)
target_link_libraries(egatest arq_dos)
add_test(NAME ega COMMAND egatest)
add_executable(vgatest tests/vgatest.c)
target_link_libraries(vgatest arq_dos)
add_test(NAME vga COMMAND vgatest)
add_executable(copytest tests/copytest.c)
target_link_libraries(copytest arq_dos)
add_test(NAME copy COMMAND copytest)
add_executable(soundtest tests/soundtest.c)
target_link_libraries(soundtest arq_dos m)
add_test(NAME sound COMMAND soundtest)
# The CPU against measured chips (SingleStepTests' files, given by hand)
add_executable(cputest tests/cputest.c)
target_link_libraries(cputest arqulators-x86 ZLIB::ZLIB)
add_executable(prottest tests/prottest.c)
target_link_libraries(prottest arqulators-x86)
add_test(NAME protection COMMAND prottest)
add_executable(prottest386 tests/prottest386.c)
target_link_libraries(prottest386 arqulators-x86)
add_test(NAME protection386 COMMAND prottest386)
add_executable(cputest286 tests/cputest286.c)
target_link_libraries(cputest286 arqulators-x86 ZLIB::ZLIB)
add_executable(cputest386 tests/cputest386.c)
target_link_libraries(cputest386 arqulators-x86 ZLIB::ZLIB)
