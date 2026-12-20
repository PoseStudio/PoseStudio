# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
# ==============================================================================
# PoseStudio Open Source Project
# File: cmake/CompilerSettings.cmake
# Description: How the project's OWN code is compiled — its warning level, its language
#              conformance and source encoding — said once, in posestudio_own_code(), and
#              applied to every target that holds the project's own sources: the
#              application, the engine libraries posestudio_ik and posestudio_figureimport
#              (root CMakeLists.txt), and every test tool (posestudio_check_tool,
#              cmake/Tools.cmake). Included by the root CMakeLists.txt right after Qt is
#              found (the settings are read off Qt's platform target).
#
#              THIRD-PARTY CODE KEEPS ITS OWN LEVEL. It is someone else's to fix, and a
#              warning in it would only bury ours:
#                - a library built by its own CMake (LightUSD, the OpenXR loader) is not
#                  touched here at all;
#                - a library whose sources we compile as a target of our own (miniz, as
#                  posestudio_miniz) gets posestudio_platform_settings() alone;
#                - a library that is a header (GLM, VMA, nlohmann/json, stb, tinyexr, cgltf,
#                  tinyobjloader, and the headers of the ones above) is found through a
#                  SYSTEM include directory: the compiler reports nothing from a header it
#                  finds there, also where the header's code is compiled inside one of our
#                  translation units (stb_impl.cpp, vma_impl.cpp, ...);
#                - a third-party source file listed in one of our targets (ufbx.c) is named
#                  with posestudio_third_party_sources().
#
#              THE RULE THAT FOLLOWS: the project's own code builds WITHOUT A WARNING. A
#              warning is fixed where it is — read first: a shadowed name can hide a real
#              mistake — never silenced by lowering the level here. There is deliberately
#              no warnings-as-errors: a new compiler version must not stop a contributor's
#              build over a diagnostic nobody had seen.
# ==============================================================================

# posestudio_platform_settings(<target>): the target is compiled the way everything that links
# Qt is, whether or not it links Qt itself.
#
# Qt's platform target (Qt6::Platform) dictates, for whatever links it: on MSVC the conforming
# mode (-permissive-), the real __cplusplus and UTF-8 SOURCE FILES (-utf-8), plus its platform
# definitions (UNICODE among them). A target of ours that links no Qt — the engine libraries, most
# test tools — holds sources that are the application's all the same, and must mean to the
# compiler exactly what they mean there: so it takes the same settings, read off Qt's target
# rather than typed here (they follow whichever Qt version is in use).
#
# The encoding is not a nicety. Every source file of this tree is UTF-8, with a dash, an arrow or
# a degree sign in most comments. Without -utf-8 MSVC reads a file in the system's code page: on
# a Western one that is harmless, on a double-byte one (code pages 932, 936, 949, 950) the bytes
# of such a character can swallow the line break after a `//` comment, and the next source line
# is silently part of the comment. Until 2026-12-01 the test tools that link no Qt were compiled
# so: on such a machine they would not have compiled, or would have compiled something other
# than the application.
#
# (For a target that does link Qt this repeats what the link brings; CMake drops the repetition.)
function(posestudio_platform_settings target)
    target_compile_definitions(${target} PRIVATE $<TARGET_PROPERTY:Qt6::Platform,INTERFACE_COMPILE_DEFINITIONS>)
    target_compile_options(${target} PRIVATE $<TARGET_PROPERTY:Qt6::Platform,INTERFACE_COMPILE_OPTIONS>)
endfunction()

# posestudio_own_code(<target>): THE compiler settings of a target that holds the project's own
# sources. Call it once per such target (anywhere after the target exists).
#
#   - posestudio_platform_settings(), above.
#   - THE WARNING LEVEL: /W4 under MSVC (and clang-cl), -Wall -Wextra under GCC and Clang — for
#     the target's C++ sources. All of the project's own code is C++; a C source in one of its
#     targets is a third-party library compiled in (see posestudio_third_party_sources).
#   - _CRT_SECURE_NO_WARNINGS under MSVC: its C4996 "this function may be unsafe" for getenv and
#     the C stdio functions. The environment levers (POSESTUDIO_*, IK_*) are read with getenv all
#     over the tree, by convention; the alternative MSVC offers (_dupenv_s) is not portable.
#   - /MP under MSVC: the target's files are compiled in parallel (the Visual Studio generators
#     otherwise compile one file at a time within a project; harmless under Ninja).
#   - Every include directory of the target that lies OUTSIDE the project's own source folders
#     becomes a SYSTEM include directory (see _posestudio_system_includes).
function(posestudio_own_code target)
    posestudio_platform_settings(${target})
    if(MSVC)
        target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/W4>" /MP)
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra>")
    endif()
    # Deferred to the end of the configuration, when the target's include directories are all
    # known: this function may then be called before or after they are set. (Through EVAL CODE: a
    # deferred call's arguments are expanded when it RUNS, and ${target} is this function's
    # variable — the name is written into the call now.)
    cmake_language(EVAL CODE "cmake_language(DEFER CALL _posestudio_system_includes [[${target}]])")
endfunction()

# posestudio_third_party_sources(<files...>): these source files, listed in one of our own
# targets, are a third-party library's (ufbx.c) and keep the compiler's default warning level.
#
# Under most generators there is nothing to do: the level posestudio_own_code() sets is for C++
# sources, and these are C. The Visual Studio generators cannot tell a target's C sources from
# its C++ ones (a project has one set of flags), so there the level is said per file.
function(posestudio_third_party_sources)
    if(MSVC AND CMAKE_GENERATOR MATCHES "Visual Studio")
        set_source_files_properties(${ARGN} PROPERTIES COMPILE_OPTIONS "/W1")
    endif()
endfunction()

# _posestudio_system_includes(<target>): marks as SYSTEM every include directory in the target's
# own list that is not one of the project's source folders (src/, tools/, engines/, cmake/) —
# that is, every third-party library's. (Run by posestudio_own_code(), deferred.)
#
# A system include directory is searched after the ordinary ones, and the compiler reports no
# warning from a header found in it (-isystem; MSVC's /external:I with /external:W0, which CMake
# uses from 3.24 on under the Visual Studio generators — an older CMake ignores the mark, and
# the build is as it was). Qt's and the Vulkan SDK's include directories are system ones already:
# CMake treats an imported target's so. The directories a target gets THROUGH A LIBRARY it links
# (GLM's through posestudio_glm, nlohmann/json's through posestudio_figureimport) are not in its
# own list: those are marked where the library declares them (root CMakeLists.txt).
function(_posestudio_system_includes target)
    get_target_property(_directories ${target} INCLUDE_DIRECTORIES)
    if(NOT _directories)
        return()
    endif()
    set(_third_party "")
    foreach(_directory IN LISTS _directories)
        if(_directory MATCHES "\\$<")
            continue() # (a generator expression: whoever wrote it says what it is)
        endif()
        get_filename_component(_absolute "${_directory}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
        set(_own FALSE)
        foreach(_folder src tools engines cmake)
            set(_root "${CMAKE_SOURCE_DIR}/${_folder}")
            cmake_path(IS_PREFIX _root "${_absolute}" NORMALIZE _under)
            if(_under)
                set(_own TRUE)
            endif()
        endforeach()
        if(NOT _own)
            list(APPEND _third_party "${_absolute}")
        endif()
    endforeach()
    if(_third_party)
        target_include_directories(${target} SYSTEM PRIVATE ${_third_party})
    endif()
endfunction()
