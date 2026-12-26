# Vita-Wind: the game's engine (source/) built for the PS Vita with VitaSDK, packed as a VPK.
#   cmake -S . -B build-vita && cmake --build build-vita -j    (VITASDK set; writes build-vita/vitawind.vpk)
# The game data is converted on a PC (tools/convert) and copied to ux0:data/vitawind/data: VITA.md
cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Please set VITASDK to your VitaSDK folder (export VITASDK=~/vitasdk)")
  endif()
endif()

project(vitawind C CXX)
# (VitaSDK's vita.cmake asks for an older CMake than CMake 4 still accepts)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
include("${VITASDK}/share/vita.cmake" REQUIRED)

set(VITA_APP_NAME "Vita-Wind")
set(VITA_TITLEID "VWND00001")
# The release's version (XX.YY, as the Vita shows it)
set(VITA_VERSION "01.00")
# The extended memory budget (ATTRIBUTE2=12): the game's heap and the GPU's pools need more than a game's usual share
set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# -O3 for the A9s (the 3DS build's choice). No -ffast-math: results stay those of the PC test build (tools/test/native)
set(ARCH_FLAGS "-march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=hard")
set(CMAKE_C_FLAGS_RELEASE "-O3 -g")
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -g")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} ${ARCH_FLAGS} -Wall -fno-math-errno -ffunction-sections -fdata-sections")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${ARCH_FLAGS} -Wall -fno-math-errno -ffunction-sections -fdata-sections -fno-rtti -fno-exceptions")
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,--gc-sections")

# Every source file under source/: the game, and the Vita's platform (source/platform/vita)
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS source/*.cpp source/*.c)

# The GPU's shaders: Cg sources built into the game as strings, compiled on the console (platform/vita/gxm.cpp)
file(GLOB VITA_SHADERS CONFIGURE_DEPENDS source/platform/vita/shaders/*.cg)
set(VITA_SHADER_HEADER ${CMAKE_BINARY_DIR}/generated/vita_shaders.hpp)
add_custom_command(OUTPUT ${VITA_SHADER_HEADER}
  COMMAND ${CMAKE_COMMAND} -DDIR=${CMAKE_SOURCE_DIR}/source/platform/vita/shaders -DOUT=${VITA_SHADER_HEADER}
    -P ${CMAKE_SOURCE_DIR}/vita/embed_shaders.cmake
  DEPENDS ${VITA_SHADERS} ${CMAKE_SOURCE_DIR}/vita/embed_shaders.cmake
  COMMENT "Embedding the Vita's shaders" VERBATIM)

add_executable(vitawind ${GAME_SOURCES} ${VITA_SHADER_HEADER})
# (legacy/: the 3DS graphics calls the renderer and UI still make, answered by source/platform/vita/legacygpu.cpp)
target_include_directories(vitawind PRIVATE source source/legacy ${CMAKE_BINARY_DIR}/generated)
# (the shader compiler: vitashark over the console's own libshacccg.suprx, loaded when a shader isn't compiled yet;
# its extension hooks through taiHEN)
# (--wrap=__sfp: the lock newlib leaves out; --wrap=fopen: a 64 KB buffer for files read; source/platform/vita/stdio.cpp)
target_link_options(vitawind PRIVATE -Wl,--wrap=__sfp -Wl,--wrap=fopen)
# (#36) the commit the build is made from, for the log's first line (source/version.hpp): -DVITAWIND_COMMIT=<sha>
if(VITAWIND_COMMIT)
  target_compile_definitions(vitawind PRIVATE VITAWIND_COMMIT="${VITAWIND_COMMIT}")
endif()
target_link_libraries(vitawind
  vitashark SceShaccCgExt SceShaccCg_stub taihen_stub SceKernelModulemgr_stub
  SceGxm_stub SceDisplay_stub SceCtrl_stub SceTouch_stub SceAudio_stub ScePower_stub SceRtc_stub
  SceCommonDialog_stub SceAppUtil_stub SceAvPlayer_stub SceSysmodule_stub SceMotion_stub
  z m pthread)

# Shaders compiled on a developer's console (ux0:data/vitawind/shaders, copied into vita/shaders): carried in the VPK, so
# players need no compiler of their own
file(GLOB VITA_GXP CONFIGURE_DEPENDS vita/shaders/*.gxp)
set(VITA_SHIPPED_SHADERS)
foreach(g ${VITA_GXP})
  get_filename_component(n "${g}" NAME)
  list(APPEND VITA_SHIPPED_SHADERS FILE "${g}" "shaders/${n}")
endforeach()

vita_create_self(eboot.bin vitawind)
vita_create_vpk(vitawind.vpk ${VITA_TITLEID} eboot.bin
  VERSION ${VITA_VERSION}
  NAME ${VITA_APP_NAME}
  FILE vita/sce_sys/icon0.png sce_sys/icon0.png
  FILE vita/sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/bg.png
  FILE vita/sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
  FILE vita/sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
  ${VITA_SHIPPED_SHADERS}
)
