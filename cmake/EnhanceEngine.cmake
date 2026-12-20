# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
# =============================================================================
# THE AI ENHANCE ENGINE — an OPT-IN part of the build (-DPOSESTUDIO_WITH_AI_ENHANCE=ON)
# =============================================================================
#
# The AI Enhance pass of a render (docs/AI_ENHANCE_PLAN.md) runs in a HELPER PROCESS,
# PoseStudioEnhance, built from engines/enhance/ over stable-diffusion.cpp (MIT) and its ggml
# (MIT) with ggml's Vulkan backend, and found at run time in <app folder>/engines/enhance
# (src/render/enhance/localenhancebackend.h). Nothing of it is linked into PoseStudio. An
# application built without it is whole: an enhance job says "This copy of PoseStudio has no AI
# Enhance engine", and nothing else changes — which is why the option is OFF by default and a
# fresh clone still needs only Qt + the Vulkan SDK. (The protocol is tested in EVERY build, with
# the stand-in helper of tools/enhance: cmake/Tools.cmake.)
#
# With the option ON, configuring fetches, into the FetchContent folder (build/_deps):
#   sdcpp-src     stable-diffusion.cpp at the pinned commit, with its ggml submodule (the other
#                 submodules — WebP, WebM, CUTLASS, the server's web page — are not fetched).
#                 Pinned to a COMMIT: its README says its API changes often, and the helper is
#                 written against this one's (include/stable-diffusion.h).
# ... configures engines/enhance as a project of its own into enhance-build (stable-diffusion.cpp
# and ggml compiled with their own settings; the Vulkan SDK the application was configured with
# handed on), and adds the target PoseStudioEnhanceEngine, which builds the helper (in Release
# whatever the application's configuration) and mirrors it next to the application as
# engines/enhance/. A first build compiles ggml's Vulkan shaders: several minutes.

option(POSESTUDIO_WITH_AI_ENHANCE
       "Build the AI Enhance helper (fetches stable-diffusion.cpp + ggml, ~140 MB; builds ggml's Vulkan backend)" OFF)
if(NOT POSESTUDIO_WITH_AI_ENHANCE)
    return()
endif()

# THE PIN FOLLOWS THIS FILE in a build folder configured before it moved: a cached commit that
# was an earlier pin is dropped, so the new one is used (a commit set by hand stays). Add the
# pin being replaced to the list when it moves.
set(_enhance_earlier_pins
    9e2415c1b05ae79ca0edea86c9c443e50426aaa8)
if(POSESTUDIO_ENHANCE_SDCPP_COMMIT IN_LIST _enhance_earlier_pins)
    unset(POSESTUDIO_ENHANCE_SDCPP_COMMIT CACHE)
endif()
set(POSESTUDIO_ENHANCE_SDCPP_COMMIT "bb5af6a8ae0eb55b76586a1b0874e11dfdd701b3"
    CACHE STRING "The stable-diffusion.cpp commit the AI Enhance helper is built from (2026-12-14; ggml 5db9ef6)")
set(POSESTUDIO_ENHANCE_SDCPP_REPOSITORY "https://github.com/leejet/stable-diffusion.cpp.git"
    CACHE STRING "Where stable-diffusion.cpp is fetched from")

find_package(Git REQUIRED)

if(FETCHCONTENT_BASE_DIR)
    set(_enhance_deps "${FETCHCONTENT_BASE_DIR}")
else()
    set(_enhance_deps "${CMAKE_BINARY_DIR}/_deps")
endif()
set(_enhance_src "${_enhance_deps}/sdcpp-src")
set(_enhance_build "${_enhance_deps}/enhance-build")
set(_enhance_stamp_name ".posestudio-fetched")

# Runs a command, or stops the configuration saying what was being done.
function(_enhance_run what)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE _result)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "AI Enhance engine: ${what} failed (${_result}).\n"
                            "Configure with -DPOSESTUDIO_WITH_AI_ENHANCE=OFF to build without it.")
    endif()
endfunction()

# --- 1. stable-diffusion.cpp at the pinned commit, with ggml ---------------------------------
# What is there counts only on its stamp — a file written LAST, naming the commit — as with the
# Cycles engine (cmake/CyclesEngine.cmake): a fetch that stopped half way, or a tree of another
# commit, is never built from. The tree is put together under another name and renamed when it
# is whole, so the folder is either complete or not there; another commit's tree stops the
# configuration, naming the folder to delete.
set(_enhance_have "")
if(EXISTS "${_enhance_src}/${_enhance_stamp_name}")
    file(READ "${_enhance_src}/${_enhance_stamp_name}" _enhance_have)
    string(STRIP "${_enhance_have}" _enhance_have)
