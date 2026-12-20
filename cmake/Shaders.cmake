# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
# ==============================================================================
# PoseStudio Open Source Project
# File: cmake/Shaders.cmake
# Description: Shader compilation (GLSL -> SPIR-V), the mirror of the compiled shaders
#              next to the executable (cmake/MirrorShaders.cmake), and a configure-time
#              check that the list here and the engine's own (kShaderNames) agree.
#              Included by the root CMakeLists.txt after the PoseStudio target, which it
#              attaches to; glslc comes from the Vulkan SDK (Vulkan_GLSLC_EXECUTABLE,
#              cmake/Dependencies.cmake).
#
# TO ADD A SHADER: drop the .vert / .frag into src/viewport/shaders, add its name to
# SHADER_SOURCES below AND to kShaderNames (src/viewport/rendering/shaderlibrary.h) — the
# configure stops with a message naming the difference if only one of the two has it.
# TO ADD AN INCLUDE FILE (shaders/include/*.glsl): add it to SHADER_INCLUDES, or an edit of
# it will not recompile the shaders that use it. It needs no entry anywhere else.
# ==============================================================================

# Vulkan consumes SPIR-V, not GLSL, so every shader is compiled by glslc at build time.
# The compiled .spv files are written to the build tree, then mirrored next to the
# executable, where the renderer's shader library loads them at
# runtime by name (the viewport hands it <applicationDirPath>/shaders). Add new shaders to this
# list and they're picked up automatically; editing a .vert/.frag re-triggers just that compile
# via the DEPENDS.
#
# Shared GLSL lives in shaders/include/*.glsl and is pulled in with #include (glslc's
# GL_GOOGLE_include_directive, searched via -I). Every shader depends on every include file —
# a coarse but robust rule (no DEPFILE needed) that guarantees an include edit recompiles
# the shaders that use it. Add a new include file to SHADER_INCLUDES.
set(SHADER_SOURCE_DIR "${CMAKE_SOURCE_DIR}/src/viewport/shaders")
set(SHADER_INCLUDE_DIR "${SHADER_SOURCE_DIR}/include")
set(SHADER_BINARY_DIR "${CMAKE_BINARY_DIR}/shaders")
file(MAKE_DIRECTORY "${SHADER_BINARY_DIR}")

set(SHADER_INCLUDES
    "${SHADER_INCLUDE_DIR}/material.glsl"
    "${SHADER_INCLUDE_DIR}/camera_ubo.glsl"   # the set-0 camera/lighting UBO + rotateY
    "${SHADER_INCLUDE_DIR}/skinning.glsl"     # joint buffer + dual-quaternion skinning blend
    "${SHADER_INCLUDE_DIR}/correctives.glsl"  # pose-corrective buffers + per-vertex blend
    "${SHADER_INCLUDE_DIR}/color.glsl"        # the ACES tonemap
    "${SHADER_INCLUDE_DIR}/fullscreen.glsl"   # the fullscreen triangle
    "${SHADER_INCLUDE_DIR}/ground_shadow.glsl" # the floor's PCSS shadow (the grid's, the image backdrop's)
    # mesh.frag's helpers, by concern (each file's own comment says what it needs of its includer):
    "${SHADER_INCLUDE_DIR}/tangent_frame.glsl" # the detail maps' tangent frame + the bump slope
    "${SHADER_INCLUDE_DIR}/ibl.glsl"           # the environment's diffuse irradiance (SH)
    "${SHADER_INCLUDE_DIR}/brdf.glsl"          # GGX / Smith / Schlick, the anisotropic lobe
    "${SHADER_INCLUDE_DIR}/sheen.glsl"         # the Charlie sheen lobe
    "${SHADER_INCLUDE_DIR}/thin_film.glsl"     # thin-film interference
    "${SHADER_INCLUDE_DIR}/key_shadow.glsl"    # the key light's shadow-map lookup
    "${SHADER_INCLUDE_DIR}/lights.glsl"        # the scene's light objects, the wrapped Lambert
    "${SHADER_INCLUDE_DIR}/stylized.glsl"      # the matcap's material sphere
    "${SHADER_INCLUDE_DIR}/toon.glsl"          # the cartoon renderer's surface (mode 5)
    "${SHADER_INCLUDE_DIR}/toon_record.glsl"   # the cartoon record: written by toon.glsl, read by the toon*.frag passes
)

# The shader list mirrors kShaderNames in src/viewport/rendering/shaderlibrary.h (the names the
# engine preloads at startup): the check at the end of this file holds the two in step.
set(SHADER_SOURCES
    grid.vert
    grid.frag
    mesh.vert
    mesh.frag
    skeleton.vert
    skeleton.frag
    shadow.vert
    shadow.frag
    shadowcutout.vert
    shadowcutout.frag
    background.vert
    background.frag
    fullscreen.vert
    bloombright.frag
    bloomblur.frag
    composite.frag
    sssblur.frag
    outlinemask.frag
    outlinecutout.frag
    depthresolve.frag
    photoresolve.frag
    splat.vert
    splat.frag
    splatmask.frag
    traced.frag
    depthcutout.frag
    toonedge.frag
    toonline.frag
    toonfeature.frag
    toonthin.frag
    backdropimage.vert
    backdropimage.frag
)

