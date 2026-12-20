# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
# ==============================================================================
# PoseStudio Open Source Project
# File: cmake/MirrorShaders.cmake
# Description: Build-time helper run in script mode (cmake -P) by the PoseStudioShaders
#              target (cmake/Shaders.cmake). Makes TO hold exactly the compiled shaders
#              the build produces TODAY: every file of FILES is copied from FROM when it
#              differs, and whatever else TO holds is removed.
#
# Usage:  cmake -DFROM=<build>/shaders -DTO=<executable's folder>/shaders
#               "-DFILES=a.vert.spv|b.frag.spv|..." -P MirrorShaders.cmake
#
# Why a LIST and not "copy the folder" (cmake/MirrorDirectory.cmake's way, which this
# replaced for the shaders): <build>/shaders is never cleaned, so the .spv of a shader that
# was renamed or removed from SHADER_SOURCES stays there for ever — and a folder mirror
# carried it next to the executable for ever too. The list is the build's own statement of
# what exists, so a removed shader goes from both folders at the next build.
#
# FROM and TO are the SAME folder with a single-config generator (Ninja, Makefiles: the
# executable sits in <build>/ itself, beside <build>/shaders). Nothing is copied then, and
# only stale *.spv files are removed — the listed ones are the compile output itself.
# ==============================================================================

if(NOT DEFINED FROM OR NOT DEFINED TO OR NOT DEFINED FILES)
    message(FATAL_ERROR "MirrorShaders.cmake needs -DFROM=<folder>, -DTO=<folder> and -DFILES=<a|b|...>")
endif()
if(NOT IS_DIRECTORY "${FROM}")
    message(FATAL_ERROR "MirrorShaders.cmake: the source folder does not exist: ${FROM}")
endif()
string(REPLACE "|" ";" _shader_files "${FILES}")

# Compare the two folders as the file system resolves them: symbolic links followed, and
# without regard to letter case where the host's file system ignores it.
file(REAL_PATH "${FROM}" _mirror_source)
get_filename_component(_mirror_target "${TO}" ABSOLUTE)
if(EXISTS "${_mirror_target}")
    file(REAL_PATH "${_mirror_target}" _mirror_target)
endif()
if(CMAKE_HOST_WIN32 OR CMAKE_HOST_APPLE)
    string(TOLOWER "${_mirror_source}" _mirror_source_key)
    string(TOLOWER "${_mirror_target}" _mirror_target_key)
else()
    set(_mirror_source_key "${_mirror_source}")
    set(_mirror_target_key "${_mirror_target}")
endif()
set(_same_folder FALSE)
if(_mirror_source_key STREQUAL _mirror_target_key)
    set(_same_folder TRUE)
endif()

# 1. Copy what the build compiles (only what differs: a build that changed no shader touches
#    no file, so nothing downstream sees a new timestamp).
if(NOT _same_folder)
    file(MAKE_DIRECTORY "${_mirror_target}")
    foreach(_file IN LISTS _shader_files)
        if(NOT EXISTS "${_mirror_source}/${_file}")
            message(FATAL_ERROR "MirrorShaders.cmake: the build did not produce ${_mirror_source}/${_file}")
        endif()
        file(COPY_FILE "${_mirror_source}/${_file}" "${_mirror_target}/${_file}" ONLY_IF_DIFFERENT)
    endforeach()
endif()

# 2. Remove what is not on the list: everything else next to the executable (the folder is
#    the mirror's alone), and — in either folder — the .spv of a shader the build no longer has.
if(_same_folder)
    file(GLOB _present RELATIVE "${_mirror_source}" "${_mirror_source}/*.spv")
    set(_folders "${_mirror_source}")
else()
    file(GLOB _present RELATIVE "${_mirror_target}" "${_mirror_target}/*")
    set(_folders "${_mirror_target}")
    file(GLOB _stale_source RELATIVE "${_mirror_source}" "${_mirror_source}/*.spv")
    foreach(_entry IN LISTS _stale_source)
        if(NOT _entry IN_LIST _shader_files)
            file(REMOVE "${_mirror_source}/${_entry}")
            message(STATUS "Removed the stale compiled shader ${_mirror_source}/${_entry}")
        endif()
    endforeach()
endif()
foreach(_entry IN LISTS _present)
    if(NOT _entry IN_LIST _shader_files)
        file(REMOVE_RECURSE "${_folders}/${_entry}")
        message(STATUS "Removed ${_folders}/${_entry}: not a shader of this build")
    endif()
endforeach()