endif()
if(EXISTS "${_enhance_src}" AND NOT _enhance_have STREQUAL POSESTUDIO_ENHANCE_SDCPP_COMMIT)
    if(_enhance_have STREQUAL "")
        set(_enhance_what "an incomplete fetch")
    else()
        set(_enhance_what "commit ${_enhance_have}")
    endif()
    message(FATAL_ERROR "AI Enhance engine: ${_enhance_src} holds ${_enhance_what}, and ${POSESTUDIO_ENHANCE_SDCPP_COMMIT} is asked for.\n"
                        "Delete that folder and configure again (it is fetched anew).")
endif()
if(NOT EXISTS "${_enhance_src}")
    message(STATUS "AI Enhance engine: fetching stable-diffusion.cpp ${POSESTUDIO_ENHANCE_SDCPP_COMMIT} with ggml ...")
    set(_partial "${_enhance_src}.partial")
    file(REMOVE_RECURSE "${_partial}")
    file(MAKE_DIRECTORY "${_partial}")
    _enhance_run("preparing the checkout" ${GIT_EXECUTABLE} -C "${_partial}" init -q)
    _enhance_run("preparing the checkout" ${GIT_EXECUTABLE} -C "${_partial}" remote add origin "${POSESTUDIO_ENHANCE_SDCPP_REPOSITORY}")
    # (A commit, fetched alone: GitHub serves one by its hash.)
    _enhance_run("fetching stable-diffusion.cpp" ${GIT_EXECUTABLE} -C "${_partial}" fetch -q --depth 1 origin ${POSESTUDIO_ENHANCE_SDCPP_COMMIT})
    _enhance_run("checking out stable-diffusion.cpp" ${GIT_EXECUTABLE} -C "${_partial}" checkout -q FETCH_HEAD)
    execute_process(COMMAND ${GIT_EXECUTABLE} -C "${_partial}" submodule update --init --depth 1 ggml RESULT_VARIABLE _shallow)
    if(NOT _shallow EQUAL 0)
        # (Not every server serves a submodule's commit to a shallow fetch: the whole history then.)
        _enhance_run("fetching ggml" ${GIT_EXECUTABLE} -C "${_partial}" submodule update --init ggml)
    endif()
    if(NOT EXISTS "${_partial}/ggml/CMakeLists.txt" OR NOT EXISTS "${_partial}/include/stable-diffusion.h")
        message(FATAL_ERROR "AI Enhance engine: the checkout of ${POSESTUDIO_ENHANCE_SDCPP_COMMIT} has no ggml/CMakeLists.txt or include/stable-diffusion.h.")
    endif()
    file(WRITE "${_partial}/${_enhance_stamp_name}" "${POSESTUDIO_ENHANCE_SDCPP_COMMIT}\n")
    file(RENAME "${_partial}" "${_enhance_src}")
endif()

# --- 2. Configure the helper's project (again whenever what it is configured with changes) -------
set(_enhance_cache "# Written by PoseStudio's cmake/EnhanceEngine.cmake (stable-diffusion.cpp ${POSESTUDIO_ENHANCE_SDCPP_COMMIT}, ${CMAKE_GENERATOR}).\n")
macro(_enhance_option name value)
    string(APPEND _enhance_cache "set(${name} \"${value}\" CACHE STRING \"\" FORCE)\n")
endmacro()
_enhance_option(POSESTUDIO_SOURCE_DIR "${CMAKE_SOURCE_DIR}")
_enhance_option(POSESTUDIO_SDCPP_DIR "${_enhance_src}")
_enhance_option(POSESTUDIO_NLOHMANN_INCLUDE "${nlohmann_json_SOURCE_DIR}/single_include")
_enhance_option(POSESTUDIO_STB_DIR "${stb_SOURCE_DIR}")
_enhance_option(POSESTUDIO_STB_RESIZE_DIR "${stb_image_resize_SOURCE_DIR}")
# The Vulkan SDK the application found (ggml's Vulkan backend needs its headers, its loader and
# glslc for the shaders).
foreach(_vulkan Vulkan_INCLUDE_DIR Vulkan_LIBRARY Vulkan_GLSLC_EXECUTABLE)
    if(${_vulkan})
        _enhance_option(${_vulkan} "${${_vulkan}}")
    endif()
endforeach()
get_property(_enhance_multi GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT _enhance_multi)
    _enhance_option(CMAKE_BUILD_TYPE Release)