# THE COMPILER IS A DEPENDENCY: a stamp naming glslc — its path and its file's date — is written
# again only when either changes, and every shader depends on it, so a build folder moved to
# another Vulkan SDK compiles its shaders again. (A rule's command changing did not make MSBuild
# run it again, and a freshly installed glslc's file can be older than the shaders it replaces:
# moved from SDK 1.4.350.0 to 1.4.363.1 on 2026-12-15, a build folder kept the old compiler's
# SPIR-V.)
file(TIMESTAMP "${Vulkan_GLSLC_EXECUTABLE}" _glslc_date UTC)
set(SHADER_COMPILER_STAMP "${CMAKE_BINARY_DIR}/shader-compiler.txt")
file(CONFIGURE OUTPUT "${SHADER_COMPILER_STAMP}" CONTENT "${Vulkan_GLSLC_EXECUTABLE} ${_glslc_date}\n")

set(COMPILED_SPV_FILES "")
foreach(shader ${SHADER_SOURCES})
    set(spv "${SHADER_BINARY_DIR}/${shader}.spv")
    add_custom_command(
        OUTPUT "${spv}"
        COMMAND ${Vulkan_GLSLC_EXECUTABLE} -I "${SHADER_INCLUDE_DIR}" "${SHADER_SOURCE_DIR}/${shader}" -o "${spv}"
        DEPENDS "${SHADER_SOURCE_DIR}/${shader}" ${SHADER_INCLUDES} "${SHADER_COMPILER_STAMP}"
        COMMENT "Compiling shader ${shader} -> ${shader}.spv"
        VERBATIM
    )
    list(APPEND COMPILED_SPV_FILES "${spv}")
endforeach()

# VARIANTS: one source compiled a second time under a definition, to a name of its own (which
# kShaderNames lists like any other). meshcutout.frag is mesh.frag with MESH_CUTOUT — the lit
# shader for a masked card drawn as a solid surface cut along its mask (the cartoon renderer's
# hair, lashes and brows): the `discard` and the sample mask it needs stay out of the shader
# every other mesh draw uses. toonedgems.frag is toonedge.frag with TOON_EDGE_MS — the cartoon
# renderer's line finder reading the scene's depth SAMPLE BY SAMPLE (a sampler2DMS, which a
# single-sample device cannot bind: there the plain shader runs).
set(SHADER_VARIANTS
    "meshcutout.frag|mesh.frag|MESH_CUTOUT"
    "toonedgems.frag|toonedge.frag|TOON_EDGE_MS"
    "backdroptraced.frag|backdropimage.frag|BACKDROP_OVER_TRACED"
)
foreach(variant ${SHADER_VARIANTS})
    string(REPLACE "|" ";" parts "${variant}")
    list(GET parts 0 variant_name)
    list(GET parts 1 variant_source)
    list(GET parts 2 variant_define)
    set(spv "${SHADER_BINARY_DIR}/${variant_name}.spv")
    add_custom_command(
        OUTPUT "${spv}"
        COMMAND ${Vulkan_GLSLC_EXECUTABLE} -I "${SHADER_INCLUDE_DIR}" "-D${variant_define}=1"
                "${SHADER_SOURCE_DIR}/${variant_source}" -o "${spv}"
        DEPENDS "${SHADER_SOURCE_DIR}/${variant_source}" ${SHADER_INCLUDES} "${SHADER_COMPILER_STAMP}"
        COMMENT "Compiling shader ${variant_source} (${variant_define}) -> ${variant_name}.spv"
        VERBATIM
    )
    list(APPEND COMPILED_SPV_FILES "${spv}")
endforeach()

# THE SHADER TARGET compiles what is out of date and then MIRRORS the compiled shaders next to
# the executable, where the application loads them (<applicationDirPath>/shaders) — as the
# target's OWN command, so the mirror runs whenever the shaders are built. (It was a POST_BUILD
# step of the executable until 2026-12-01: under a generator that makes a post-build command
# part of the LINK rule — Ninja — or wherever the executable's project is judged up to date, a
# shader-only edit was recompiled into <build>/shaders and never reached the folder the
# application reads: it went on drawing with the old shader.) The mirror is LIST-DRIVEN
# (cmake/MirrorShaders.cmake): exactly the files compiled today are copied, when they differ,
# and whatever else lies in the destination — the .spv of a shader since renamed or removed —
# is taken away; it copies nothing when the executable's folder already is the build tree's
# (a single-config generator).
# $<TARGET_FILE_DIR:PoseStudio> adds no dependency of the shaders on the executable (policy
# CMP0112, NEW under this project's minimum CMake), so there is no cycle with the
# add_dependencies below.
set(_shader_file_names "")
foreach(spv ${COMPILED_SPV_FILES})
    get_filename_component(_spv_name "${spv}" NAME)
    list(APPEND _shader_file_names "${_spv_name}")
