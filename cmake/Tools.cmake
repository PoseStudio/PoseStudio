# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
# ==============================================================================
# PoseStudio Open Source Project
# File: cmake/Tools.cmake
# Description: The test tools under tools/ and the CTest suite: one small program and one
#              test for each part of the engine that is checked outside the application,
#              and the user manual's checker. Included by the root CMakeLists.txt after
#              the shared libraries (posestudio_ik, posestudio_figureimport,
#              posestudio_miniz, posestudio_glm) and after enable_testing().
#
#              To add a tool: its sources under tools/<name>/, and one
#              posestudio_check_tool() call here.
# ==============================================================================

# Each tool under tools/ that checks a part of the engine is a small program registered as ONE
# CTest test: it compiles its own .cpp with the few application sources it exercises — or links
# the shared library that holds them — prints its checks, and exits non-zero when one fails.
#
# posestudio_check_tool(<target> <test name>
#     SOURCES      <files...>     the tool's own sources, and the application sources it compiles
#     [INCLUDES    <dirs...>]     its include directories
#     [LIBRARIES   <targets...>]  what it links: a shared library of the application's sources,
#                                 posestudio_glm for anything that includes GLM, Qt modules
#     [DEFINITIONS <defs...>])    compile definitions of its own
#
# Qt's generators (moc, uic, rcc) are switched off for every tool: nothing generated is compiled
# into one, and none gets an _autogen project. The one tool that tests a class with signals
# (the AI Enhance check, at the end of this file) switches moc back on for itself.
#
# A tool that links Qt needs Qt's DLLs when it runs, and nothing copies them next to it (that is
# done for a release package only): on Windows its test gets Qt's bin folder at the front of its
# PATH, so `ctest` works from any shell. (ENVIRONMENT_MODIFICATION came with CMake 3.22; under an
# older CMake those tests need Qt's bin folder on the PATH of the shell that runs them.)
function(posestudio_check_tool target test_name)
    cmake_parse_arguments(PARSE_ARGV 2 tool "" "" "SOURCES;INCLUDES;LIBRARIES;DEFINITIONS")
    add_executable(${target} ${tool_SOURCES})
    set_target_properties(${target} PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
    posestudio_own_code(${target}) # the project's compiler settings (cmake/CompilerSettings.cmake)
    # What the tools share (tools/common/checktool.h: the PASS / FAIL count, the exit code, the
    # arguments, a run's own temp folder), on every tool's include path.
    target_include_directories(${target} PRIVATE ${CMAKE_SOURCE_DIR}/tools/common)
    # The application's manifest (Windows): it holds one setting, the process's code page —
    # UTF-8 — and with it a tool reads a path as the application does. The engine's readers and
    # writers take paths as UTF-8 std::strings and hand them to the narrow file functions; under
    # the system's own code page a tool exercised that code differently from the program it
    # guards (a temp folder under an account with a non-ASCII name, a --report of a folder with
    # one), and failed or passed for reasons of its own. Nothing else changes for a console
    # program: the manifest sets no DPI mode, no privilege, no dependency.
    if(WIN32)
        target_sources(${target} PRIVATE ${CMAKE_SOURCE_DIR}/resources/PoseStudio.manifest)
    endif()
    if(tool_INCLUDES)
        target_include_directories(${target} PRIVATE ${tool_INCLUDES})
    endif()
    if(tool_DEFINITIONS)
        target_compile_definitions(${target} PRIVATE ${tool_DEFINITIONS})
    endif()
    if(tool_LIBRARIES)
        target_link_libraries(${target} PRIVATE ${tool_LIBRARIES})
    endif()
    add_test(NAME ${test_name} COMMAND ${target})
    if(WIN32 AND "${tool_LIBRARIES}" MATCHES "Qt6::" AND NOT CMAKE_VERSION VERSION_LESS 3.22)
        set_tests_properties(${test_name} PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    endif()
endfunction()

# The full-body-IK harness: unit tests for the IK math and the solver plus a drag-loop simulator
# that runs the REAL engine loop (the Armature's own drag tick: the joint-space solve, applied in
# full, through the same cursor filter and tick order as the viewport) on a dumped figure
# skeleton and gates the measured behaviour. Built by default so it can't rot, and registered
# with CTest. It links the IK core the application links (posestudio_ik: no Qt, no Vulkan), so
# what it drives is the application's own object code. The real-figure phases need a skeleton
# dump (run the app once with POSESTUDIO_DUMP_SKELETON=<path>; the dump is a vendor's rig and
# stays out of the repo) — pass it on the command line or in POSESTUDIO_IK_SKELETON, which a test
# reads from the environment `ctest` is run in; without one those phases are skipped and the
# unit tests still run.
posestudio_check_tool(PoseStudioIkHarness ik-harness
    SOURCES
        tools/ikharness/ikharness.cpp   # argument parsing, --list, --custom, main
        tools/ikharness/report.cpp      # gates + phase printing
        tools/ikharness/report.h
        tools/ikharness/simulator.cpp   # the drag-loop simulator over the real Armature
        tools/ikharness/simulator.h
        tools/ikharness/simulator_detail.h  # what simulator.cpp and scenariorun.cpp share
        tools/ikharness/scenariorun.cpp # one scenario run and measured (runScenario's body)
        tools/ikharness/scenariorun.h
        tools/ikharness/unitphases.cpp  # skeleton-free unit phases
        tools/ikharness/unitphases.h
        tools/ikharness/realphases.cpp  # the gated real-figure phases: the class's helpers, runAll
        tools/ikharness/realphases.h
        tools/ikharness/realphases_detail.h   # ... the RealPhases class and the shared measures
        tools/ikharness/realphases_basic.cpp  # ... rig roles, hand gestures, utilities, pins, grabs, the soft body's fields, the tail
        tools/ikharness/realphases_arm.cpp    # ... the arms, the lift-off
        tools/ikharness/realphases_floor.cpp  # ... crouches, contacts, the kneel family, sitting
        tools/ikharness/realphases_legs.cpp   # ... self-collision, the feet, limb drags, pelvis drags
        tools/ikharness/realphases_skin.cpp   # ... the skin shell: parts against parts
        tools/ikharness/realphases_tied.cpp   # ... wrists and ankles tied; a held drag at rest
        tools/ikharness/realphases_touch.cpp  # ... the arm laid on the body's own skin; a limb pressing on a breast
        tools/ikharness/realphases_matrix.cpp # ... the touch matrix: every part brought to every other, short of the skin or through it
        tools/ikharness/realphases_trunk.cpp  # ... the trunk
    INCLUDES
        tools/ikharness
    LIBRARIES
        posestudio_ik
)
# Without a dump the harness says that the real-figure phases did not run, and CTest then shows
# ik-harness as SKIPPED: a run that gated no figure is not a pass. A test skipped by its output
# is skipped whatever its exit code, so the unit phases — which need no dump — are a test of
# their own, which always runs and always counts.
set_tests_properties(ik-harness PROPERTIES
    SKIP_REGULAR_EXPRESSION "\\[SKIP\\] \\[real\\] figure phases \\(no skeleton dump")
add_test(NAME ik-harness-unit COMMAND PoseStudioIkHarness --only "[unit]")

# The .pss project codec's and the .pose file's round-trip guard (tools/projectfile): writes a
# fully-populated ProjectDocument and reads it back field-by-field, then the reader's rejection
# cases and a forward-compatibility document; the pose file likewise. Compiles the two codecs —
# scene/projectfile.cpp and scene/posefile.cpp — with the material codec the project shares with
# the .psm file (scene/materialjson.cpp), the material's name tables (scene/materialparams.cpp),
# the overlay's (scene/materialoverlay.cpp) and the cartoon settings (scene/toonsettings.cpp) —
# no Qt, no Vulkan; its scratch files go to a folder of the run's own under the OS temp dir,
# removed at exit, so it runs on every platform the app builds for.
posestudio_check_tool(PoseStudioProjectFileCheck project-file-check
    SOURCES
        tools/projectfile/roundtrip.cpp
        src/viewport/scene/projectfile.cpp
        src/viewport/scene/posefile.cpp
        src/viewport/scene/materialjson.cpp
        src/viewport/scene/materialparams.cpp
        src/viewport/scene/materialoverlay.cpp
        src/viewport/scene/toonsettings.cpp
    INCLUDES
        src/viewport/scene
        src/viewport/util                    # colorcurves.h, for the cartoon settings' colors
        ${nlohmann_json_SOURCE_DIR}/single_include
    LIBRARIES
        posestudio_glm
)

# The overlay compositor's guard (tools/overlay): the blend modes and bitmap adjustments on known
# colors, the crop of an overlay image, and whole composites — color over a skin map, gloss into
# the roughness map, a height added about mid grey, a normal blended, a stack's order, a
# mismatched overlay size, a zone without the map. scene/overlaycompositor.cpp alone — no Qt, no
# Vulkan (import/modeldata.h and vertex.h are plain data: std + GLM).
posestudio_check_tool(PoseStudioOverlayCheck overlay-check
    SOURCES
        tools/overlay/check_overlay.cpp
        src/viewport/scene/overlaycompositor.cpp
        src/viewport/scene/materialparams.cpp
        src/viewport/scene/materialoverlay.cpp
    INCLUDES
        src/viewport/scene
        src/viewport/import
        src/viewport/util
    LIBRARIES
        posestudio_glm
)

# The guard of THE SMOOTHING BY ANGLE (tools/smoothing): a faceted sphere made round, a cube's
# and a hexagon's edges kept, a surface smoothed across its material zones, what a vertex
# carries over, and the import's rule for which meshes get it. import/smoothnormals.cpp and the
# per-mesh tangents alone — no Qt, no Vulkan.
posestudio_check_tool(PoseStudioSmoothingCheck smoothing-check
    SOURCES
        tools/smoothing/check_smoothing.cpp
        src/viewport/import/smoothnormals.cpp
        src/viewport/import/tangentgen.cpp
    INCLUDES
        src/viewport/import
    LIBRARIES
        posestudio_glm
)

# The guard of DISPLACEMENT (tools/displace): scene/meshdisplace alone — a sphere grown by its
# strength, the mid level, the subdivision's counts and the triangle budget, a UV seam and a
# box's edges kept closed, a border shared with another zone held, the normals turned by the
# relief and left alone without any, the material's UV transform. std + GLM; no Qt, no device.
posestudio_check_tool(PoseStudioDisplaceCheck displace-check
    SOURCES
        tools/displace/check_displace.cpp
        src/viewport/scene/meshdisplace.cpp
    INCLUDES
        src/viewport/scene
        src/viewport/util
    LIBRARIES
        posestudio_glm
)

# The guard of FOLD CONTACT (tools/foldcontact): the solver alone (scene/foldcontact*.cpp) — on a
# limb of two spindles made in the tool: nothing moves while they do not touch; folded deep, the
# overlap inside the contact is pressed away (under a tenth of the volume left: the two share a
# rim on purpose) and the line they meet along stays closed; each keeps its volume, its far side
# and its symmetry; a thick segment gives more than a thin one; the swell asks for the limb's own
# skin; the lips, and the normals that turn with them. `--hash` prints checksums of the solver's
# raw output (two builds compared line by line). std + GLM; no Qt, no device.
posestudio_check_tool(PoseStudioFoldContactCheck fold-contact-check
    SOURCES
        tools/foldcontact/check_foldcontact.cpp
        src/viewport/scene/foldcontact.cpp
        src/viewport/scene/foldcontactlattice.cpp
        src/viewport/scene/foldcontactshading.cpp
    INCLUDES
        src/viewport/scene
        src/viewport/util
    LIBRARIES
        posestudio_glm
)

# The guard of THE CARTOON MAP (tools/toonmap): scene/toonmap*.cpp alone — on images made in the
# tool: the filter (grain gone, a fading feature bordered, a thin line kept, a faint blotch
# melted, a gradient left, a tiling map seamless, the sizes, Color Merge), Bold Features, an eye's
# map (at its cell grid's size and larger), the model's eye parts and their rasterizer, a dark
# eye, a preview size. `--bake` cartoonizes a raw RGBA file (two builds compared byte for byte).
# No Qt, no Vulkan.
posestudio_check_tool(PoseStudioToonMapCheck toon-map-check
    SOURCES
        tools/toonmap/check_toonmap.cpp
        src/viewport/scene/toonmap.cpp
        src/viewport/scene/toonmapfilter.cpp
        src/viewport/scene/toonmaptone.cpp
        src/viewport/scene/toonmapeye.cpp
    INCLUDES
        src/viewport/scene
        src/viewport/import
        src/viewport/util
    LIBRARIES
        posestudio_glm
)

# The guard of the cartoon renderer's ZONE RULES (tools/zoneclass): what a material zone is taken
# for — an eyeball's surface and its part, a feature a drawing outlines, lashes, a brow, an eye's
# dressing — by its name and where it is, as a table of the names models give their zones and of
# the ones that must not be taken for an eye. scene/zoneclass.cpp alone: pure std.
posestudio_check_tool(PoseStudioZoneClassCheck zone-class-check
    SOURCES
        tools/zoneclass/check_zoneclass.cpp
        src/viewport/scene/zoneclass.cpp
    INCLUDES
        src/viewport/scene
)

# The guard of the CPU SURFACE (tools/groundsampler): scene/groundsampler — where a model's skin
# is in its current pose, as the Ground button's scan and a click's casts read it — on a skeleton
# and a few triangles made in the tool: a static model, a skinned one at bind, posed and moved,
# opaque against see-through, and a vertex no joint weighs (drawn at bind; it was summed to the
# origin). The Armature is the application's own (posestudio_ik) — no Qt, no Vulkan.
posestudio_check_tool(PoseStudioGroundSamplerCheck ground-sampler-check
    SOURCES
        tools/groundsampler/check_groundsampler.cpp
        src/viewport/scene/groundsampler.cpp
    INCLUDES
        src/viewport/scene
        src/viewport/import
    LIBRARIES
        posestudio_ik
        posestudio_glm
)

# The guard of import/texturegutters (tools/gutters): the import's gutter fill leaves every texel
# a UV triangle covers and fills the rest — a quad over the WHOLE UV square (corners on 0 and 1:
# a cube's or a plane's mapping) included, whose second triangle the duplicate test used to drop.
# That one file — no Qt, no Vulkan.
posestudio_check_tool(PoseStudioGutterCheck gutter-check
    SOURCES
        tools/gutters/check_gutters.cpp
        src/viewport/import/texturegutters.cpp
    INCLUDES
        src/viewport/import
        src/viewport/util
    LIBRARIES
        posestudio_glm
)

# The saved material's guard (tools/materialfile): the .psm codec as text — a round trip, the
# overlays left out, every way a text is not a material — and the ball a material is pictured
# on: the mesh a render engine traces (winding, normals, where the map's middle is) and the
# built-in shader a copy without an engine draws the icon with. No Qt, no Vulkan.
posestudio_check_tool(PoseStudioMaterialFileCheck material-file-check
    SOURCES
        tools/materialfile/check_materialfile.cpp
        src/viewport/scene/materialfile.cpp
        src/viewport/scene/materialjson.cpp
        src/viewport/scene/materialparams.cpp
        src/viewport/scene/materialoverlay.cpp
        src/viewport/scene/materialball.cpp
        src/viewport/scene/environment.cpp
    INCLUDES
        src/viewport/scene
        src/viewport/rendering     # ibldata.h (environment.h's bake products)
        src/viewport/import
        src/viewport/util
        ${nlohmann_json_SOURCE_DIR}/single_include
    LIBRARIES
        posestudio_glm
)

# The environment's reflection map's guard (tools/environment): the rough mips of the prefiltered
# cube hold the GGX lobe's true average of the panorama — a small bright sun included, which read
# as points made a scatter of hot dots (wet-looking skin in the viewport) — against an exact sum
# over every texel. No Qt, no Vulkan.
posestudio_check_tool(PoseStudioEnvironmentCheck environment-check
    SOURCES
        tools/environment/check_environment.cpp
        src/viewport/scene/environment.cpp
        src/viewport/stb_impl.cpp  # --report reads a real .hdr; a Radiance file as Cycles reads it
    INCLUDES
        src/viewport               # radiancefile.h
        src/viewport/scene
        src/viewport/rendering     # ibldata.h (environment.h's bake products)
        src/viewport/util
        ${stb_SOURCE_DIR}
    LIBRARIES
        posestudio_glm
)

# The MaterialX material reader's guard and report tool (tools/materialx): the four shading
# models, the texture nodes (slot, channel, factor, placement), prefixes and color spaces, the
# older document form, includes, and what is not a material file — on documents written in the
# tool; with --report <file.mtlx> it prints what a real file's materials read as. No Qt, no
# device, no JSON: the reader, the material's values and the color curves (util) are all it needs.
posestudio_check_tool(PoseStudioMaterialXCheck materialx-check
    SOURCES
        tools/materialx/check_materialx.cpp
        src/viewport/scene/materialxfile.cpp
        src/viewport/scene/materialxml.cpp
        src/viewport/scene/materialparams.cpp
        src/viewport/scene/materialoverlay.cpp
    INCLUDES
        src/viewport/scene
        src/viewport/util
    LIBRARIES
        posestudio_glm
)

# The shader-preset reader's guard and report tool (tools/shaderpreset): a content library's
# shader preset (.duf, gzip-compressed or plain) read as a material — the three base mixing
# modes, the coat as a clear coat and merged, flakes, refraction, emission, the relief, partial
# presets onto a standing material, and what is refused — on presets written in the tool; with
# --report <file|folder> [--root <content root>] it prints what real presets read as and a tally.
# The reader with the figure importer's document helpers (gzip, URI decoding), the material's
# values, the spec/gloss solve, and stb_image for the report's map means. No Qt, no device.
posestudio_check_tool(PoseStudioShaderPresetCheck shader-preset-check
    SOURCES
        tools/shaderpreset/check_shaderpreset.cpp
        src/viewport/scene/shaderpresetfile.cpp
        src/viewport/scene/materialparams.cpp
        src/viewport/scene/materialoverlay.cpp
        src/viewport/import/specgloss.cpp
        src/viewport/stb_impl.cpp
    INCLUDES
        src/viewport/scene
        src/viewport/util
        ${stb_SOURCE_DIR}
    LIBRARIES
        posestudio_figureimport
        posestudio_miniz
        posestudio_glm
)

# The guard of the MATERIAL-PRESET reader (tools/materialpreset): a content library's preset of
# an object's named surfaces, each surface read three times by the figure importer's own material
# reader (the preset as it is, its settings moved up and down) to say which values it sets. The
# reader, the shader-preset reader's document helpers, the material's values and codec, and the
# import's reading of a zone (importedmaterial). No Qt, no device.
posestudio_check_tool(PoseStudioMaterialPresetCheck material-preset-check
    SOURCES
        tools/materialpreset/check_materialpreset.cpp
        src/viewport/scene/materialpresetfile.cpp
        src/viewport/scene/importedmaterial.cpp
        src/viewport/scene/shaderpresetfile.cpp
        src/viewport/scene/materialjson.cpp
        src/viewport/scene/materialparams.cpp
        src/viewport/scene/materialoverlay.cpp
        src/viewport/import/specgloss.cpp
    INCLUDES
        src/viewport/scene
        src/viewport/util
    LIBRARIES
        posestudio_figureimport
        posestudio_miniz
        posestudio_glm
)

# The guard of a render's Gaussian splat composite (tools/splatcomposite): the display transform
# and its inverse, the capture coming out of a render as it went in, the backdrop behind it, the
# scene laid over it in linear light (a figure's edge, the floor's shadow), the front of the
# capture over the scene, a transparent picture, the linear picture an OpenEXR file is saved
# from. render/splatcomposite.cpp alone — no Qt, no engine, no device.
posestudio_check_tool(PoseStudioSplatCompositeCheck splat-composite-check
    SOURCES
        tools/splatcomposite/check_composite.cpp
        src/render/splatcomposite.cpp
    INCLUDES
        src/render
        src/viewport/scene # (renderscene.h's view carries a CameraLook: scene/cameralook.h)
        src/viewport/util
    LIBRARIES
        posestudio_glm
)

# The camera look's guard (tools/cameralook): a scene camera's white balance and lens effects as
# a Cycles render applies them to its finished picture — the gains (one at daylight, blue for a
# tungsten setting), the vignette, barrel and pincushion distortion and their way back (what a
# pick under a bent picture goes through), a fisheye's formula, circle and empty surround, the
# colour fringes, the softness, the flare, the two halves a transparent Cartoon render applies
# them in — and the exposure modes. scene/cameralook.cpp alone — no Qt, no device.
posestudio_check_tool(PoseStudioCameraLookCheck camera-look-check
    SOURCES
        tools/cameralook/check_cameralook.cpp
        tools/cameralook/check_grade.cpp
        src/viewport/scene/cameralook.cpp
        src/viewport/scene/colorlut.cpp
    INCLUDES
        src/viewport/scene
        src/viewport/util
    LIBRARIES
        posestudio_glm
)

# The backdrop's guard (tools/backdrop): the COLOR backdrop's fill — Solid, a Linear gradient's
# direction and corner-to-corner length, a Radial one round in pixels to its farthest corner, the
# stops, the blend in display values, the frame's saturation, the dither, a render's plate — and
# the image backdrop's placement. scene/backdropimage.cpp alone — no Qt, no device.
posestudio_check_tool(PoseStudioBackdropCheck backdrop-check
    SOURCES
        tools/backdrop/check_backdrop.cpp
        src/viewport/scene/backdropimage.cpp
    INCLUDES
        src/viewport/scene
        src/viewport/import
        src/viewport/util
)

# The scene outline's guard (tools/outline): the collections the Scene panel shows — one to begin
# with, always there; a collection hiding what is in it, however deep, in the viewport and in a
# render separately; which moves are allowed; a removed collection's contents moving up; names
# nobody has — and a list that is not sound (a hand-edited project's) made sound.
# scene/sceneoutline.h alone (header only) — no Qt, no device.
posestudio_check_tool(PoseStudioOutlineCheck outline-check
    SOURCES
        tools/outline/check_outline.cpp
    INCLUDES
        src/viewport/scene
)

# The guard of THE PRIMITIVES (tools/primitives): the Create menu's shapes — finite, unit normals,
# wound as their normals face, closed where they are closed and open at their rim alone where
# they are not, standing on the floor at their stated size — and their names (a kind's key and
# source text lead back to it). scene/primitives.cpp alone: std + GLM; no Qt, no device.
posestudio_check_tool(PoseStudioPrimitiveCheck primitive-check
    SOURCES
        tools/primitives/check_primitives.cpp
        src/viewport/scene/primitives.cpp
    INCLUDES
        src/viewport/scene
        src/viewport/import
    LIBRARIES
        posestudio_glm
)

# The script-link reader's guard (tools/scriptlink): writes synthetic content-library scripts —
# folder links, file loaders, web links, chains, programs, an encrypted one — and checks where
# AssetScriptLink::follow() leads, and which folders loneFigureIn() opens. Qt6::Core plus the
# figure importer's document sniff (figureutils + figuredocument, out of posestudio_figureimport,
# and miniz); no widgets, no Vulkan device.
posestudio_check_tool(PoseStudioScriptLinkCheck script-link-check
    SOURCES
        tools/scriptlink/check_links.cpp
        src/assets/assetscriptlink.cpp
    INCLUDES
        src
        src/assets
        src/core
    LIBRARIES
        posestudio_figureimport
        posestudio_miniz
        Qt6::Core
)

# The library browsers' data layer (tools/assetdb): the Asset Manager and the Materials Library
# are one widget over one database, and this checks what keeps them apart and what they share —
# the scope column's migration and the schema file's own, collections listed / named / created
# per browser, favorites shown in part and reordered in part. The real AssetDb statements on an
# in-memory SQLite database; Qt6::Core + Qt6::Sql, no widgets, nothing of the user's touched.
posestudio_check_tool(PoseStudioAssetDbCheck asset-db-check
    SOURCES
        tools/assetdb/check_assetdb.cpp
        src/assets/assetdb.cpp
        src/assets/assetscan.cpp
        src/core/assetlibraries.cpp
        src/core/builtinlibrary.cpp
        src/core/database.cpp
        src/core/librarypaths.cpp
        src/core/preferencesmanager.cpp
    INCLUDES
        src
        src/assets
        src/core
    DEFINITIONS
        POSESTUDIO_VERSION="0.0.0"
    LIBRARIES
        Qt6::Core
        Qt6::Sql
)
# The schema file, embedded where the application has it (:/resources/database/initialize.sql):
# the check runs the statements a fresh install runs, from the copy this BUILD carries — it was a
# path into the source tree fixed at configure time, and a tree moved since left the tool with no
# schema — and initializeDatabase() itself finds its schema in the tool as in the application.
qt_add_resources(PoseStudioAssetDbCheck "assetdbcheck_schema"
    PREFIX "/resources"
    BASE "${CMAKE_SOURCE_DIR}/resources"
    FILES "${CMAKE_SOURCE_DIR}/resources/database/initialize.sql")

# The asset store's guard (tools/assetstore): the standard for where a saved asset's files live
# (src/assets/assetstore.h) run on folders it makes in the OS temp folder — textures collected
# beside an asset (linked, copied, the same bytes found), found again after the folder was
# rearranged, an asset renamed / duplicated / moved / deleted with its icon and textures, and a
# package written and installed. QtCore + nlohmann + miniz; no widgets, no database, no Vulkan.
posestudio_check_tool(PoseStudioAssetStoreCheck asset-store-check
    SOURCES
        tools/assetstore/check_assetstore.cpp
        src/assets/assetstore.cpp
        src/assets/assetfileops.cpp
        src/assets/assetpackage.cpp
    INCLUDES
        src
        src/assets
        src/core
        ${nlohmann_json_SOURCE_DIR}/single_include
    LIBRARIES
        posestudio_miniz
        Qt6::Core
)

# The native figure importer's guard and report tool (tools/figurecheck): with no arguments it
# writes a synthetic content library — a base figure, shape morphs, controls, a two-figure scene —
# into the OS temp folder and checks what a character preset comes out as (the rules that turn "a
# preset dials a control" into "the cage has this shape" and "this zone has that material");
# with --report <preset> it prints what a REAL preset imports as, for a before/after diff across a
# content library, and with --dump <preset> the same import whole (every material field, every
# bone's frame, a hash of each zone's vertices): two dumps that compare equal are two imports a
# caller cannot tell apart. The whole Qt-free importer (posestudio_figureimport) + miniz — no
# Qt, no Vulkan.
posestudio_check_tool(PoseStudioFigureCheck figure-shape-check
    SOURCES
        tools/figurecheck/check_figure.cpp   # the checks, main
        tools/figurecheck/library.cpp        # the synthetic content library the checks import from
        tools/figurecheck/library.h
        tools/figurecheck/report.cpp         # --report, --dump: what a real preset imports as
        tools/figurecheck/report.h
        tools/figurecheck/wearable.cpp       # --wearable: a wearable fitted onto a real figure, where they cross
    INCLUDES
        tools/figurecheck
    LIBRARIES
        posestudio_figureimport
        posestudio_miniz
)

# The render engine's guard (tools/rendercheck): loads the engine library the way the application
# does (src/render/renderenginelibrary) and renders a small scene made in the tool through the
# engine interface, checking the conventions the interface states and start / status / cancel.
# Qt6::Core + Gui (QLibrary, QImage for --out); no Vulkan, no figure. WITHOUT an engine — a build
# made without Cycles — it reports that and exits 0, the application being complete without one,
# and CTest shows the test as SKIPPED: nothing was rendered, so nothing passed.
posestudio_check_tool(PoseStudioRenderCheck render-engine-check
    SOURCES
        tools/rendercheck/check_render.cpp
        src/render/renderenginelibrary.cpp
    INCLUDES
        src/render
    LIBRARIES
        Qt6::Core
        Qt6::Gui
)
# TIMEOUT: about forty renders of a second or two each on the processor; a render that does not
# end is given up by the tool itself after five minutes (kRenderDeadlineMs), and the whole test
# here, well before CTest's own 25.
set_tests_properties(render-engine-check PROPERTIES
    SKIP_REGULAR_EXPRESSION "skipped \\(a build without Cycles\\)"
    TIMEOUT 900)

# The user manual's checker (docs/manual/README.md): the manifest, the pages, every link, and a
# warning per menu action the manual does not mention. Needs only Python.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME manual-check
             COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tools/manual/check_manual.py"
             WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
endif()

# The model readers' guard and digest tool (tools/importcheck): the OBJ, glTF / GLB / VRM, FBX,
# USD and Gaussian splat readers and what they share (the texture finder, the rigged readers'
# skeleton helpers and last step, the mesh repairs) — on files it writes into the OS temp folder,
# sound ones and damaged ones, each of which must be read right or REFUSED with a message; with
# --digest <file>... it prints what real files import as, for a diff between two builds. It
# compiles the readers themselves (they are the application's alone: no shared library holds
# them), with the parsers they read through — tinyobjloader and cgltf (headers), ufbx (its one C
# source), LightUSD (the static library the application links). No Qt, no Vulkan.
posestudio_check_tool(PoseStudioImportCheck import-check
    SOURCES
        tools/importcheck/check_import.cpp   # main: the checks, or --digest
        tools/importcheck/checks.cpp         # the pass / fail counter, the run's temp folder, the file writers
        tools/importcheck/checks.h
        tools/importcheck/check_meshes.cpp   # the mesh repairs, the occlusion bake, the material helpers
        tools/importcheck/check_obj.cpp      # the OBJ reader
        tools/importcheck/check_gltf.cpp     # the glTF / GLB / VRM reader
        tools/importcheck/check_splat.cpp    # the PLY / .splat / .spz readers
        tools/importcheck/check_rigged.cpp   # what the rigged readers share, the texture finder, the USD and FBX readers
        tools/importcheck/importdigest.cpp   # --digest
        tools/importcheck/importdigest.h
        src/viewport/import/meshrepair.cpp
        src/viewport/import/aobaker.cpp
        src/viewport/import/opacitymask.cpp
        src/viewport/import/texturefinder.cpp
        src/viewport/import/specgloss.cpp
        src/viewport/import/obj/objimporter.cpp
        src/viewport/import/rigged/riggedimport.cpp
        src/viewport/import/rigged/riggedskeleton.cpp
        src/viewport/import/fbx/fbxfigureimporter.cpp
        src/viewport/import/fbx/fbxmaterial.cpp
        src/viewport/import/gltf/gltffigureimporter.cpp
        src/viewport/import/gltf/gltfaccess.cpp
        src/viewport/import/gltf/gltfimages.cpp
        src/viewport/import/gltf/gltfmaterial.cpp
        src/viewport/import/gltf/vrmhumanoid.cpp
        src/viewport/import/gltf/cgltf_impl.cpp
        src/viewport/import/usd/usdfigureimporter.cpp
        src/viewport/import/usd/usdmaterial.cpp
        src/viewport/import/splat/splatimporter.cpp
        src/viewport/import/splat/gzipinflate.cpp
        ${ufbx_SOURCE_DIR}/ufbx.c
    INCLUDES
        tools/importcheck
        src/viewport/import
        src/viewport/import/obj
        src/viewport/import/rigged
        src/viewport/import/fbx
        src/viewport/import/gltf
        src/viewport/import/usd
        src/viewport/import/splat
        src/viewport/util
        ${ufbx_SOURCE_DIR}
        ${cgltf_SOURCE_DIR}
        ${lightusd_SOURCE_DIR}/src
        ${tinyobjloader_SOURCE_DIR}
        ${nlohmann_json_SOURCE_DIR}/single_include
    LIBRARIES
        posestudio_miniz            # an .spz is one gzip stream (import/splat/gzipinflate); the check writes its own
        posestudio_glm
        lightusd_static
)

# THE AI ENHANCE HELPER'S PROTOCOL (tools/enhance): the test helper and the check that drives it.
#
# PoseStudioEnhanceFake is the REAL helper's command loop (engines/enhance/helperloop.cpp) over a
# stand-in that loads nothing and only alters the picture (tools/enhance/fakehelper.cpp) — built
# always, so that the protocol is tested in every build, also one made without the engine
# (cmake/EnhanceEngine.cmake). It is no check of its own: the check below starts it.
add_executable(PoseStudioEnhanceFake
    tools/enhance/fakehelper.cpp
    engines/enhance/helperloop.cpp
    engines/enhance/helperloop.h
    engines/enhance/modelfile.cpp
    engines/enhance/modelfile.h
    src/render/enhance/enhanceprotocol.h
)
set_target_properties(PoseStudioEnhanceFake PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
posestudio_own_code(PoseStudioEnhanceFake)
target_include_directories(PoseStudioEnhanceFake PRIVATE
    engines/enhance
    src/render/enhance
    ${nlohmann_json_SOURCE_DIR}/single_include
    ${stb_SOURCE_DIR}
    ${stb_image_resize_SOURCE_DIR}
)
if(WIN32)
    # (UTF-8 as the process's code page, as the application and the real helper have it.)
    target_sources(PoseStudioEnhanceFake PRIVATE ${CMAKE_SOURCE_DIR}/resources/PoseStudio.manifest)
endif()

# The check: the protocol spoken directly to the test helper, and the application's backend
# (LocalEnhanceBackend, src/render/enhance) driving it — runs, progress, the helper kept between
# jobs, cancel, a crash, a bad request, another protocol version, a mute or missing helper. The
# backend has signals, so this tool (unlike the others) has moc run over it.
posestudio_check_tool(PoseStudioEnhanceCheck enhance-protocol-check
    SOURCES
        tools/enhance/check_enhance.cpp
        tools/enhance/testmodelfiles.h
        engines/enhance/modelfile.cpp
        engines/enhance/modelfile.h
        src/render/enhance/enhancebackend.h
        src/render/enhance/enhancehelperprocess.cpp
        src/render/enhance/enhancehelperprocess.h
        src/render/enhance/localenhancebackend.cpp
        src/render/enhance/localenhancebackend.h
        src/render/enhance/enhancememory.cpp
        src/render/enhance/enhancememory.h
        src/render/enhance/enhanceprotocol.h
    INCLUDES
        engines/enhance
        src/render/enhance
        ${nlohmann_json_SOURCE_DIR}/single_include
    DEFINITIONS
        POSESTUDIO_ENHANCE_FAKE_PATH="$<TARGET_FILE:PoseStudioEnhanceFake>"
    LIBRARIES
        Qt6::Core
        Qt6::Gui
)
set_target_properties(PoseStudioEnhanceCheck PROPERTIES AUTOMOC ON)
add_dependencies(PoseStudioEnhanceCheck PoseStudioEnhanceFake)

# The models: the descriptions (manifests, the families, an override) and every one shipped in
# engines/enhance/models; the store over folders the check makes, read by the test helper
# (EnhanceProber); and the downloader against an HTTP server in the check itself — resume, a
# server without ranges, a redirect, a checksum or a size that differs, a timeout, a cancel, the
# refusal in a scripted run. Like the check above, moc runs over it.
posestudio_check_tool(PoseStudioEnhanceModelCheck enhance-model-check
    SOURCES
        tools/enhance/check_enhancemodels.cpp
        tools/enhance/testmodelfiles.h
        src/render/enhance/civitailinks.cpp
        src/render/enhance/civitailinks.h
        src/render/enhance/enhancebackend.h
        src/render/enhance/enhancedownloader.cpp
        src/render/enhance/enhancedownloader.h
        src/render/enhance/enhancehelperprocess.cpp
        src/render/enhance/enhancehelperprocess.h
        src/render/enhance/enhancemodels.cpp
        src/render/enhance/enhancemodels.h
        src/render/enhance/enhancemodelstore.cpp
        src/render/enhance/enhancemodelstore.h
        src/render/enhance/enhanceprober.cpp
        src/render/enhance/enhanceprober.h
        src/render/enhance/enhanceprotocol.h
        src/render/enhance/localenhancebackend.cpp
        src/render/enhance/localenhancebackend.h
        src/render/enhance/enhancememory.cpp
        src/render/enhance/enhancememory.h
    INCLUDES
        src/render/enhance
        src/core
        ${nlohmann_json_SOURCE_DIR}/single_include
    DEFINITIONS
        POSESTUDIO_ENHANCE_FAKE_PATH="$<TARGET_FILE:PoseStudioEnhanceFake>"
        POSESTUDIO_ENHANCE_MODELS_SOURCE="${CMAKE_SOURCE_DIR}/engines/enhance/models"
    LIBRARIES
        Qt6::Core
        Qt6::Network
        Qt6::Concurrent
)
set_target_properties(PoseStudioEnhanceModelCheck PROPERTIES AUTOMOC ON)
add_dependencies(PoseStudioEnhanceModelCheck PoseStudioEnhanceFake)

# THE AI ENHANCE PASS AS A RENDER'S LAST STEP (tools/enhance/check_enhancestage.cpp): the exposure
# keep on pictures the check makes, the hands' and feet's masks of a render (src/render/renderparts.h),
# and the stage (src/render/enhance/enhancestage.h) run through the process's service with the test
# helper over stand-in model files — its close-ups included.
posestudio_check_tool(PoseStudioEnhanceStageCheck enhance-stage-check
    SOURCES
        tools/enhance/check_enhancestage.cpp
        src/render/enhance/enhancebackend.h
        src/render/enhance/enhancedownloader.cpp
        src/render/enhance/enhancedownloader.h
        src/render/enhance/enhancehelperprocess.cpp
        src/render/enhance/enhancehelperprocess.h
        src/render/enhance/enhancemodels.cpp
        src/render/enhance/enhancemodels.h
        src/render/enhance/enhancemodelstore.cpp
        src/render/enhance/enhancemodelstore.h
        src/render/enhance/enhanceprober.cpp
        src/render/enhance/enhanceprober.h
        src/render/enhance/enhanceprotocol.h
        src/render/enhance/enhanceservice.cpp
        src/render/enhance/enhanceservice.h
        src/render/enhance/enhancestage.cpp
        src/render/enhance/enhancestage.h
        src/render/enhance/enhancetiles.cpp
        src/render/enhance/enhancetiles.h
        src/render/enhance/exposurekeep.cpp
        src/render/enhance/exposurekeep.h
        src/render/enhance/localenhancebackend.cpp
        src/render/enhance/localenhancebackend.h
        src/render/enhance/enhancememory.cpp
        src/render/enhance/enhancememory.h
        src/render/renderparts.cpp
        src/render/renderparts.h
    INCLUDES
        src/render/enhance
        src/render
        src/core
        src/viewport/util
        ${nlohmann_json_SOURCE_DIR}/single_include
    DEFINITIONS
        POSESTUDIO_ENHANCE_FAKE_PATH="$<TARGET_FILE:PoseStudioEnhanceFake>"
    LIBRARIES
        Qt6::Core
        Qt6::Gui
        Qt6::Network
        Qt6::Concurrent
)
set_target_properties(PoseStudioEnhanceStageCheck PROPERTIES AUTOMOC ON)
add_dependencies(PoseStudioEnhanceStageCheck PoseStudioEnhanceFake)

# The Monitor (the Render window's Performance tab, src/render/monitor): the rules its readers apply to
# what a system hands them — Windows' graphics counter names put together per card and per
# process, Linux's /proc files — the readings kept (the ring, the marks), and THIS computer read
# for real through the platform's reader and the sampler's thread: the numbers in their ranges,
# the thread started, stopped and started again. `--watch [seconds]` prints the readings as they
# come, with what each cost: the tool's way to look at a machine. The sampler has signals, so moc
# runs over this tool.
posestudio_check_tool(PoseStudioMonitorCheck monitor-check
    SOURCES
        tools/monitor/check_monitor.cpp
        src/render/monitor/resourcesample.h
        src/render/monitor/resourcecounters.cpp
        src/render/monitor/resourcecounters.h
        src/render/monitor/resourcereader.h
        src/render/monitor/nvmlreader.cpp
        src/render/monitor/nvmlreader.h
        src/render/monitor/resourcesampler.cpp
        src/render/monitor/resourcesampler.h
        ${POSESTUDIO_MONITOR_READER}
    INCLUDES
        src/render/monitor
    LIBRARIES
        Qt6::Core
        ${POSESTUDIO_MONITOR_LIBRARIES}
)
set_target_properties(PoseStudioMonitorCheck PROPERTIES AUTOMOC ON)

# The guard of the hair (tools/hair): its cards bound where they lie along their locks, and long
# hair that hangs, swings and lies on what it meets comes to rest and stays out of the head, the
# body and the floor. It runs the application's own objects of scene/hair/ (std + GLM), linked
# from posestudio_ik as the IK harness links the Armature's; --digest prints a hash of everything
# it builds and moves (the proof that a change of the hair's code moved nothing).
posestudio_check_tool(PoseStudioHairCheck hair-check
    SOURCES
        tools/hair/check_hair.cpp
        tools/hair/check_braids.cpp
    LIBRARIES
        posestudio_ik
)

# The guard of THE DIMENSIONS' UNITS (tools/lengthunits): a length shown in metric, imperial and
# PoseStudio units, and typed text read back — feet and inches, several terms, a bare number in the
# chosen system's unit, nonsense refused. scene/lengthunits.cpp alone: std only; no Qt, no device.
posestudio_check_tool(PoseStudioLengthUnitsCheck length-units-check
    SOURCES
        tools/lengthunits/check_lengthunits.cpp
        src/viewport/scene/lengthunits.cpp
    INCLUDES
        src/viewport/scene
)

# The guard of WHAT AN ERROR REPORT MAY CARRY (tools/errors): every kind of path, the account's and
# the computer's names and e-mail addresses taken out of a text, with the file's kind and the
# application's own files kept; the fingerprint that makes two reports one problem; and the
# session's timings (counts, the slow frames, what is running now, from several threads).
# diagnostics/reportscrub.cpp and perflog.cpp alone: Qt6::Core, no widgets, no network.
posestudio_check_tool(PoseStudioErrorReportCheck error-report-check
    SOURCES
        tools/errors/check_errorreport.cpp
        src/diagnostics/reportscrub.cpp
        src/diagnostics/perflog.cpp
    INCLUDES
        src/diagnostics
    LIBRARIES
        Qt6::Core
)
