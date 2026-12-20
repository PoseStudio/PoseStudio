# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
# =============================================================================
# THE AI ENHANCE HELPER — a project of its own, built in a tree of its own
# =============================================================================
#
# PoseStudioEnhance (enhancehelper.cpp) is the helper process the application runs the AI Enhance
# pass in (src/render/enhance/localenhancebackend.h): the protocol's command loop
# (helperloop.cpp) over stable-diffusion.cpp, whose ggml is built with its Vulkan backend.
#
# This is NOT part of PoseStudio's own CMake project: PoseStudio's cmake/EnhanceEngine.cmake
# configures it as a project of its own (so stable-diffusion.cpp and ggml are compiled with
# their own settings, and none of theirs reach the application's targets), builds it in Release
# whatever the application's configuration, and mirrors what it makes next to the application
# as engines/enhance/. It is handed:
#
#   POSESTUDIO_SOURCE_DIR        PoseStudio's source folder (src/render/enhance/enhanceprotocol.h,
#                                resources/PoseStudio.manifest)
#   POSESTUDIO_SDCPP_DIR         stable-diffusion.cpp's source, its ggml submodule checked out
#   POSESTUDIO_NLOHMANN_INCLUDE  nlohmann/json's single_include folder (the application's copy)
#   POSESTUDIO_STB_DIR           stb's folder (the application's copy: stb_image.h, stb_image_write.h)
#   POSESTUDIO_STB_RESIZE_DIR    stb_image_resize's folder (the application's copy: stb_image_resize2.h,
#                                which left the stb repository for one of its own)
#
# What it makes lands in <build>/out: the helper, and nothing else (ggml is linked in).

cmake_minimum_required(VERSION 3.22)
project(PoseStudioEnhance LANGUAGES C CXX)

foreach(_input POSESTUDIO_SOURCE_DIR POSESTUDIO_SDCPP_DIR POSESTUDIO_NLOHMANN_INCLUDE POSESTUDIO_STB_DIR
               POSESTUDIO_STB_RESIZE_DIR)
    if(NOT ${_input} OR NOT EXISTS "${${_input}}")
        message(FATAL_ERROR "PoseStudioEnhance: ${_input} names no folder (\"${${_input}}\"). "
                            "This project is configured by PoseStudio's cmake/EnhanceEngine.cmake.")
    endif()
endforeach()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# stable-diffusion.cpp, as a library: the Vulkan backend (every card with a Vulkan driver — the
# backend Milestone 0 chose; docs/AI_ENHANCE_PLAN.md), no WebP / WebM, no OpenSSL (the network
# is the application's), ggml linked in statically, no OpenMP (ggml's own thread pool: no
# runtime DLL to ship), and no CPU tuning to the machine it is built on (GGML_NATIVE: a release
# is built on a server and run anywhere; the CPU's part of a run is small beside the card's).
set(SD_VULKAN ON CACHE BOOL "" FORCE)
set(SD_WEBP OFF CACHE BOOL "" FORCE)
set(SD_WEBM OFF CACHE BOOL "" FORCE)
set(SD_OPENSSL OFF CACHE BOOL "" FORCE)
set(SD_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SD_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(SD_BUILD_SHARED_GGML_LIB OFF CACHE BOOL "" FORCE)
set(GGML_OPENMP OFF CACHE BOOL "" FORCE)
set(GGML_NATIVE OFF CACHE BOOL "" FORCE)
add_subdirectory("${POSESTUDIO_SDCPP_DIR}" sdcpp EXCLUDE_FROM_ALL)

add_executable(PoseStudioEnhance
    enhancehelper.cpp
    helperloop.cpp
    helperloop.h
    modelfile.cpp
    modelfile.h
    "${POSESTUDIO_SOURCE_DIR}/src/render/enhance/enhanceprotocol.h"
)
if(WIN32)
    # The application's manifest: UTF-8 as the process's code page (model and render folders
    # have non-ASCII names, and the runtime opens files through the narrow functions).
    target_sources(PoseStudioEnhance PRIVATE "${POSESTUDIO_SOURCE_DIR}/resources/PoseStudio.manifest")
endif()
target_include_directories(PoseStudioEnhance PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${POSESTUDIO_SOURCE_DIR}/src/render/enhance"
)
# (BEFORE: stable-diffusion.cpp's target hands on a folder of its own with an older stb in it.)
target_include_directories(PoseStudioEnhance BEFORE PRIVATE
    "${POSESTUDIO_STB_DIR}"
    "${POSESTUDIO_STB_RESIZE_DIR}"
    "${POSESTUDIO_NLOHMANN_INCLUDE}"
)
target_link_libraries(PoseStudioEnhance PRIVATE stable-diffusion)

# PoseStudio's warning level for the helper's own sources (cmake/CompilerSettings.cmake).
if(MSVC)
    target_compile_options(PoseStudioEnhance PRIVATE /W4 /utf-8 /permissive-)
    target_compile_definitions(PoseStudioEnhance PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(PoseStudioEnhance PRIVATE -Wall -Wextra)
endif()

# One folder for what is made, whatever the generator and configuration.
set(_out "${CMAKE_BINARY_DIR}/out")
set_target_properties(PoseStudioEnhance PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${_out}")
foreach(_config Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER "${_config}" _upper)
    set_target_properties(PoseStudioEnhance PROPERTIES RUNTIME_OUTPUT_DIRECTORY_${_upper} "${_out}")
endforeach()