endforeach()
list(JOIN _shader_file_names "|" _shader_file_list)
add_custom_target(PoseStudioShaders
    DEPENDS ${COMPILED_SPV_FILES}
    COMMAND ${CMAKE_COMMAND}
            "-DFROM=${SHADER_BINARY_DIR}"
            "-DTO=$<TARGET_FILE_DIR:PoseStudio>/shaders"
            "-DFILES=${_shader_file_list}"
            -P "${CMAKE_CURRENT_LIST_DIR}/MirrorShaders.cmake"
    COMMENT "Compiling the shaders and mirroring them next to the executable"
    VERBATIM
)
add_dependencies(PoseStudio PoseStudioShaders)

# THE TWO SHADER LISTS MUST AGREE: SHADER_SOURCES + SHADER_VARIANTS here say what the build
# compiles, kShaderNames (rendering/shaderlibrary.h) what the engine loads at startup. A name
# in the header alone fails at startup (the file was never compiled); one here alone is
# compiled and never preloaded, so a typo in it shows only when its pipeline is first built.
# Checked at configure time, where the message can name the difference.
set(_shader_library_header "${CMAKE_SOURCE_DIR}/src/viewport/rendering/shaderlibrary.h")
file(READ "${_shader_library_header}" _shader_library_text)
string(REGEX MATCH "kShaderNames\\[\\][ \t]*=[ \t]*{[^}]*}" _shader_names_block "${_shader_library_text}")
if(NOT _shader_names_block)
    message(FATAL_ERROR
        "cmake/Shaders.cmake: could not find `kShaderNames[] = { ... }` in ${_shader_library_header}. "
        "The configure checks that list against SHADER_SOURCES / SHADER_VARIANTS: if the list "
        "has moved or changed its form, update the check at the end of cmake/Shaders.cmake.")
endif()
string(REGEX MATCHALL "\"[A-Za-z0-9_]+\\.(vert|frag)\"" _shader_names_quoted "${_shader_names_block}")
set(_header_shader_names "")
foreach(_quoted ${_shader_names_quoted})
    string(REPLACE "\"" "" _name "${_quoted}")
    list(APPEND _header_shader_names "${_name}")
endforeach()
set(_cmake_shader_names ${SHADER_SOURCES})
foreach(variant ${SHADER_VARIANTS})
    string(REPLACE "|" ";" parts "${variant}")
    list(GET parts 0 variant_name)
    list(APPEND _cmake_shader_names "${variant_name}")
endforeach()
set(_only_in_cmake "")
foreach(_name ${_cmake_shader_names})
    if(NOT _name IN_LIST _header_shader_names)
        list(APPEND _only_in_cmake "${_name}")
    endif()
endforeach()
set(_only_in_header "")
foreach(_name ${_header_shader_names})
    if(NOT _name IN_LIST _cmake_shader_names)
        list(APPEND _only_in_header "${_name}")
    endif()
endforeach()
list(LENGTH _cmake_shader_names _cmake_shader_count)
list(LENGTH _header_shader_names _header_shader_count)
set(_cmake_shader_unique ${_cmake_shader_names})
list(REMOVE_DUPLICATES _cmake_shader_unique)
list(LENGTH _cmake_shader_unique _cmake_shader_unique_count)
set(_header_shader_unique ${_header_shader_names})
list(REMOVE_DUPLICATES _header_shader_unique)
list(LENGTH _header_shader_unique _header_shader_unique_count)
if(_only_in_cmake OR _only_in_header
   OR NOT _cmake_shader_count EQUAL _cmake_shader_unique_count
   OR NOT _header_shader_count EQUAL _header_shader_unique_count)
    list(JOIN _only_in_cmake ", " _only_in_cmake_text)
    list(JOIN _only_in_header ", " _only_in_header_text)
    message(FATAL_ERROR
        "The two shader lists disagree.\n"
        "  cmake/Shaders.cmake (SHADER_SOURCES + SHADER_VARIANTS): ${_cmake_shader_count} names, "
        "${_cmake_shader_unique_count} distinct\n"
        "  src/viewport/rendering/shaderlibrary.h (kShaderNames):   ${_header_shader_count} names, "
        "${_header_shader_unique_count} distinct\n"
        "  only in CMake (compiled, never preloaded):       [${_only_in_cmake_text}]\n"
        "  only in the header (loaded, never compiled):     [${_only_in_header_text}]\n"
        "Add the shader to both, or remove it from both.")
endif()