endif()
set(_enhance_generator -G "${CMAKE_GENERATOR}")
if(CMAKE_GENERATOR_PLATFORM)
    list(APPEND _enhance_generator -A "${CMAKE_GENERATOR_PLATFORM}")
endif()
if(CMAKE_GENERATOR_TOOLSET)
    list(APPEND _enhance_generator -T "${CMAKE_GENERATOR_TOOLSET}")
endif()
set(_enhance_options_file "${_enhance_deps}/enhance-options.cmake")
set(_enhance_configured "")
if(EXISTS "${_enhance_options_file}" AND EXISTS "${_enhance_build}/CMakeCache.txt")
    file(READ "${_enhance_options_file}" _enhance_configured)
endif()
if(NOT _enhance_configured STREQUAL _enhance_cache)
    message(STATUS "AI Enhance engine: configuring the helper ...")
    file(REMOVE "${_enhance_options_file}")
    # A changed configuration is configured AFRESH: the helper's own cache also keeps what ggml's
    # own searches found (the Vulkan SDK's SPIRV-Headers and glslangValidator), which the options
    # above do not force — kept, a Vulkan SDK installed in another folder left them on the old one.
    # The build's objects stay; only the cache goes.
    file(REMOVE "${_enhance_build}/CMakeCache.txt")
    file(WRITE "${_enhance_deps}/enhance-options.new.cmake" "${_enhance_cache}")
    execute_process(
        COMMAND ${CMAKE_COMMAND} -S "${CMAKE_SOURCE_DIR}/engines/enhance" -B "${_enhance_build}" ${_enhance_generator}
                -C "${_enhance_deps}/enhance-options.new.cmake"
        RESULT_VARIABLE _result OUTPUT_FILE "${_enhance_deps}/enhance-configure.log" ERROR_FILE "${_enhance_deps}/enhance-configure.log")
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "AI Enhance engine: configuring the helper failed — see ${_enhance_deps}/enhance-configure.log.\n"
                            "Configure with -DPOSESTUDIO_WITH_AI_ENHANCE=OFF to build without it.")
    endif()
    # (Kept under its final name only once the configuration took it: a failed one is tried again.)
    file(RENAME "${_enhance_deps}/enhance-options.new.cmake" "${_enhance_options_file}")
endif()

# --- 3. Build it with the application, and mirror it beside the application ------------------------
file(GLOB _enhance_sources LIST_DIRECTORIES false CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/engines/enhance/*")
# The model descriptions (manifests, the families' settings) are data, mirrored beside the helper
# as engines/enhance/models: a description changed is mirrored again without rebuilding anything.
file(GLOB _enhance_models CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/engines/enhance/models/*.json")
set(_enhance_built "${CMAKE_BINARY_DIR}/enhance-engine/built.stamp")
add_custom_command(
    OUTPUT "${_enhance_built}"
    COMMAND ${CMAKE_COMMAND} --build "${_enhance_build}" --config Release --target PoseStudioEnhance
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/enhance-engine"
    COMMAND ${CMAKE_COMMAND} -E touch "${_enhance_built}"
    DEPENDS ${_enhance_sources} "${CMAKE_SOURCE_DIR}/src/render/enhance/enhanceprotocol.h" "${_enhance_options_file}"
    COMMENT "Building the AI Enhance helper (Release)"
    VERBATIM)
# A true mirror (remove, then copy), per configuration of the application.
set(_enhance_mirrored "${CMAKE_BINARY_DIR}/enhance-engine/mirrored-$<CONFIG>.stamp")
add_custom_command(
    OUTPUT "${_enhance_mirrored}"
    COMMAND ${CMAKE_COMMAND} -E rm -rf "$<TARGET_FILE_DIR:PoseStudio>/engines/enhance"
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:PoseStudio>/engines"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${_enhance_build}/out" "$<TARGET_FILE_DIR:PoseStudio>/engines/enhance"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/engines/enhance/models" "$<TARGET_FILE_DIR:PoseStudio>/engines/enhance/models"
    COMMAND ${CMAKE_COMMAND} -E touch "${_enhance_mirrored}"
    DEPENDS "${_enhance_built}" ${_enhance_models}
    COMMENT "Mirroring the AI Enhance helper next to the application"
    VERBATIM)
add_custom_target(PoseStudioEnhanceEngine ALL DEPENDS "${_enhance_built}" "${_enhance_mirrored}")

set(POSESTUDIO_ENHANCE_ENGINE_DIR "${_enhance_build}/out")
message(STATUS "AI Enhance engine: stable-diffusion.cpp ${POSESTUDIO_ENHANCE_SDCPP_COMMIT} (Vulkan) -> <app folder>/engines/enhance")
