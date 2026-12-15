# =============================================================================
# Shogo: Mobile Armor Division (2.2) - static recompilation host (32-bit, MSVC x86)
#
#   py -3 tools/rebase.py && py -3 tools/catalog.py && py -3 run_lift.py
#   build.cmd                # vcvarsall x86 + CMake + Ninja -> build/shogo.exe
#   build\shogo.exe --run -- +windowed 1
# =============================================================================
cmake_minimum_required(VERSION 3.20)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
project(shogo C)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "the host must be 32-bit: use build.cmd (vcvarsall x86)")
endif()
if(NOT MSVC)
  message(FATAL_ERROR "runtime/native32 is MSVC x86 inline assembly")
endif()
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

set(PCRECOMP "${CMAKE_SOURCE_DIR}/../pcrecomp" CACHE PATH "pcrecomp checkout")
include(${PCRECOMP}/cmake/pcrecomp_gen.cmake)

add_executable(shogo
  src/runtime/host.c
  src/runtime/census.c
  ${PCRECOMP}/runtime/native32/native32.c
  ${PCRECOMP}/runtime/recomp32/image_loader.c
  ${PCRECOMP}/runtime/recomp32/recomp_trace.c
)
include(${PCRECOMP}/cmake/pcrecomp_gpu3d.cmake)
pcrecomp_gpu3d(shogo)         # the 3D on Direct3D 11 (gpu3d/d3d6)
include(${PCRECOMP}/cmake/pcrecomp_present.cmake)
pcrecomp_present(shogo)       # the window: F10, F11, the ini, the pad
pcrecomp_gen_sources(shogo EXCLUDE ShogoSrv)   # /Od; ShogoSrv.exe belongs to shogosrv
target_include_directories(shogo PRIVATE
  src/runtime src/recomp/gen ${PCRECOMP}/runtime ${PCRECOMP}/runtime/native32 ${PCRECOMP}/runtime/recomp32)
target_compile_definitions(shogo PRIVATE RECOMP_RETADDR=0u _CRT_SECURE_NO_WARNINGS
                                     RECOMP_FLAT_MEMORY RECOMP_LOCAL_REGS)
# Linked high and not relocatable, so the guest's 0x00400000 and
# 0x10000000..0x1076B000 are free. /NXCOMPAT is load-bearing: a native call
# into guest code faults, and that fault is the callback trampoline.
target_link_options(shogo PRIVATE /BASE:0x60000000 /FIXED:NO /DYNAMICBASE:NO
                                 /NXCOMPAT /LARGEADDRESSAWARE /STACK:0x1000000
                                 /MANIFESTUAC:NO)
set_source_files_properties(src/runtime/host.c src/runtime/census.c PROPERTIES COMPILE_OPTIONS "/W3")
target_link_libraries(shogo PRIVATE user32 gdi32 kernel32 winmm dxguid dbghelp)

option(SHOGO_TRACE "record a ring buffer of lifted function entries" OFF)
if(SHOGO_TRACE)
  target_compile_definitions(shogo PRIVATE RECOMP_TRACE=1)
endif()

# =============================================================================
# shogosrv.exe: the dedicated TCP/IP server (ShogoSrv.exe lifted), headless.
# Same runtime, its own module set and dispatch: ShogoSrv.exe sits at
# 0x00400000 like Client.exe, so the two never share a binary.
#   py -3 run_lift.py ShogoSrv.exe server.dll CSHELL.DLL CRES.DLL OBJECT.LTO
#                    SRES.DLL --dispatch-suffix _server
# =============================================================================
# Only once the server module set is lifted: a fresh setup lifts the game alone.
if(EXISTS ${CMAKE_SOURCE_DIR}/src/recomp/gen/recomp_dispatch_server.c)
add_executable(shogosrv
  src/runtime/host.c
  src/runtime/census.c
  ${PCRECOMP}/runtime/native32/native32.c
  ${PCRECOMP}/runtime/recomp32/image_loader.c
  ${PCRECOMP}/runtime/recomp32/recomp_trace.c
  src/recomp/gen/recomp_dispatch_server.c
)
file(GLOB shogosrv_gen CONFIGURE_DEPENDS
  src/recomp/gen/ShogoSrv/*.c
  src/recomp/gen/server/*.c
  src/recomp/gen/CSHELL/*.c
  src/recomp/gen/CRES/*.c
  src/recomp/gen/OBJECT/*.c
  src/recomp/gen/SRES/*.c)
if(NOT shogosrv_gen)
  message(FATAL_ERROR "no server gen sources -- lift the server module set first")
endif()
target_sources(shogosrv PRIVATE ${shogosrv_gen})
set_source_files_properties(${shogosrv_gen} src/recomp/gen/recomp_dispatch_server.c
                            PROPERTIES COMPILE_OPTIONS "/w;/Od")
target_compile_definitions(shogosrv PRIVATE SHOGO_SERVER)
pcrecomp_gpu3d(shogosrv)      # linked for the host's DirectDraw shim; the server draws nothing
pcrecomp_present(shogosrv)
target_include_directories(shogosrv PRIVATE
  src/runtime src/recomp/gen ${PCRECOMP}/runtime ${PCRECOMP}/runtime/native32 ${PCRECOMP}/runtime/recomp32)
target_compile_definitions(shogosrv PRIVATE RECOMP_RETADDR=0u _CRT_SECURE_NO_WARNINGS
                                     RECOMP_FLAT_MEMORY RECOMP_LOCAL_REGS)
target_link_options(shogosrv PRIVATE /BASE:0x60000000 /FIXED:NO /DYNAMICBASE:NO
                                 /NXCOMPAT /LARGEADDRESSAWARE /STACK:0x1000000
                                 /MANIFESTUAC:NO)
set_source_files_properties(src/runtime/host.c src/runtime/census.c PROPERTIES COMPILE_OPTIONS "/W3")
target_link_libraries(shogosrv PRIVATE user32 gdi32 kernel32 winmm dxguid dbghelp)
else()
  message(STATUS "shogosrv: server modules not lifted yet (run_lift.py ShogoSrv.exe ... --dispatch-suffix _server); skipped")
endif()
