cmake_minimum_required(VERSION 3.22)

project(
  BefacoMetaModulePlugin
  VERSION 0.1
  DESCRIPTION "Befaco Plugin for MetaModule"
  LANGUAGES C CXX ASM
)

# Path to the VCV Rack plugin submodule
set(BEFACO_DIR ${CMAKE_CURRENT_LIST_DIR}/../../Befaco)

add_library(BefacoLibrary STATIC)

file(GLOB BEFACO_MODULE_SOURCES CONFIGURE_DEPENDS
  ${BEFACO_DIR}/src/*.cpp
)

list(REMOVE_ITEM BEFACO_MODULE_SOURCES
  ${BEFACO_DIR}/src/plugin.cpp
  ${BEFACO_DIR}/src/Bypass.cpp
  ${BEFACO_DIR}/src/MidiThing.cpp
)

file(GLOB_RECURSE BEFACO_NOISE_PLETHORA_SOURCES CONFIGURE_DEPENDS
  ${BEFACO_DIR}/src/noise-plethora/*/*.cpp
)

file(GLOB BEFACO_RANDOM8_SOURCES CONFIGURE_DEPENDS
  ${BEFACO_DIR}/src/random8_core/*.cpp
)

file(GLOB BEFACO_OWLPROGRAM_SOURCES CONFIGURE_DEPENDS
  ${BEFACO_DIR}/libs/OwlProgram/LibSource/*.cpp
  ${BEFACO_DIR}/libs/OwlProgram/LibSource/*.c
  ${BEFACO_DIR}/libs/OwlProgram/Libraries/KissFFT/*.c
)

list(REMOVE_ITEM BEFACO_OWLPROGRAM_SOURCES
  ${BEFACO_DIR}/libs/OwlProgram/LibSource/ColourScreenPatch.cpp
  ${BEFACO_DIR}/libs/OwlProgram/LibSource/MonochromeScreenPatch.cpp
  ${BEFACO_DIR}/libs/OwlProgram/LibSource/PatchParameter.cpp
)

target_sources(
  BefacoLibrary
  PRIVATE ${BEFACO_MODULE_SOURCES}
          ${BEFACO_RANDOM8_SOURCES}
          ${BEFACO_NOISE_PLETHORA_SOURCES}
          ${BEFACO_OWLPROGRAM_SOURCES}
)

target_include_directories(
  BefacoLibrary
  PRIVATE ${BEFACO_DIR}/src
          ${BEFACO_DIR}/../../ # For Befaco SpringReverb to find IR.h file
          ${BEFACO_DIR}/libs/Iroi
          ${BEFACO_DIR}/libs/OwlProgram/LibSource
          ${BEFACO_DIR}/libs/OwlProgram/Source
          ${BEFACO_DIR}/libs/OwlProgram/Libraries/KissFFT
          ${BEFACO_DIR}/libs/OwlProgram/Libraries
          .
)

target_compile_options(
  BefacoLibrary PRIVATE -Wno-double-promotion $<$<COMPILE_LANGUAGE:CXX>:-Wno-deprecated-enum-float-conversion>
                        $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wno-asm-operand-widths>
                        -include ${CMAKE_CURRENT_LIST_DIR}/OwlProgramMetaModuleCompat.h
)

target_compile_definitions(BefacoLibrary PRIVATE METAMODULE VCV)

# fastpow.c type-puns int bits to float via a pointer cast, which trips
# -Wstrict-aliasing (and is UB under strict aliasing)
set_source_files_properties(${BEFACO_DIR}/libs/OwlProgram/LibSource/fastpow.c
                            PROPERTIES COMPILE_OPTIONS -fno-strict-aliasing)

# -Wabsolute-value: fabs() on integers (libs/Iroi/Clock.h, OwlProgram
# ShortArray.cpp). Only clang with libstdc++ warns; libc++ has integer overloads
set_source_files_properties(${BEFACO_DIR}/src/Iroi.cpp
                            PROPERTIES COMPILE_OPTIONS
                            "-Wno-unused-but-set-variable;$<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wno-absolute-value>")

set_source_files_properties(${BEFACO_DIR}/libs/OwlProgram/LibSource/ShortArray.cpp
                            PROPERTIES COMPILE_OPTIONS
                            "$<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wno-absolute-value>")

# -Wfree-nonheap-object: GCC 16 false positive on the vector<string> temporaries
# passed to configSwitch() in the AxBC constructor
set_source_files_properties(${BEFACO_DIR}/src/AxBC.cpp
                            PROPERTIES COMPILE_OPTIONS
                            "$<$<CXX_COMPILER_ID:GNU>:-Wno-free-nonheap-object>")

set_source_files_properties(${BEFACO_DIR}/src/random8_core/Random8Core.cpp
                            PROPERTIES COMPILE_OPTIONS
                            "$<$<CXX_COMPILER_ID:GNU>:-Wno-sign-compare>")

set_source_files_properties(${BEFACO_DIR}/src/Random8.cpp
                            PROPERTIES COMPILE_OPTIONS
                            "$<$<CXX_COMPILER_ID:GNU>:-Wno-sign-compare;-Wno-deprecated>")

# set_property(TARGET BefacoLibrary PROPERTY METAMODULE_DISABLE_IPO TRUE)
set_property(TARGET BefacoLibrary PROPERTY CXX_STANDARD 23)
