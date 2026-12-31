# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
# ==============================================================================
# PoseStudio Open Source Project
# File: CMakeLists.txt
# Description: The primary CMake build script: the project, the C++ compiler and the Qt6
#              framework, the libraries the application shares with its test tools, and
#              the application target itself. The rest is in modules, included below in
#              the order they depend on each other:
#                cmake/CompilerSettings.cmake  how the project's own code is compiled (the
#                                           warning level, conformance, UTF-8 sources)
#                cmake/Dependencies.cmake   the Vulkan SDK and every fetched library
#                cmake/Shaders.cmake        GLSL -> SPIR-V, mirrored next to the executable
#                cmake/Tools.cmake          the test tools under tools/ and their CTest tests
#                cmake/CyclesEngine.cmake   the render engine plugin (opt-in)
#              Each is an include(), not a subdirectory: it runs in this file's scope, so
#              every path in it is relative to the repository root.
# ==============================================================================

cmake_minimum_required(VERSION 3.21)
# C is enabled alongside C++ because a couple of third-party dependencies ship C implementation
# files we compile ourselves (miniz's sources, as the library posestudio_miniz; ufbx.c, into the
# application). Without C in the language list, CMake classifies .c files as non-buildable and
# silently skips them.
project(PoseStudio VERSION 0.6.2 LANGUAGES C CXX)

# ==============================================================================
# [ COMPILER CONFIGURATION ]
# ==============================================================================

# Qt 6 mandates C++17 or higher. Enforce this standard across all platforms.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ==============================================================================
# [ QT6 FRAMEWORK INTEGRATION ]
# ==============================================================================

# CONTRIBUTOR NOTICE:
# Do not hardcode your local Qt path here before submitting a Pull Request!
# If CMake cannot find Qt, pass your path via the command line when building:
# e.g., cmake -DCMAKE_PREFIX_PATH="C:/Qt/6.12.1/msvc2022_64" ..
# (The fallback below is a Windows path and is tried on Windows alone: on Linux and macOS a Qt
# from the system's packages is found without any hint, and a path that does not exist there
# has no business in the cache.)
if(WIN32 AND NOT DEFINED CMAKE_PREFIX_PATH)
    set(CMAKE_PREFIX_PATH "C:/Qt/6.12.1/msvc2022_64" CACHE PATH "Fallback Qt Path")
endif()

# Locate required Qt modules. The build will fatally abort if these are missing.
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Sql Concurrent Network)

# How the project's own code is compiled: posestudio_own_code(<target>), applied to every target
# below that holds our sources (and by cmake/Tools.cmake to every test tool). Third-party code
# keeps its own warning level; the module's header says how each kind of it is told apart.
include(cmake/CompilerSettings.cmake)

# Automatically invoke Qt's pre-processors during the build:
set(CMAKE_AUTOMOC ON) # Meta-Object Compiler (Handles Signals & Slots)
set(CMAKE_AUTOUIC ON) # User Interface Compiler (Handles .ui XML files)
set(CMAKE_AUTORCC ON) # Resource Compiler (Handles .qrc binary embedding)

# ==============================================================================
# [ DEPENDENCIES ]
# ==============================================================================

# The Vulkan SDK (which must be installed) and every third-party library (fetched at pinned
# versions, so a fresh clone needs nothing but Qt and the SDK). It leaves behind what the
# targets below name: the Vulkan:: targets, each library's <name>_SOURCE_DIR, the static
# libraries lightusd_static and ${POSESTUDIO_OPENXR_TARGET}.
include(cmake/Dependencies.cmake)

# ==============================================================================
# [ SHARED LIBRARIES (what the application and the test tools both link) ]
# ==============================================================================

# The Qt-free parts of the engine that a test tool exercises — the IK core, the native figure
# importer, miniz — are each compiled ONCE, as a library, and linked into the application and
# into the tools: one source list each, and a tool runs the very object code the application
# ships. A source belongs in one of these lists, and not in the application's, exactly when a
# tool under tools/ needs it too; it must then stay free of Qt and of the Vulkan device, and
# depend on no source outside its library.

# GLM, with the conventions every translation unit must share: angles in radians and a [0,1]
# clip-space depth range (Vulkan's; OpenGL's is [-1,1]). They are stated here and nowhere else —
# whatever includes GLM links this target and gets them with the include path. Mismatched GLM
# flags across files are a classic silent-corruption bug.
add_library(posestudio_glm INTERFACE)
# (SYSTEM: a third-party library's headers. The compiler reports no warning from them, in
# whatever translation unit of ours they are compiled — cmake/CompilerSettings.cmake.)
target_include_directories(posestudio_glm SYSTEM INTERFACE
    ${glm_SOURCE_DIR}                        # so <glm/glm.hpp> resolves
)
target_compile_definitions(posestudio_glm INTERFACE
    GLM_FORCE_RADIANS
    GLM_FORCE_DEPTH_ZERO_TO_ONE
)

# posestudio_engine_library(<name> <STATIC|OBJECT> <sources...>): one of the shared libraries.
#
# Its sources have no Qt in them, but they are the application's: they must mean to the compiler
# exactly what the application's other sources mean. Everything that links Qt is compiled the way
# Qt's platform target (Qt6::Platform) dictates — on MSVC in conforming mode (-permissive-), with
# the real __cplusplus and UTF-8 sources, and with its platform definitions (UNICODE among them) —
# and conforming mode alone changes the object code the compiler emits for these files. A library
# therefore takes the same settings (posestudio_platform_settings, cmake/CompilerSettings.cmake:
# read off Qt's target rather than typed, so they follow whichever Qt version is in use), and
# keeps them PRIVATE: a tool that links the library runs the application's object code. (The
# tool's OWN sources are compiled the same way: posestudio_check_tool gives every tool
# posestudio_own_code.)
#
# It is also compiled position independent: Qt asks that of the code that links it where the
# platform has the notion (not with MSVC, where the property adds nothing), and what is linked
# into such an executable must be position independent too.
#
# A library of OUR sources (posestudio_ik, posestudio_figureimport) is then given
# posestudio_own_code() — the project's warning level; miniz's is a third party's sources and
# keeps the compiler's default.
function(posestudio_engine_library name kind)
    add_library(${name} ${kind} ${ARGN})
    set_target_properties(${name} PROPERTIES
        AUTOMOC OFF AUTOUIC OFF AUTORCC OFF   # (no Qt: nothing to generate)
        POSITION_INDEPENDENT_CODE ON)
    posestudio_platform_settings(${name})
endfunction()

# miniz's C implementation (its split source layout: core + inflate + deflate + zip). The figure
# importer inflates gzip-compressed scene files with it, tinyexr inflates through it, and the
# asset packages read and write .zip files; compiling the whole small set is link-safe and avoids
# feature-macro fiddling. (Its own CMake is skipped: cmake/miniz-shim supplies the miniz_export.h
# that it would have generated.)
#
# An OBJECT library, not a static one: LightUSD's static library carries a miniz of its own under
# the same symbol names. Handed to the linker as object files, ours is the one every reference
# binds to; as members of an archive the two copies would compete by link order. The price is
# CMake's rule for object libraries — their files reach only the programs that link them
# DIRECTLY — so every program that needs miniz, also through posestudio_figureimport, names
# posestudio_miniz itself.
posestudio_engine_library(posestudio_miniz OBJECT
    ${miniz_SOURCE_DIR}/miniz.c
    ${miniz_SOURCE_DIR}/miniz_tinfl.c
    ${miniz_SOURCE_DIR}/miniz_tdef.c
    ${miniz_SOURCE_DIR}/miniz_zip.c
)
target_include_directories(posestudio_miniz SYSTEM PUBLIC
    ${miniz_SOURCE_DIR}                      # so <miniz.h> resolves (SYSTEM: a third party's header)
)
target_include_directories(posestudio_miniz PUBLIC
    ${CMAKE_SOURCE_DIR}/cmake/miniz-shim     # supplies miniz_export.h (miniz's CMake is skipped)
)

# THE IK CORE: the Armature (the runtime skeleton, its pose, and the whole full-body-IK
# integration) and scene/ik (the rig's policy and the solver). std + GLM only — no Qt, no Vulkan.
# Linked by the application and by the IK harness (tools/ikharness), which drives the real drag
# loop through it. A new scene/armature*.cpp or scene/ik/*.cpp is listed HERE, and nowhere else.
# (scene/ik/rigconformer.cpp is the one exception: it reads the importers' ModelData, and is in
# the application's list.) See the FBIK section in CLAUDE.md.
posestudio_engine_library(posestudio_ik STATIC
    # The Armature (scene/armature*): the runtime skeleton, its pose, the IK integration, the soft body.
    src/viewport/scene/armature.cpp   # the runtime skeleton + pose + FK + pins (Vulkan-free)
    src/viewport/scene/armature.h
    src/viewport/scene/armaturetypes.h    # ... its nested state types (a runtime bone, a hanging arm, the landing bounce, a hanging foot)
    src/viewport/scene/armaturesoftbody.h # ... and the soft body's (a breast's mass, a boneless breast's field, a cheek, the acceleration reader)
    src/viewport/scene/armatureik.cpp # the Armature's FBIK drag lifecycle (rig build, begin/drag/settle/end, pins)
    src/viewport/scene/armaturestructure.cpp # ... what the skeleton IS: the structure queries, the FK collision stop's measure, the spine chain, the hand maps
    src/viewport/scene/armatureselection.cpp # ... the posing UI's state: the grab point, the group, the user pins
    src/viewport/scene/armaturejoinedpins.cpp # JOINED PINS: joints pinned to each other (the pairs, their snapshot rows, what the solve reads of them)
    src/viewport/scene/armatureiksolve.cpp # the per-tick whole-body solve: the tick, the stage map, solve + apply
    src/viewport/scene/armatureiksolvetrace.cpp   # ... its probes (the env-variable traces of a solve)
    src/viewport/scene/armatureiksolvedrag.cpp    # ... its stages: what the drag IS (unknowns, trunk policy, foot/knee/elbow drags)
    src/viewport/scene/armatureiksolveposture.cpp # ... the posture model (stiffness + references, the spine's coupling)
    src/viewport/scene/armatureiksolvepins.cpp    # ... the pins' rows (user pins, the foot contact model, live contacts, the knee-drag foot)
    src/viewport/scene/armatureiksolvepinsflatfoot.cpp # ...   its parts: a kneeling foot lies flat
    src/viewport/scene/armatureiksolvepinscontact.cpp  # ...   live contacts, the hand's unload, the ceilings
    src/viewport/scene/armatureiksolvepinsfoot.cpp     # ...   the standing foot's contact model (ball, heel, sole, toes)
    src/viewport/scene/armatureiksolvepinsknee.cpp     # ...   the rows that need every pin known; a dragged knee's hanging foot
    src/viewport/scene/armatureiksolvecursor.cpp  # ... the dragged joint's rows (the cursor, the hand slide and lay, the slid foot's sole)
    src/viewport/scene/armatureiksolverows.cpp    # ... the world's rows (balance, the floor's and the body volumes' planes)
    src/viewport/scene/armatureiksolvestate.h     # ... the per-tick scratch the stages share
    src/viewport/scene/armatureiksolvetuning.h    # ... every tuning constant, with its reasoning
    src/viewport/scene/armatureiksolvegeometry.h  # ... the rotation geometry the row stages share
    src/viewport/scene/armatureikpost.cpp   # the drag tick's post-steps: the map of them, and balance's view of the pose (blind to them)
    src/viewport/scene/armatureikhang.cpp      # ... IDLE ARMS HANG, the shoulder: which arms hang, the stride swing, the turn and its stop
    src/viewport/scene/armatureikhangrelax.cpp # ... and below it: the elbow softens, a lifted wrist relaxes, idle fingers curl
    src/viewport/scene/armatureikhang_detail.h # ... the hang's tuning constants (those two files')
    src/viewport/scene/armatureikhead.cpp      # ... THE HEAD STAYS UP: the neck gives a tilted trunk's tilt back
    src/viewport/scene/armatureboneclass.cpp # the bone classes (body / face rig / digit / carpal): what a selection selects and lights
    src/viewport/scene/armatureikdigit.cpp  # the digit drag: a finger or a toe moves its own digit alone
    src/viewport/scene/armaturelanding.cpp  # the landing bounce: a figure dropped onto her feet absorbs the landing
    src/viewport/scene/armaturehangfeet.cpp # the hanging feet come down flat: a lifted figure's feet, back on the floor
    src/viewport/scene/armaturesoftbody.cpp    # THE SOFT BODY's common entry points: the tick, the landing's kick, the settle, the delta fields' weights
    src/viewport/scene/armaturesoftbodyshared.h # ... what its translation units share: the env levers' reader, the trace switches
    src/viewport/scene/armaturebreasts.cpp     # THE SOFT BREASTS: the pectorals hung by gravity, by their size; their bounce
    src/viewport/scene/armaturebreastfield.cpp # THE BONELESS BREAST: on a rig with no breast bone, the chest's own skin moved as a delta field
    src/viewport/scene/armaturebreastcontact.cpp # A LIMB PRESSES A BREAST: the breast gives (its mass moved out of the limb's way), the posing lets the limb that far in
    src/viewport/scene/armaturebreastdent.cpp # THE DENT, the armature's half: the limbs' skin as posed, how much of a press a breast dents by, how deep
    src/viewport/scene/armaturebreastsquash.cpp # THE SQUASH: a pressed breast changes shape (compressed along the push, bulging across it, by its size): the strain, its twelve delta fields' levers
    src/viewport/scene/armaturebuttocks.cpp    # THE SOFT BUTTOCKS: the glutes' skin as a delta field the GPU blends, jiggling with the hips' movement
    src/viewport/scene/armaturefoldcontact.cpp # FOLD CONTACT, the armature's side: which joints fold a limb onto itself, and each baked field's weight from the pose
    src/viewport/scene/armaturethighs.cpp      # SOFT THIGHS: the thighs' flesh jiggles with the legs' movement (a soft-body delta field, as the buttocks')
    src/viewport/scene/softbodysettings.h      # ... and their process-wide switches (off unless the Soft Body Physics tab sets them)
    # scene/hair/: THE HAIR — hair cards (or a file's own chains of hair bones) turned into guide chains that hang, swing and lie on the body
    # (scene/hair/hair.h is the folder's map, and the model in words).
    src/viewport/scene/hair/hair.h             # the map: the files, the model, what is built and what moves
    src/viewport/scene/hair/hairbuild.h        # BUILT, the interface: what is read as hair, a guide, a vertex's binding, buildGuides
    src/viewport/scene/hair/hairbuild_detail.h # ... what its files share: a card, the point grid, a place along a guide, a binding
    src/viewport/scene/hair/hairround.h        # ROUNDED, the interface: a zone's cards cut finer along their length where they turn (the recipe)
    src/viewport/scene/hair/hairround.cpp      # ... a card read as a grid, its cuts planned, each new point on the curve through its rail
    src/viewport/scene/hair/haircards.cpp      # ... a zone read as hair: its cards (connected pieces) and their centrelines
    src/viewport/scene/hair/hairbuild.cpp      # ... the locks, a guide per lock, where each vertex goes along its guide
    src/viewport/scene/hair/hairchains.cpp     # ... hair a file hangs from chains of bones of its own (a VRM avatar's spring bones): a guide per chain
    src/viewport/scene/hair/hairropes.h        # ROPES, the interface: which of a fitted hairstyle's own chains of bones carry a braid
    src/viewport/scene/hair/hairropes.cpp      # ... each unbranched chain of own bones, what it carries, and whether that is a thin tube
    src/viewport/scene/hair/hairbraids.cpp     # ... braids read from their own shape (tubes, end to end, wound strands), and what rides the hair (beads, ties, tufts)
    src/viewport/scene/hair/hairsim.h          # MOVING, the interface: the Sim, its settings, the collision it is handed
    src/viewport/scene/hair/hairsim_detail.h   # ... every constant of the motion, with its reason
    src/viewport/scene/hair/hairsim.cpp        # ... the Sim's life: setup, the style hold, a tick, the floor's line, rest and sleep
    src/viewport/scene/hair/hairsubstep.cpp    # ... one substep in its stages: forces, the bend, follow the leader, contact, velocities
    src/viewport/scene/hair/hairframes.cpp     # ... the chain's frames (lying flat on the floor), the cards' reach, the joints
    src/viewport/scene/armaturehair.cpp        # the Armature's side of the hair: its joints after the bones, the soft-body tick, the skin it keeps out of
    src/viewport/scene/armaturehaircollide.cpp # ... what the hair is kept out of: the skin's fields as posed, the floor
    src/viewport/scene/armaturehairtrace.cpp   # ... what is read of the hair: the traces, the scripted tests' measures
    src/viewport/scene/armaturehair_detail.h   # ... what those three share: the numbers two read, the trace switch, their free functions
    src/viewport/scene/armatureikfigure.cpp # the figure move: Ctrl + the body itself moves the figure as she is posed
    src/viewport/scene/armaturedials.cpp    # the transform dials: a joint's rotation as Bend Forward / Bend Sideways / Twist, 0-100
    src/viewport/scene/armaturefigureplace.cpp # the figure's place, heading and Scale: the Properties tab's Transform group
    src/viewport/scene/jointtransform.h     # ... and what the Properties tab shows of them (plain data)
    # scene/ik/: the rig's policy, the solver, the balance model, the body volumes, the rig standard's roles.
    src/viewport/scene/ik/ikmath.cpp          # the Euler composition and its inverse, rotation vectors, segment distances
    src/viewport/scene/ik/ikmath.h
    src/viewport/scene/ik/skeletongraph.cpp   # the body graph rooted at the pelvis: marks a drag's active paths
    src/viewport/scene/ik/bonealiases.cpp     # the bone-alias table the two posing test tools share
    src/viewport/scene/ik/bonealiases.h
    src/viewport/scene/ik/rigroles.cpp        # the rig standard's roles: the table (a bone's tag, a role's bone) and the report
    src/viewport/scene/ik/rigrolesinfer.cpp   # ... the inference: what each bone is, by structure
    src/viewport/scene/ik/rigrolenames.cpp    # ... the two name grammars: the standard's names and the reference generation's
    src/viewport/scene/ik/rigroles.h
    src/viewport/scene/ik/namerules.cpp       # the one reading of a bone name: its side token, a digit's token, the twist and segment words
    src/viewport/scene/ik/namerules.h
    src/viewport/scene/ik/skeletongraph.h
    src/viewport/scene/ik/balancecontroller.cpp # the balance model: segment masses, centre of mass, support polygon
    src/viewport/scene/ik/balancecontroller.h
    src/viewport/scene/ik/ikrig.cpp           # the drag's POLICY per figure: the rig built from the bind skeleton (body tree, masses, floor clearances)
    src/viewport/scene/ik/ikrig.h
    src/viewport/scene/ik/ikrig_constants.h   # the rig's tuning constants (private to the ikrig*.cpp)
    src/viewport/scene/ik/ikrigstructure.cpp  # what each joint IS to the rig (girdle, spine, leg, limb tip, real mass) + the tree metrics
    src/viewport/scene/ik/ikrigdrag.cpp       # beginDrag: contacts -> pins, user pins, grab promotion
    src/viewport/scene/ik/ikrigpolicy.cpp     # per-tick policy: intents, the lift-off test, the step policy's entry
    src/viewport/scene/ik/ikrigstepping.cpp   # balance-driven foot re-planting
    src/viewport/scene/ik/ikrigcontacts.cpp   # live contact re-detection mid-drag, landings
    src/viewport/scene/ik/ikrigvolumes.cpp    # the self-collision body volumes: the mesh fit, the drag-start mask, the target clamp
    src/viewport/scene/ik/ikrigskin.cpp       # the skin shell's side of the rig: which parts are asked about which, what a pair may keep, contacts and depth
    src/viewport/scene/ik/skinshell.cpp       # THE SKIN SHELL: the figure's own skin as the self-collision surface (per-bone distance fields and probes)
    src/viewport/scene/ik/skinshell.h
    src/viewport/scene/ik/bodymesh.cpp        # the body mesh sample the volumes are fitted to (+ its dump sidecar)
    src/viewport/scene/ik/jointsolver.cpp     # THE IK solver: whole-body regularized least squares on the Euler channels
    src/viewport/scene/ik/jointsolver.h
    src/viewport/scene/ik/bodyvolume.h        # the self-collision capsules + the one reading of their axes
    src/viewport/scene/ik/ikeffector.h        # one pin of a drag
    src/viewport/scene/ik/bodymesh.h
    src/viewport/scene/ik/cursorfilter.h      # the drag's adaptive cursor low-pass (shared with the harness)
)
target_include_directories(posestudio_ik PUBLIC
    src/viewport/scene
    src/viewport/scene/ik
    src/viewport/scene/hair
    src/viewport/util                        # the layer-free helpers the Armature's files use (pure std)
)
target_link_libraries(posestudio_ik PUBLIC posestudio_glm)
posestudio_own_code(posestudio_ik)

# THE NATIVE FIGURE IMPORTER (import/figure/: rigged, morphed characters read from their JSON
# scene format, via nlohmann + miniz) — the whole Qt-free reader; its Qt-facing service,
# viewport/figureimportservice.cpp, is the application's. Linked by the application, by the
# figure check (tools/figurecheck) and by the script-link check (tools/scriptlink), which uses
# its document sniff. A new import/figure/*.cpp is listed HERE, and nowhere else.
posestudio_engine_library(posestudio_figureimport STATIC
    src/viewport/import/figure/figuredocument.cpp
    src/viewport/import/figure/figuredocument.h
    src/viewport/import/figure/uriresolver.cpp
    src/viewport/import/figure/uriresolver.h
    src/viewport/import/figure/figuredata.h
    src/viewport/import/figure/figureutils.cpp     # shared JSON/URI/path helpers of the figure parsers
    src/viewport/import/figure/figureutils.h
    src/viewport/import/figure/figurescope.cpp     # which node of a scene is the figure, what belongs to it, the figure-file sniff
    src/viewport/import/figure/figurescope.h
    src/viewport/import/figure/geometryparser.cpp
    src/viewport/import/figure/geometryparser.h
    src/viewport/import/figure/uvparser.cpp
    src/viewport/import/figure/uvparser.h
    src/viewport/import/figure/materialparser.cpp
    src/viewport/import/figure/materialparser.h
    src/viewport/import/figure/nodeparser.cpp
    src/viewport/import/figure/nodeparser.h
    src/viewport/import/figure/skinparser.cpp
    src/viewport/import/figure/skinparser.h
    src/viewport/import/figure/morphnameindex.cpp  # a figure's morph files by name: where a channel named by id alone is found
    src/viewport/import/figure/morphnameindex.h
    src/viewport/import/figure/morphparser.cpp
    src/viewport/import/figure/morphparser.h
    src/viewport/import/figure/morphresolver.cpp
    src/viewport/import/figure/morphresolver.h
    src/viewport/import/figure/formulaops.cpp      # the formula operations' one reader (morph walk + corrective translator)
    src/viewport/import/figure/formulaops.h
    src/viewport/import/figure/correctiveparser.cpp
    src/viewport/import/figure/correctiveparser.h
    src/viewport/import/figure/subdivision.cpp
    src/viewport/import/figure/subdivision.h
    src/viewport/import/figure/correctivescan.cpp  # on-disk discovery of pose correctives
    src/viewport/import/figure/correctivescan.h
    src/viewport/import/figure/bonefixups.cpp      # morph-driven joint centres + legacy twist lock
    src/viewport/import/figure/bonefixups.h
    src/viewport/import/figure/scenematerials.cpp  # applies a preset's materials (both forms) onto zones
    src/viewport/import/figure/scenematerials.h
    src/viewport/import/figure/followeraddons.cpp  # post-load follower addons: find / fit / merge
    src/viewport/import/figure/followeraddons.h
    src/viewport/import/figure/wearablecover.cpp   # THE COVER: a wearable's cap kept over her skin, with her skinning
    src/viewport/import/figure/wearablecover.h
    src/viewport/import/figure/figureimporter.cpp
    src/viewport/import/figure/figureimporter.h
    src/viewport/import/figure/figuremodel.cpp     # FigureData -> ModelData: the unit scale, the materials, the figure on the floor
    src/viewport/import/figure/figuremodel.h
)
target_include_directories(posestudio_figureimport
    PUBLIC
        src/viewport/import
        src/viewport/import/figure
        src/viewport/util
        ${nlohmann_json_SOURCE_DIR}/single_include # so <nlohmann/json.hpp> resolves
    PRIVATE
        # miniz.h for figuredocument.cpp. Only the include path: miniz's object files are linked by
        # each program itself (see posestudio_miniz).
        $<TARGET_PROPERTY:posestudio_miniz,INTERFACE_INCLUDE_DIRECTORIES>
        # scene/materialparams.h for materialparser.cpp: the canonical material's own constants
        # (kNitsPerEmissionUnit) — a header of plain data, std + GLM. Nothing else of scene/ is the
        # importer's to include.
        src/viewport/scene
)
# (The third parties' headers among those are SYSTEM include directories — cmake/CompilerSettings.cmake:
# their warnings are theirs. Said in a call of its own, so that the list above stays the one list
# of what the library includes: a directory named in both is a SYSTEM one.)
target_include_directories(posestudio_figureimport SYSTEM
    PUBLIC
        ${nlohmann_json_SOURCE_DIR}/single_include
    PRIVATE
        $<TARGET_PROPERTY:posestudio_miniz,INTERFACE_SYSTEM_INCLUDE_DIRECTORIES>
)
# (Its headers name the import's shared types — modeldata.h, vertex.h. Those are plain data, std +
# GLM: the vertex's Vulkan layout is scene/vertexlayout.h's, the renderer's side. So the library,
# and whoever includes its headers, needs no Vulkan header at all.)
target_link_libraries(posestudio_figureimport PUBLIC posestudio_glm)
posestudio_own_code(posestudio_figureimport)

# ==============================================================================
# [ TARGET DEFINITION & SOURCE FILES ]
# ==============================================================================

# THE MONITOR'S READER (the Render window's Performance tab, src/render/monitor): what reads the
# computer — its processor, memory and graphics cards — is the one part of the Monitor that is a
# platform's own, and the BUILD picks its file, so neither file carries a platform `#if`:
# Windows' reads the system's performance counters (pdh) and its list of cards (dxgi); the other
# reads Linux's /proc files, and says "not available" where there are none. The application and
# the monitor check (cmake/Tools.cmake) compile the same one.
if(WIN32)
    set(POSESTUDIO_MONITOR_READER    ${CMAKE_SOURCE_DIR}/src/render/monitor/resourcereader_win.cpp)
    set(POSESTUDIO_MONITOR_LIBRARIES pdh dxgi)
else()
    set(POSESTUDIO_MONITOR_READER    ${CMAKE_SOURCE_DIR}/src/render/monitor/resourcereader_proc.cpp)
    set(POSESTUDIO_MONITOR_LIBRARIES "")
endif()

# THE DIAGNOSTICS' PLATFORM FILE (src/diagnostics/diagplatform.h): the crash handlers, where the
# standard streams lead, the memory figures. One file a platform, chosen here, as the Monitor's
# reader is — no platform `#if` in either. (dbghelp, for the crash dump, is loaded at run time.)
if(WIN32)
    set(POSESTUDIO_DIAG_PLATFORM  ${CMAKE_SOURCE_DIR}/src/diagnostics/diagplatform_win.cpp)
    set(POSESTUDIO_DIAG_LIBRARIES "")
else()
    set(POSESTUDIO_DIAG_PLATFORM  ${CMAKE_SOURCE_DIR}/src/diagnostics/diagplatform_posix.cpp)
    set(POSESTUDIO_DIAG_LIBRARIES ${CMAKE_DL_LIBS})
endif()

# Define the final executable output and map all required files.
# Grouped logically to make finding files easier for contributors.
add_executable(
    PoseStudio 
    
    # --- Core Application Bootstrap ---
    src/main.cpp 
    src/constants.h  
    
    # --- Application Shell (menu bar, splash/About overlay, Fusion theming) ---
    src/shell/menumanager.cpp
    src/shell/menumanager.h
    src/shell/documentactions.cpp         # the document's life: New / Open / Save, the close gate, the title, the scene-keeping restart
    src/shell/documentactions.h
    src/shell/recentprojectsmenu.cpp      # File → Open Recent: the recent projects, listed afresh each time the submenu opens
    src/shell/recentprojectsmenu.h
    src/shell/splashoverlay.cpp
    src/shell/splashoverlay.h
    src/shell/apptheme.cpp                # AppTheme::install: icon, Fusion proxy style, QSS modules, menu shadows
    src/shell/apptheme.h
    src/shell/appproxystyle.h
    src/shell/devlevers.cpp               # the developer levers that take a picture of a window and exit (manual, license, What's New)
    src/shell/devlevers.h
    src/shell/consoleattach.cpp           # Windows: a windowed program's stdout / stderr on the terminal that started it
    src/shell/consoleattach.h
    src/help/helpwindow.cpp               # Help -> User Manual (F1): contents tree + page browser + search
    src/help/helpwindow.h
    src/help/helpmanual.cpp               # the manual's manifest, embedded Markdown pages and page styling
    src/help/helpmanual.h
    src/help/supportdialog.cpp            # Help -> Support: community links and the manual's Troubleshooting page
    src/help/supportdialog.h
    src/help/whatsnewdialog.cpp           # "What's New in x.y.z": the version's release notes, once per version at startup
    src/help/whatsnewdialog.h
    src/help/licensenotice.cpp            # Help -> License: the copyright, license and trademark notices (AGPL "Appropriate Legal Notices")
    src/help/licensenotice.h

    # --- Asset Manager (and the Materials Library: the same widget, built twice) ---
    src/assets/assetmanagerwidget.cpp
    src/assets/assetmanagerwidget.h
    src/assets/assetmanagerwidget_tree.cpp  # the same class, a second TU: the tree (build/refresh, search, navigation)
    src/assets/assetmanagerwidget_menus.cpp # … a third: the tree/grid context menus
    src/assets/assetmanagerwidget_files.cpp # … a fourth: an asset's file operations and packages (assetstore.h)
    src/assets/assetmanagerscope.cpp      # what one instance browses: the Asset Manager / the Materials Library
    src/assets/assetmanagerscope.h
    src/assets/assetnodeids.h             # node-id / grid-role vocabulary (header-only)
    src/assets/assetfolderproxymodel.cpp  # tree proxy: folder hit icons + collection drag-reparent
    src/assets/assetfolderproxymodel.h
    src/assets/assettreeview.cpp          # the tree view: QSS separator color, drop highlight, spring-loading
    src/assets/assettreeview.h
    src/assets/assettreedelegate.cpp      # tree row painting
    src/assets/assettreedelegate.h
    src/assets/assetgriddelegate.cpp      # thumbnail grid cell painting
    src/assets/assetgriddelegate.h
    src/assets/customtooltip.cpp          # the grid's floating rich-text tooltip
    src/assets/customtooltip.h
    src/assets/assetpaths.h               # the module's path, filter and picture rules (header-only)
    src/assets/assetscan.cpp              # filesystem scanning: asset/thumbnail pairing, folder hit classification
    src/assets/assetscan.h
    src/assets/assetstore.cpp             # where a saved asset's files live: the texture store beside the asset
    src/assets/assetstore.h
    src/assets/assetstore_detail.h        # (private to the store's three implementation files)
    src/assets/assetfileops.cpp           # … its file operations: rename, duplicate, move, delete
    src/assets/assetfileops.h
    src/assets/assetpackage.cpp           # … and packages: assets and folders as a .zip
    src/assets/assetpackage.h
    src/assets/assetscriptlink.cpp        # a content-library script (.dsa) read as the folder / file / page it links to
    src/assets/assetscriptlink.h
    src/assets/assetdb.cpp                # every Collections/Favorites SQL statement
    src/assets/assetdb.h
    src/assets/assetthumbnailloader.cpp   # off-thread thumbnail decode + the gradient canvas
    src/assets/assetthumbnailloader.h
    src/assets/assetgriddragcontroller.cpp # the hand-rolled grid drag (reorder / drop onto the tree)
    src/assets/assetgriddragcontroller.h
    src/assets/assetbreadcrumblabel.cpp   # the grid title: clickable breadcrumb / plain virtual title
    src/assets/assetbreadcrumblabel.h
    src/assets/assetlibraryprompt.cpp     # "Add Asset Folder": the one dialog flow that registers a library
    src/assets/assetlibraryprompt.h

    # --- Shared custom widgets (app-standard controls, reusable across panels) ---
    src/widgets/dragnumberbox.cpp         # scrub field: drag to change, click to type
    src/widgets/dragnumberbox.h
    src/widgets/menupickerbutton.cpp      # push button + exclusive QMenu (the app's "dropdown")
    src/widgets/menupickerbutton.h
    src/widgets/segmentedbuttons.cpp      # a few choices side by side, one lit (Solid | Linear | Radial)
    src/widgets/segmentedbuttons.h
    src/widgets/gradientbar.cpp           # a two-stop gradient: drag a stop, click it for its color
    src/widgets/gradientbar.h
    src/widgets/angledial.cpp             # an angle as a dial (a gradient's direction)
    src/widgets/angledial.h

    # --- Properties panels (right-docker tabs) ---
    src/properties/environmentpanel.cpp
    src/properties/environmentpanel.h
    src/properties/hdriselector.cpp      # the HDRI picker (button + thumbnail menu) the panel hosts
    src/properties/hdriselector.h
    src/properties/propertiespanel.cpp   # the Properties tab: the selected object's page (an object, a light, a camera)
    src/properties/propertiespanel.h
    src/properties/objectpanel.cpp       # ... its object page: Transform (place, turn, scale) and Dimensions
    src/properties/objectpanel.h
    src/properties/jointpanel.cpp        # ... its joint page: the selected joint's three rotation dials
    src/properties/jointpanel.h
    src/properties/materialpanel.cpp     # the Materials tab: the selected object's materials as sliders (the core: mirror + edits)
    src/properties/materialpanel.h
    src/properties/materialpanel_build.cpp   # ... its construction: sections, rows, the texture slots' names and places
    src/properties/materialpanel_slots.cpp   # ... its texture slots: thumbnails, their menu and file dialog
    src/properties/materialpanel_files.cpp   # ... its material files: Save (with the icon), Import, apply
    src/outliner/scenepanel.cpp          # THE SCENE PANEL above the side tabs: collections, objects, bones; eye + render switches
    src/outliner/scenepanel.h
    src/outliner/sceneicons.cpp          # ... its icons, drawn (a kind's, the eye, the picture, the branch arrow)
    src/outliner/sceneicons.h
    src/properties/materiallist.cpp      # ... its list of the object's materials: balls, names, eyes, multi-select
    src/properties/materiallist.h
    src/properties/materialthumbbutton.h # the tab's map thumbnail button (image + frame + hover preview)
    src/properties/overlaystack.cpp      # the tab's Overlays section: the zone's overlay stack as cards
    src/properties/overlaystack.h
    src/properties/propertyrows.cpp      # the builders every properties tab shares (scroll column, groups, scrub row, restore button)
    src/properties/propertyrows.h
    src/properties/colorswatch.cpp       # ... and their color row: the swatch button and the live color dialog
    src/properties/colorswatch.h
    src/properties/editbracket.h         # ... and the undo bracket of the tabs that own a settings struct (Environment, Cartoon)
    src/properties/softbodypanel.cpp     # the Soft Body Physics tab: the switches and dials of the breasts, the buttocks, the thighs and the knee / elbow folds
    src/properties/softbodypanel.h
    src/properties/camerapanel.cpp       # the Properties tab's camera page (lens, depth of field, exposure, headlamp)
    src/properties/camerapanel.h
    src/properties/lightspanel.cpp       # the Properties tab's light page (point / spot / area / sun)
    src/properties/lightspanel.h
    src/properties/toonpanel.cpp         # the Cartoon tab: the cartoon renderer's style, shading, lines and paper
    src/properties/toonpanel.h
    src/properties/postpanel.cpp         # the Render window's Post Processing tab: lens effects, bloom, film grain
    src/properties/postpanel.h

    # --- Production rendering (the Render window; the engine itself is a plugin: engines/cycles) ---
    src/render/renderengineapi.h          # THE ENGINE INTERFACE: the plain-data contract with an engine library
    src/render/renderscene.h              # a scene description with what it points at, held for a render
    src/render/renderparts.cpp            # where a render shows each hand and foot (AI Enhance's close-ups)
    src/render/renderparts.h
    src/render/renderenginelibrary.cpp    # finds and loads the engine library (QLibrary)
    src/render/renderenginelibrary.h
    src/render/rendersession.cpp          # one render: start, poll, the image, save
    src/render/rendersession.h
    src/render/splatcomposite.cpp         # a render with Gaussian splats in it: the scene laid into the capture's layers
    src/render/splatcomposite.h
    src/render/renderwindow.cpp           # Render -> Render Image (F12): the window — its parts, the three renders, Save, the keys
    src/render/renderwindow.h
    src/render/renderwindow_status.cpp    # ... and what it says: the status line, the Render button, Compare
    src/render/renderwindow_results.cpp   # ... and the AI Enhance pass's results: the strip, Make 4
    src/render/renderwindow_detail.h      # (private to the window's two files)
    src/render/renderimageview.cpp        # the window's picture area: fitted, or zoomed and panned
    src/render/renderimageview.h
    src/render/rendertabpage.h            # what the window's settings tabs share: a properties column with one label column
    src/render/renderprefs.h              # the render settings' stored values, written only when they change
    src/render/cyclespanel.cpp            # the Cycles tab: Samples, Device, Denoise; the picture's Size and transparency
    src/render/cyclespanel.h
    src/render/enhancepanel.cpp           # the AI Enhance tab: its options, what a pass is run with
    src/render/enhancepanel.h
    src/render/enhancepanel_models.cpp    # ... the Model list, the download, the models folder and page
    src/render/enhancepanel_prompts.cpp   # ... the prompt boxes and the saved prompts
    src/render/enhancepanel_device.cpp    # ... the Device row: where the pass runs, and whether the model fits there
    src/render/enhancepanel_loras.cpp     # ... the LoRA slots
    src/render/enhancepanel_detail.h      # (private to the tab's four files)
    src/render/enhancedownloaddialog.cpp  # an AI Enhance model's first-use download (what, how big, licenses, from where)
    src/render/enhancedownloaddialog.h
    src/render/enhance/enhanceprotocol.h  # THE AI ENHANCE PROTOCOL: what the application and the enhance helper say
    src/render/enhance/enhancebackend.h   # the AI Enhance pass's interface, and the job it is given
    src/render/enhance/enhancehelperprocess.cpp # one running helper: its process, its lines, its log
    src/render/enhance/enhancehelperprocess.h
    src/render/enhance/localenhancebackend.cpp # ... made by the helper process engines/enhance (started, kept, killed)
    src/render/enhance/localenhancebackend.h
    src/render/enhance/enhancememory.cpp  # the devices, the memory a pass needs, the cap that fits it to a card
    src/render/enhance/enhancememory.h
    src/render/enhance/civitailinks.cpp   # the AI Enhance tab's Civitai pages: models it can run, LoRAs for the model chosen
    src/render/enhance/civitailinks.h
    src/render/enhance/enhancemodels.cpp  # the models as data: a manifest, the families' settings, a model's override
    src/render/enhance/enhancemodels.h
    src/render/enhance/enhancemodelstore.cpp # which models this machine has, and which can run (folders, probe cache)
    src/render/enhance/enhancemodelstore.h
    src/render/enhance/enhanceprober.cpp  # asks a helper of its own what the user's model files are
    src/render/enhance/enhanceprober.h
    src/render/enhance/enhancedownloader.cpp # a standard model's files: resumable, checked by SHA-256 (Qt Network)
    src/render/enhance/enhancedownloader.h
    src/render/enhance/exposurekeep.cpp   # the enhanced picture given the render's tone back (a guided filter)
    src/render/enhance/exposurekeep.h
    src/render/enhance/enhanceservice.cpp # the process's store, shared helper (whose job it runs) and downloader
    src/render/enhance/enhanceservice.h
    src/render/enhance/enhanceservice_app.cpp # ... and the application's model folders (library, Preferences)
    src/render/enhance/enhancestage.cpp   # one render's pass: the run, its close-ups, compare, what is shown
    src/render/enhance/enhancestage.h
    src/render/enhance/enhancetiles.cpp   # ... a large render in tiles of the model's size: the layout, the blend
    src/render/enhance/enhancetiles.h
    src/render/monitorpanel.cpp           # the Performance tab: the computer while it renders, as graphs
    src/render/monitorpanel.h
    src/render/monitor/resourcesample.h   # THE MONITOR'S DATA: one reading, the cards, the readings kept
    src/render/monitor/resourcecounters.cpp # what the readers do with the system's text (counter names, /proc)
    src/render/monitor/resourcecounters.h
    src/render/monitor/resourcereader.h   # who reads the computer: the interface (the platform's reader: below)
    src/render/monitor/nvmlreader.cpp     # an NVIDIA card's own numbers, by its driver's library if it is there
    src/render/monitor/nvmlreader.h
    src/render/monitor/resourcesampler.cpp # a reading a second on a thread of its own, the last half hour kept
    src/render/monitor/resourcesampler.h
    src/render/monitor/resourcegraph.cpp  # one graph, painted (no chart library)
    src/render/monitor/resourcegraph.h
    ${POSESTUDIO_MONITOR_READER}          # the platform's reader (chosen above the source list)

    # --- 3D Viewport (Vulkan) ---
    # Qt-facing layer (the only viewport files that touch Qt):
    src/viewport/viewportwidget.cpp
    src/viewport/viewportwidget.h
    src/viewport/viewportwidget_testhooks.cpp # its side of the scripted in-app test: `ui`, `uishot`, `app`, `windowsize`
    src/viewport/viewportstrip.cpp        # the floating top-right control strip (pickers, buttons, badge)
    src/viewport/viewportstrip.h
    src/viewport/jointmodebadge.cpp       # the strip's "the mouse is turning Bend / Side-Side / Twist" badge
    src/viewport/jointmodebadge.h
    src/viewport/jointmodalinput.cpp      # the joint mouse mode's input wherever in the app it lands
    src/viewport/jointmodalinput.h
    src/viewport/vulkanwindow.cpp         # VulkanWindow lifecycle (one class, many TUs - see vulkanwindow.h for the map)
    src/viewport/vulkanwindow.h
    src/viewport/projectstate.cpp      # the .pss document's runtime state (path + dirty, change signal)
    src/viewport/projectstate.h
    src/viewport/vulkanwindow_environment.cpp # the HDRI: default path, off-thread IBL bake, lighting dials
    src/viewport/vulkanwindow_input.cpp   # mouse/wheel/key routing + the object context menu
    src/viewport/vulkanwindow_camera.cpp  # the views: Perspective, the six flat views, a scene camera; each remembers where it stands
    src/viewport/vulkanwindow_cameras.cpp # the scene cameras: the list as an undoable edit, navigation through one, the scripts' `camera`
    src/viewport/vulkanwindow_create.cpp  # the Create menu: a primitive or a null made in the scene (and made again by a project)
    src/viewport/vulkanwindow_outline.cpp # the scene outline: collections, names, order and visibility of every object (the Scene panel's side)
    src/viewport/vulkanwindow_ik.cpp      # the FBIK drag loop, the ground fall
    src/viewport/vulkanwindow_pose.cpp    # pose utilities, pins, pose files, delete, the dials + mouse mode
    src/viewport/vulkanwindow_undo.cpp    # the undo / redo stack: every kind of edit applied (swapUndoEntry)
    src/viewport/vulkanwindow_models.cpp  # a model deleted as an undo step (kept alive by its entry), and destroyed (eraseModel)
    src/viewport/vulkanwindow_project.cpp # the document: File -> New, the .pss project saved and opened
    src/viewport/vulkanwindow_hair.cpp # a hair wearable fitted onto the figure being posed, and taken off
    src/viewport/vulkanwindow_materials.cpp # the Materials tab's side: the view, the edit bracket, the texture slots (decode + bake + upload)
    src/viewport/vulkanwindow_render.cpp  # the scene captured for a render engine (captureRenderScene)
    src/viewport/vulkanwindow_materialfile.cpp # a material saved (.psm), its ball icon rendered, a saved one applied
    src/viewport/vulkanwindow_materialpreset.cpp # a .duf material preset (an object's named surfaces) put on the scene: each surface on its zone, one undo step
    src/viewport/vulkanwindow_lights.cpp  # the light objects: the list as an undoable edit, a marker's drag
    src/viewport/vulkanwindow_traced.cpp  # the Rendered mode: the render engine's picture kept in step with the scene
    src/viewport/vulkanwindow_toon.cpp    # the cartoon renderer: its settings as an undoable edit, a Cartoon render
    src/viewport/vulkanwindow_post.cpp    # the post processing: its settings as an undoable edit, the picture's look pushed
    src/viewport/vulkanwindow_backdrop.cpp # the image backdrop: its picture, decoded off the GUI thread, its undo entry
    src/viewport/rendersnapshot.h         # that capture: the description and the storage behind it
    src/viewport/vulkanwindow_bench.cpp   # POSESTUDIO_IK_PERF / _BENCH diagnostics
    src/viewport/vulkanwindow_vr.cpp      # VR Mode: the OpenXR session's lifecycle, wait thread, stereo frame
    # The OpenXR layer (Qt-free: OpenXR + Vulkan + GLM): the headset found at startup, the session
    # and its swapchains, the eye/placement math. rendering/ never includes these.
    src/viewport/vr/openxrsystem.cpp
    src/viewport/vr/openxrsystem.h
    src/viewport/vr/openxrsession.cpp
    src/viewport/vr/openxrsession.h
    src/viewport/vr/openxrinput.cpp     # the controllers: actions, bindings, sticks/trigger/buttons, aim poses, haptics
    src/viewport/vr/openxrinput.h
    src/viewport/vr/vrmath.cpp
    src/viewport/vr/vrmath.h
    src/viewport/ikdiagnostics.h          # the diagnostics state (null unless enabled)
    src/viewport/vulkanwindow_script.cpp  # POSESTUDIO_IK_SCRIPT: the scripted in-app posing test (the loader, the step driver)
    src/viewport/vulkanwindow_script_commands.cpp # ... what each script command does, by family
    src/viewport/vulkanwindow_script_metrics.cpp  # ... the metrics `expect` asserts on, and `report`
    src/viewport/vulkanwindow_script_detail.h     # ... what those three share (private to them)
    src/viewport/parkedmodels.h                   # the models a delete keeps alive for Undo (vulkanwindow_models.cpp)
    src/viewport/ikscript.h               # its state (null unless enabled)
    src/viewport/viewpreset.h             # the named camera views (strip <-> window vocabulary)
    src/viewport/renderwindowrequest.h    # what the Render window is wanted for (viewport -> shell)
    src/viewport/modelimportservice.cpp   # an import's orchestration: parse -> texture decode -> bakes -> GPU upload
    src/viewport/modelimportservice.h
    src/viewport/texturedecode.cpp        # the texture decode layer: QImage decodes, the derived maps, the gutter fill
    src/viewport/texturedecode.h
    src/viewport/importprogress.cpp       # an import's modal progress dialog and phase clock (the four import services)
    src/viewport/importprogress.h
    src/viewport/figureimportservice.cpp  # figure analogue: figure -> ModelData -> decode -> upload
    src/viewport/figureimportservice.h
    src/viewport/environmentsource.cpp    # decodes .hdr (stb) and .exr (tinyexr) panoramas -> EnvironmentImage (codec layer)
    src/viewport/environmentsource.h
    src/viewport/import/texturegutters.cpp # UV-island gutter dilation (kills mip-bleed seam lines)
    src/viewport/import/texturegutters.h
    src/viewport/import/aobaker.cpp        # per-vertex ambient-occlusion bake (BVH hemisphere rays)
    src/viewport/import/aobaker.h
    src/viewport/import/opacitymask.cpp    # an opacity mask: a shape (cut, blocks light) or a gradient (blended)
    src/viewport/import/opacitymask.h
    src/viewport/import/tangentgen.cpp     # per-vertex UV tangent generation (Lengyel)
    src/viewport/import/tangentgen.h
    src/viewport/import/smoothnormals.cpp  # THE SMOOTHING BY ANGLE: shading normals computed from the faces
    src/viewport/import/smoothnormals.h
    src/viewport/stb_impl.cpp             # single TU that compiles stb_image's implementation
    src/viewport/tinyexr_impl.cpp         # single TU that compiles tinyexr's implementation
    # Layer-free utilities (pure std) shared by rendering/, scene/, import/ and the services:
    src/viewport/util/bloompasses.h       # a bloom's blur passes for a radius, and its width in a tall picture (std-only)
    src/viewport/util/parallelfor.h       # index-parallel loop for CPU bakes (IBL prefilter, corrective subdivision), over the process's one pool of worker threads
    src/viewport/util/colorcurves.h       # the sRGB curve both ways and the ACES tonemap fit, once
    src/viewport/util/asciilower.h        # ASCII lower-casing (file extensions and names)
    src/viewport/util/smoothstep.h        # smooth01: the CPU side's smoothstep, with its step for a ramp of no width
    src/viewport/util/envlever.h          # envOr / envNonEmptyOr / envIntOr / envSet: how an IK_* / POSESTUDIO_* lever is read
    src/viewport/util/gzipheader.h        # readGzipHeader: the gzip container's header, walked once for the three readers that inflate
    src/viewport/util/knotspline.h        # evalKnotSpline: a driver formula's spline, for the pose correctives (float) and the import's morph walk (double)
    # Rendering core (pure Vulkan + std + GLM, no Qt):
    src/viewport/rendering/vulkancommon.h
    src/viewport/rendering/vulkanhandles.h  # move-only RAII owners for raw device handles
    src/viewport/rendering/descriptorutil.h # one-call descriptor layout/pool/set/write helpers
    src/viewport/rendering/attachmentimage.cpp # RAII 2D attachment image + view, layout-barrier helpers
    src/viewport/rendering/attachmentimage.h
    src/viewport/rendering/renderpassbuilder.cpp # single-subpass render-pass builder + the sync contracts
    src/viewport/rendering/renderpassbuilder.h
    src/viewport/rendering/fullscreenpass.h # what every fullscreen pass is: the viewport, "one pass = one triangle", a color target
    src/viewport/rendering/samplercache.cpp # shared device-lifetime samplers keyed by parameters
    src/viewport/rendering/samplercache.h
    src/viewport/rendering/shaderlibrary.cpp # SPIR-V loading by name + the one in-code shader list
    src/viewport/rendering/shaderlibrary.h
    src/viewport/rendering/ibldata.h        # the CPU-baked IBL products the GPU layer uploads
    src/viewport/rendering/vreyeview.h      # a VR eye's view + projection — the one VR type the core knows
    src/viewport/rendering/vulkancontext.cpp
    src/viewport/rendering/vulkancontext.h
    src/viewport/rendering/vulkanswapchain.cpp
    src/viewport/rendering/vulkanswapchain.h
    src/viewport/rendering/vulkanpipeline.cpp
    src/viewport/rendering/vulkanpipeline.h
    src/viewport/rendering/vulkanbuffer.cpp
    src/viewport/rendering/vulkanbuffer.h
    src/viewport/rendering/vulkanimage.cpp
    src/viewport/rendering/vulkanimage.h
    src/viewport/rendering/iblmaps.cpp    # GPU prefiltered-specular cubemap + BRDF LUT (IBL set 3)
    src/viewport/rendering/iblmaps.h
    src/viewport/rendering/shadowmap.cpp  # key-light depth-only shadow map (set 3 binding 2)
    src/viewport/rendering/shadowmap.h
    src/viewport/rendering/hdrtarget.cpp  # offscreen HDR scene target (linear RGBA16F + MSAA)
    src/viewport/rendering/hdrtarget.h
    src/viewport/rendering/outlinemask.cpp # selection-outline coverage mask (the selected model's silhouette)
    src/viewport/rendering/outlinemask.h
    src/viewport/rendering/postprocess.cpp # SSS blur + bloom chain + the tonemapping composite (+ the selection outline)
    src/viewport/rendering/postprocess.h
    src/viewport/rendering/toonlines.cpp   # the cartoon renderer's line passes (found in the scene pass's record, laid over its color)
    src/viewport/rendering/toonlines.h
    src/viewport/rendering/depthresolve.cpp # VR Mode's depth resolve: an eye's MSAA depth into the headset's depth image
    src/viewport/rendering/depthresolve.h
    src/viewport/rendering/tracedview.cpp   # the Rendered mode's path-traced picture as a texture + its draw
    src/viewport/rendering/tracedview.h
    src/viewport/rendering/gpuframetimer.cpp # GPU time of a frame and of its splat draws (timestamp queries)
    src/viewport/rendering/gpuframetimer.h
    src/viewport/rendering/selectionstyle.h # the selection outline's and the joint highlight's color + opacity (Preferences → Selection)
    src/viewport/rendering/viewportcolors.h # the viewport's background color, shared with the render export
    src/viewport/rendering/vulkancommands.cpp
    src/viewport/rendering/vulkancommands.h
    src/viewport/rendering/vulkanrenderer.cpp           # the renderer: construction, the frame loop, the frame graph
    src/viewport/rendering/vulkanrenderer_vr.cpp        # ... VR Mode: the eye chain and the stereo frame
    src/viewport/rendering/vulkanrenderer_offscreen.cpp # ... the offscreen renders: splat layers, a Cartoon render
    src/viewport/rendering/vulkanrenderer_detail.h      # ... what the three share (private)
    src/viewport/rendering/vulkanrenderer.h
    src/viewport/rendering/vma_impl.cpp
    # Model import (format-neutral IR + one importer per format; pure std + Vulkan + GLM, no Qt).
    # Add a format by dropping import/<fmt>/ and registering it in importerregistry.cpp.
    src/viewport/import/vertex.h
    src/viewport/import/modeldata.h
    src/viewport/import/decodedimage.h     # a decoded RGBA8 image (what handles images alone includes this, not the model IR)
    src/viewport/import/meshimporter.h
    src/viewport/import/meshrepair.cpp     # what any reader does to an incomplete mesh (missing normals)
    src/viewport/import/meshrepair.h
    src/viewport/import/texturefinder.cpp  # the search for the file a model's texture reference means (every reader's)
    src/viewport/import/texturefinder.h
    src/viewport/import/materialfill.h     # the material steps several readers take alike (emission, the spec/gloss scalars)
    # The rigged-character readers (FBX, glTF / GLB, USD): each a file -> the skinned ModelData +
    # its raw skeleton; what they share lives in import/rigged/ — while reading (which nodes are
    # bones and in what order, a vertex's four influences) and after (units, the facing / centre /
    # floor step, the skinning mode, the import summary); the conformer gives the skeleton its anatomy.
    src/viewport/import/rigged/riggedskeleton.cpp
    src/viewport/import/rigged/riggedskeleton.h
    src/viewport/import/rigged/riggedimport.cpp
    src/viewport/import/rigged/riggedimport.h
    src/viewport/import/fbx/fbxfigureimporter.cpp   # the FBX figure reader (ufbx): the file's steps
    src/viewport/import/fbx/fbxfigureimporter.h
    src/viewport/import/fbx/fbxmaterial.cpp         # ... an FBX material into the canonical one
    src/viewport/import/fbx/fbxmaterial.h
    src/viewport/import/fbx/fbxdetail.h             # ... what the two share of ufbx's types
    src/viewport/import/gltf/gltffigureimporter.cpp # the glTF / GLB / VRM figure reader (cgltf): the file's steps
    src/viewport/import/gltf/gltffigureimporter.h
    src/viewport/import/gltf/gltfaccess.cpp         # ... its bounds checks and safe reads of the file's data
    src/viewport/import/gltf/gltfaccess.h
    src/viewport/import/gltf/gltfimages.cpp         # ... where a texture's image comes from (embedded, data URI, file)
    src/viewport/import/gltf/gltfimages.h
    src/viewport/import/gltf/gltfmaterial.cpp       # ... a glTF material into the canonical one
    src/viewport/import/gltf/gltfmaterial.h
    src/viewport/import/gltf/vrmhumanoid.cpp        # ... a VRM avatar's humanoid map
    src/viewport/import/gltf/vrmhumanoid.h
    src/viewport/import/gltf/cgltf_impl.cpp         # the single CGLTF_IMPLEMENTATION TU
    src/viewport/import/usd/usdfigureimporter.cpp   # the USD / USDZ figure reader (LightUSD + its render-scene layer): the file's steps
    src/viewport/import/usd/usdfigureimporter.h
    src/viewport/import/usd/usdmaterial.cpp         # ... a USD file's textures, and a material into the canonical one
    src/viewport/import/usd/usdmaterial.h
    src/viewport/import/splat/splatimporter.cpp     # GAUSSIAN SPLATS: the .ply / .splat / .spz reader
    src/viewport/import/splat/splatimporter.h
    src/viewport/import/splat/gzipinflate.cpp       # ... an .spz's gzip stream, inflated as far as its header says and no further
    src/viewport/import/splat/gzipinflate.h
    src/viewport/splatimportservice.cpp             # the Qt-facing splat import (reader, progress, upload)
    src/viewport/splatimportservice.h
    src/viewport/scene/splatcloud.cpp               # the splats on the GPU: the upload and the draw
    src/viewport/scene/splatcloud_sort.cpp          #   … the far-first draw order and its worker thread
    src/viewport/scene/splatcloud_pick.cpp          #   … the CPU pick (a click on a capture)
    src/viewport/scene/splatcloud_detail.h          #   … what those share (private to the three)
    src/viewport/scene/splatcloud.h
    src/viewport/scene/ik/rigconformer.cpp          # the rig standard's conformer: frames, orders and limits per role
    src/viewport/scene/ik/rigconformer.h
    src/viewport/riggedimportservice.cpp            # the Qt-facing rigged-character import (reader by extension, conform, upload)
    src/viewport/riggedimportservice.h
    src/viewport/import/importerregistry.cpp
    src/viewport/import/importerregistry.h
    src/viewport/import/obj/objimporter.cpp   # single TINYOBJLOADER_IMPLEMENTATION TU
    src/viewport/import/obj/objimporter.h
    src/viewport/import/specgloss.cpp         # the specular / glossiness -> metallic / roughness conversion every importer applies
    src/viewport/import/specgloss.h
    # (The native figure importer, import/figure/, is the library posestudio_figureimport: see
    # [ SHARED LIBRARIES ] above.)
    # Scene:
    src/viewport/scene/ray.h             # the world-space picking ray (camera + models share it)
    src/viewport/scene/camera.cpp
    src/viewport/scene/camera.h
    src/viewport/scene/cameraubo.cpp     # the set-0 camera/lighting UBO block + its per-frame fill
    src/viewport/scene/cameraubo.h
    src/viewport/scene/environment.cpp   # procedural studio env + IBL bakes (SH, prefilter, BRDF LUT)
    src/viewport/scene/environment.h
    src/viewport/scene/lightingsettings.h # live lighting dials shared with the Environment panel
    src/viewport/scene/toonsettings.cpp  # THE CARTOON RENDERER's settings: the field tables, the styles, the ranges
    src/viewport/scene/toonsettings.h
    src/viewport/scene/toonmap.cpp       # THE CARTOON MAP: a base color map repainted in flat areas with sharp borders (what the Cartoon Level shows of a texture)
    src/viewport/scene/toonmap.h
    src/viewport/scene/toonmap_detail.h  # ... what its four translation units share (private): the working image, the passes' declarations
    src/viewport/scene/toonmapfilter.cpp # ... THE FILTER: the edge-avoiding smoothing, the border sharpening
    src/viewport/scene/toonmaptone.cpp   # ... the local tone (a map's upper envelope) and Bold Features
    src/viewport/scene/toonmapeye.cpp    # ... an eye's map: its paper made white, a few flat colors, the irises with pupil, rim and catchlight
    src/viewport/scene/grid.cpp
    src/viewport/scene/backdropimage.cpp # THE IMAGE BACKDROP: placement, adjustments, blur, a render's plate (Qt-free)
    src/viewport/scene/backdroplayer.cpp # … and its texture and draw, first in the HDR scene pass
    src/viewport/scene/grid.h
    src/viewport/scene/textureuploadcache.cpp # per-model dedup of texture uploads (shared atlases)
    src/viewport/scene/textureuploadcache.h
    src/viewport/scene/mesh.cpp          # one material group: buffers, material set, draw
    src/viewport/scene/mesh.h
    src/viewport/scene/importedmaterial.cpp # a zone's material as the import hands it over (the Mesh's and a material preset's one reading)
    src/viewport/scene/importedmaterial.h
    src/viewport/scene/correctiveset.cpp # a model's GPU-blended pose correctives (delta table + weights)
    src/viewport/scene/breastdent.cpp    # THE DENT: a limb's impression in a breast's drawn skin (read against the limbs' skin, drawn as a corrective)
    src/viewport/scene/correctiveset.h
    src/viewport/scene/groundsampler.cpp # the ground button's posed lowest-point scan
    src/viewport/scene/groundsampler.h
    src/viewport/scene/model.cpp         # one imported model: meshes + armature + per-frame pose data
    src/viewport/scene/model.h
    src/viewport/scene/modelmaterials.cpp # ... its Materials-tab side: the zones' materials, texture slots, overlays, smoothing, cartoon maps
    src/viewport/scene/zoneclass.cpp     # ... what each zone is to the cartoon renderer, by its name (an eye's surface and part, lips, lashes, a brow)
    src/viewport/scene/zoneclass.h
    src/viewport/scene/softbodyfields.cpp # ... its vertices for the armature at import: the body mesh sample, the soft-body delta fields
    src/viewport/scene/softbodyfields.h
    src/viewport/scene/modelhair.cpp     # ... THE HAIR, its side: the card zones found, the hair built and handed to the armature, each hair vertex bound
    src/viewport/scene/modelhair.h
    src/viewport/scene/modelbake.cpp     # Model::bakePosedMesh: the vertex stage on the CPU, for a render engine
    src/viewport/scene/cpuskinning.h     # ... the skinning of one vertex on the CPU (skinning.glsl's arithmetic), shared with the fold contact's bake
    src/viewport/scene/foldcontact.cpp   # FOLD CONTACT: two skins pressed flat against each other where a limb folds, their flesh spread at the sides (the geometry of one fold in one pose)
    src/viewport/scene/foldcontact.h
    src/viewport/scene/foldcontact_detail.h   # ... what the solver's three translation units share (private): the lattice, the fields, one solve's state
    src/viewport/scene/foldcontactlattice.cpp # ... the lattice toolkit: a segment's skin rasterized into height fields, the 2D field operations
    src/viewport/scene/foldcontactshading.cpp # ... how the moved skin is lit: normals turned with the swell, the crease's contact shadow
    src/viewport/scene/foldcontactfields.cpp # ... the Model's side: each knee and elbow sampled through its angles at import, one delta field a rung
    src/viewport/scene/foldcontactfields.h
    src/viewport/scene/posedmesh.h       # … and what it fills
    src/viewport/scene/meshdisplace.cpp  # DISPLACEMENT: a posed mesh subdivided and moved by its displacement map, for a render
    src/viewport/scene/meshdisplace.h
    src/viewport/scene/uvtransform.h     # a material's UV transform on the CPU (displacement, the built-in material ball)
    src/viewport/scene/lengthunits.cpp   # a length shown and typed in metric, imperial or PoseStudio units (the Dimensions group)
    src/viewport/scene/lengthunits.h
    src/viewport/scene/primitives.cpp    # THE PRIMITIVES: the Create menu's shapes (cube … cyclorama) as model data
    src/viewport/scene/primitives.h
    src/viewport/scene/scenecamera.h     # a scene camera (placement, lens, depth of field, exposure) and its shared rules
    src/viewport/scene/headlamp.h        # THE HEADLAMP: what a camera's headlamp lights the scene with now (header-only)
    src/viewport/scene/colortemperature.h # a light's color temperature: the black body's color, neutral at 5500 K (header-only)
    src/viewport/scene/cameralook.cpp    # THE CAMERA'S LOOK: white balance and lens effects on a finished picture (Qt-free)
    src/viewport/scene/cameralook.h
    src/viewport/scene/postsettings.h    # THE POST PROCESSING's settings: color, grading, lens effects, bloom, enhancement, grain (header-only)
    src/viewport/scene/colorlut.cpp      # a color grading LUT: the .cube reader, the lookup, the cache (Qt-free)
    src/viewport/scene/colorlut.h
    src/viewport/scene/scenelight.h      # a light object (point / spot / area / sun) and its shared rules
    src/viewport/scene/renderexport.cpp  # material / camera / lighting translated for a render engine
    src/viewport/scene/renderexport.h
    src/viewport/scene/bonepicker.cpp    # screen-space joint / bone-body picking across figures
    src/viewport/scene/bonepicker.h
    src/viewport/scene/posefile.cpp      # the plain-text .pose file reader/writer
    src/viewport/scene/posefile.h
    src/viewport/scene/projectfile.cpp   # the versioned-JSON .pss project file reader/writer (nlohmann)
    src/viewport/scene/projectfile.h
    src/viewport/scene/textfile.h        # ... how the two codecs open and save a file: a UTF-8 path, a save in one step or not at all
    src/viewport/scene/materialjson.cpp  # a material as JSON: the one codec of the project's zones and the .psm file
    src/viewport/scene/materialjson.h
    src/viewport/scene/materialfile.cpp  # the .psm material file (a saved material: values + maps), as text
    src/viewport/scene/materialfile.h
    src/viewport/scene/materialxfile.cpp # a MaterialX document (.mtlx) read as materials: values + image files
    src/viewport/scene/materialxfile.h
    src/viewport/scene/materialxml.cpp   # ... the small XML reader it reads a document into a tree with
    src/viewport/scene/materialxml.h
    src/viewport/scene/shaderpresetfile.cpp # a content library's shader preset (.duf) read as a material: values + map URIs
    src/viewport/scene/shaderpresetfile.h
    src/viewport/scene/materialpresetfile.cpp # a content library's MATERIAL preset (.duf): every named surface of an object, per zone
    src/viewport/scene/materialpresetfile.h
    src/viewport/scene/materialball.cpp  # the ball a saved material is pictured on: its mesh, and the built-in ball shader
    src/viewport/scene/materialball.h
    # (The Armature, scene/armature*.cpp, and scene/ik/ are the library posestudio_ik: see
    # [ SHARED LIBRARIES ] above. Only the rig conformer, listed with the importers, is here.)
    src/viewport/scene/materialparams.h     # the Materials tab's per-zone values and view (plain data)
    src/viewport/scene/materialparams.cpp   # ... its name tables, field setters, comparisons and the hold to its ranges
    src/viewport/scene/materialrange.h      # ... hold(): one value held to its range (shared with the overlay's)
    src/viewport/scene/materialoverlay.h    # a zone's overlays: tattoos, bruises, makeup layered over its maps (plain data)
    src/viewport/scene/materialoverlay.cpp  # ... their name tables and field setters, and what decides a slot's composite
    src/viewport/scene/overlaycompositor.cpp # ... composited into the images the zone's slots bind
    src/viewport/scene/overlaycompositor.h
    src/viewport/scene/shadowpass.cpp    # the key light's depth-only pass: map, pipeline, frustum fit
    src/viewport/scene/shadowpass.h
    src/viewport/scene/outlinepass.cpp   # the selection-outline mask pass
    src/viewport/scene/outlinepass.h
    src/viewport/scene/vertexlayout.h    # how the pipelines read a Vertex: the vertex-input binding + attributes (import/vertex.h stays plain data)
    src/viewport/scene/lineoverlay.cpp   # skeleton / pin markers / ortho floor line (one line draw)
    src/viewport/scene/lineoverlay.h
    src/viewport/scene/scenepipelines.cpp # the shared layouts, camera/IBL sets, fallbacks, mesh pipelines
    src/viewport/scene/scenepipelines.h
    src/viewport/scene/scene.cpp         # orchestration: construction, models, the record sequence
    src/viewport/scene/scenepicking.cpp  # Scene's CPU picking: lights, models, joints, and the selection a pick makes
    src/viewport/scene/sceneposing.cpp   # Scene's posing forwarders to the active figure
    src/viewport/scene/scenematerials.cpp # the Materials tab's side: the selected object's zones and their materials
    src/viewport/scene/scene.h
    src/viewport/scene/shademode.h # the shader picker's mode table (names + how each mode draws)

    # --- Preferences ---
    src/preferences/preferencesdialog.cpp
    src/preferences/preferencesdialog.h
    src/preferences/preferencespanel.cpp
    src/preferences/preferencespanel.h
    src/preferences/generalpreferencespanel.cpp
    src/preferences/generalpreferencespanel.h
    src/preferences/vrpreferencespanel.cpp  # VR support toggle, headset status, render scale
    src/preferences/vrpreferencespanel.h
    src/preferences/selectionpreferencespanel.cpp # the selection outline's and the joint highlight's color + opacity
    src/preferences/selectionpreferencespanel.h
    src/preferences/assetspreferencespanel.cpp
    src/preferences/assetspreferencespanel.h
    src/preferences/placeholderpreferencespanel.cpp # one class for every not-yet-built tab (Interface/Input/Navigation/System)
    src/preferences/placeholderpreferencespanel.h
    src/preferences/factoryresetpreferencespanel.cpp
    src/preferences/factoryresetpreferencespanel.h

    # --- Data Layer & Storage ---
    src/core/database.cpp
    src/core/database.h
    src/core/assetlibraries.cpp           # the one reader/writer of the AssetLibraries table
    src/core/assetlibraries.h
    src/core/builtinlibrary.cpp           # where the built-in library (the stock content, "Built-In") is: installed, or the source tree's resources/assets
    src/core/builtinlibrary.h
    src/core/librarypaths.cpp             # resolves the per-user "My PoseStudio Library" (+ HDRIs/), and lists stock + user content together
    src/core/librarypaths.h
    src/core/figurecontentroots.cpp       # the figure content folders the user has located: the one reader / writer of that preference
    src/core/figurecontentroots.h
    src/core/hiddennames.h                  # THE rule for what a library browser does not show: a name that begins with a dot
    src/core/pathrules.h                    # how two paths are compared: clean form, any case, is-or-under
    src/core/importformats.h                # which extensions take which import route (menu, Asset Manager, command line, viewport)
    src/core/runmode.h                      # what kind of run this is: a person's, a scripted one, a probing one
    src/core/preferencesmanager.cpp
    src/core/preferencesmanager.h
    src/core/filedialogs.cpp              # the File menu's open / save dialogs: remembered folder, extension, no silent overwrite
    src/core/filedialogs.h
    src/core/recentprojects.cpp           # File → Open Recent's list: the one reader / writer of that preference
    src/core/recentprojects.h
    src/core/installping.cpp              # per-launch anonymous install ping (signed; official builds only)
    src/core/installping.h
    src/core/updatecheck.cpp              # startup "newer release on GitHub?" check + Help → Check for Updates
    src/core/updatecheck.h
    src/core/vrsettings.cpp                # VR Mode's preferences + the startup headset report
    src/core/vrsettings.h
    src/core/selectionsettings.cpp         # Preferences → Selection, stored: the two marks' colors and opacities
    src/core/selectionsettings.h
    src/diagnostics/applog.cpp             # the session's log file: Qt's messages and the engine's stderr lines, the crash handlers' setup
    src/diagnostics/applog.h
    src/diagnostics/perflog.cpp            # what took how long: timed operations, frame times, what is running now (std only)
    src/diagnostics/perflog.h
    src/diagnostics/diagplatform.h         # what only the platform can do: crash handlers, the streams, memory (the platform's file: below)
    ${POSESTUDIO_DIAG_PLATFORM}
    src/diagnostics/reportscrub.cpp        # what a report may not say: paths, user and computer names taken out; the fingerprint
    src/diagnostics/reportscrub.h
    src/diagnostics/systeminfo.cpp         # what a report says of the application and the computer
    src/diagnostics/systeminfo.h
    src/diagnostics/errorreporter.cpp      # error reports: made, queued, asked about once, sent signed to posestudio.io; the hang watchdog
    src/diagnostics/errorreporter.h
    
    # --- Embedded Resources ---
    resources/resources.qrc   # Injects images, UI styles, and SQL templates
)

# A WINDOWED PROGRAM on Windows (the GUI subsystem), not a console one. As a console program —
# what add_executable makes unless told otherwise, and what PoseStudio.exe was until 2026-12-01 —
# Windows opened a console window beside the application whenever it was started from Explorer,
# the Start menu or the installer, for its whole run; and closing that window (or Ctrl+C in it)
# ended the process at once, past the unsaved-changes prompt. Qt supplies the WinMain that calls
# our main() (Qt6::Core links its entry point into such a target by itself). What a windowed
# program prints still reaches a terminal it is started from, or a file it is redirected to:
# src/shell/consoleattach.h. (The property means nothing on other platforms; the test tools
# stay console programs.)
set_target_properties(PoseStudio PROPERTIES WIN32_EXECUTABLE ON)

# THE LINKER'S MAP FILE (PoseStudio.map, beside the executable; MSVC, every configuration but
# Debug): which function stands at which offset of the executable. A crash report's stack is
# modules and offsets (PoseStudio.exe+0x1a2b3c: a release executable carries no names), and
# `tools/errors/errors.py show <fingerprint> --map <that build's map>` puts the names beside
# them. The map is the developers': it is NOT packaged (the release workflow stages the
# executable by name and keeps the map as an artifact of its own).
if(MSVC)
    target_link_options(PoseStudio PRIVATE "$<$<NOT:$<CONFIG:Debug>>:/MAP>")
endif()

# ---------------------------------------------------------------------------------------------
# THE USER MANUAL (Help -> User Manual). The pages are plain Markdown in docs/manual/ (readable on
# GitHub as they are) with a manifest, manual.json, for the table of contents; they are embedded
# under qrc:/manual/ here. The folder is GLOBBED, so a new page needs only its .md file and a line
# in manual.json (CONFIGURE_DEPENDS re-checks the glob at build time). CHANGELOG.md rides along as
# changelog.md - the manual's "What's New" page - so the release notes are never a second copy.
# tools/manual/check_manual.py validates the manifest and the links (see the manual-check test).
# ---------------------------------------------------------------------------------------------
file(GLOB_RECURSE POSESTUDIO_MANUAL_FILES CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/docs/manual/*.md"
    "${CMAKE_SOURCE_DIR}/docs/manual/*.json"
    "${CMAKE_SOURCE_DIR}/docs/manual/images/*")
list(FILTER POSESTUDIO_MANUAL_FILES EXCLUDE REGEX "/README\\.md$") # (the folder's own how-to: not a page)
set_source_files_properties("${CMAKE_SOURCE_DIR}/CHANGELOG.md" PROPERTIES QT_RESOURCE_ALIAS "changelog.md")
qt_add_resources(PoseStudio "manual"
    PREFIX "/manual"
    BASE "${CMAKE_SOURCE_DIR}/docs/manual"
    FILES ${POSESTUDIO_MANUAL_FILES} "${CMAKE_SOURCE_DIR}/CHANGELOG.md")

# The Windows executable icon resource (.rc) is understood only by the Windows resource
# compiler. On macOS/Linux (Clang/GCC) CMake has no RC language enabled, so listing it
# unconditionally breaks configuration there — add it only on Windows. The .manifest forces
# the process ANSI code page to UTF-8 (see the comment inside the file): without it, model/
# figure/HDRI imports from folders with non-ASCII characters fail through every narrow-char
# file API. CMake merges it into the executable via mt.exe automatically. The VERSIONINFO
# resource (Explorer's Properties -> Details, Task Manager, AV/SmartScreen heuristics) is a
# configure_file() template so the number is still stamped from project(VERSION) alone: it
# is generated into the build tree and compiled as a second .rc beside the icon's.
if(WIN32)
    # The copyright years: from the first release's year to the build's ("2026", "2026-2027").
    string(TIMESTAMP POSESTUDIO_BUILD_YEAR "%Y")
    set(POSESTUDIO_COPYRIGHT_YEARS "2026")
    if(POSESTUDIO_BUILD_YEAR GREATER 2026)
        set(POSESTUDIO_COPYRIGHT_YEARS "2026-${POSESTUDIO_BUILD_YEAR}")
    endif()
    configure_file(resources/version.rc.in "${CMAKE_CURRENT_BINARY_DIR}/version.rc" @ONLY)
    target_sources(PoseStudio PRIVATE
        resources/PoseStudio.rc                   # Injects the .exe icon
        "${CMAKE_CURRENT_BINARY_DIR}/version.rc"  # VERSIONINFO, stamped from project(VERSION)
        resources/PoseStudio.manifest             # UTF-8 process code page (non-ASCII import paths)
    )
endif()

# ==============================================================================
# [ INCLUDES & LINKING ]
# ==============================================================================

# Tell the compiler where to look for #include "header.h" files. Every source sub-tree is
# on the path so files can include each other by bare name (e.g. "database.h") regardless of
# which folder either file lives in — keeping the component split a pure organizational move
# that needs no #include rewrites. Add a new src/ subfolder here when you create one.
target_include_directories(PoseStudio PRIVATE
    src
    src/core
    src/diagnostics
    src/shell
    src/help
    src/assets
    src/widgets
    src/properties
    src/outliner
    src/render
    src/render/enhance
    src/render/monitor
    src/preferences
    src/viewport
    src/viewport/util
    src/viewport/rendering
    src/viewport/scene
    src/viewport/scene/ik
    src/viewport/scene/hair
    src/viewport/import
    src/viewport/import/obj
    src/viewport/import/figure
    src/viewport/import/fbx
    src/viewport/import/gltf
    src/viewport/import/usd
    src/viewport/import/splat
    src/viewport/import/rigged
    src/viewport/vr
    ${ufbx_SOURCE_DIR}                       # so <ufbx.h> resolves
    ${cgltf_SOURCE_DIR}                      # so <cgltf.h> resolves
    ${lightusd_SOURCE_DIR}/src               # so <lightusd.hh> and <tydra/render-data.hh> resolve
    ${vma_SOURCE_DIR}/include                # so <vk_mem_alloc.h> resolves
    ${tinyobjloader_SOURCE_DIR}             # so <tiny_obj_loader.h> resolves
    ${nlohmann_json_SOURCE_DIR}/single_include # so <nlohmann/json.hpp> resolves
    ${stb_SOURCE_DIR}                        # so <stb_image.h> resolves
    ${tinyexr_SOURCE_DIR}                    # so <tinyexr.h> resolves
    ${openxr_SOURCE_DIR}/include             # so <openxr/openxr.h> resolves (the loader target exports it too)
    # (<glm/...> and <miniz.h> come with posestudio_glm and posestudio_miniz, linked below.)
)

# ufbx's single C source, compiled directly into the target (its own CMake is not run). Marked
# as C by its extension, so MSVC uses the C compiler. A third party's code in a target of ours:
# it keeps the compiler's default warning level (here, and in the import check, which compiles
# it too — a source file's properties hold for every target of this directory).
target_sources(PoseStudio PRIVATE
    ${ufbx_SOURCE_DIR}/ufbx.c
)
posestudio_third_party_sources(${ufbx_SOURCE_DIR}/ufbx.c)

# The project's own code: its warning level and the rest (cmake/CompilerSettings.cmake). The
# third-party include directories listed above become SYSTEM ones by it.
posestudio_own_code(PoseStudio)

# (GLM's Vulkan conventions are not here: they come with posestudio_glm, for every target alike.)
target_compile_definitions(PoseStudio PRIVATE
    # The app's version string (Constants::APP_VERSION, the title bar, the About overlay, the
    # install ping) is stamped from project(... VERSION) above, so a release bumps one number.
    POSESTUDIO_VERSION="${PROJECT_VERSION}"
    # OpenXR's headers only declare the Vulkan graphics binding structs (XrGraphicsBindingVulkanKHR,
    # the KHR_vulkan_enable entry points) under this define — set project-wide so every VR TU
    # agrees, like GLM's conventions.
    XR_USE_GRAPHICS_API_VULKAN
)

# ------------------------------------------------------------------------------
# Anonymous install ping (src/core/installping.h): on every launch the app tells
# posestudio.io that an installation exists (random install ID + version + OS).
# The HMAC key that signs each ping is NOT in the repository: the release
# workflow passes it from a GitHub Actions secret as -DPOSESTUDIO_PING_KEY=...,
# and a build without one (any local build, any fork) compiles an EMPTY key and
# never pings — the server rejects unsigned pings, so there is nothing to send.
# Keep the key to hex characters: it travels through a compile definition.
# The URL is a cache variable too, so a staging endpoint can be built in.
# ------------------------------------------------------------------------------
set(POSESTUDIO_PING_KEY "" CACHE STRING
    "HMAC key that signs the anonymous install ping (official builds only; empty = never pings)")
set(POSESTUDIO_PING_URL "https://www.posestudio.io/ping" CACHE STRING
    "Endpoint the anonymous install ping is sent to")
mark_as_advanced(POSESTUDIO_PING_KEY POSESTUDIO_PING_URL)
# Scoped to the one translation unit that reads them (not target-wide): the key then reaches
# exactly one compiler invocation, and changing it rebuilds one file rather than the whole app.
set_property(SOURCE src/core/installping.cpp APPEND PROPERTY COMPILE_DEFINITIONS
    POSESTUDIO_PING_KEY="${POSESTUDIO_PING_KEY}"
    POSESTUDIO_PING_URL="${POSESTUDIO_PING_URL}"
)
# Error reports (src/diagnostics/errorreporter.h) are signed with the SAME key — one secret, one
# rule: a build without it (any local build, any fork) sends no report either. A local endpoint
# named at run time (POSESTUDIO_REPORT_URL=http://127.0.0.1:…, tools/errors/mock_server.py) is
# the one thing such a build will send to, signed with a key that is no secret.
set(POSESTUDIO_REPORT_URL "https://www.posestudio.io/report" CACHE STRING
    "Endpoint error reports are sent to")
mark_as_advanced(POSESTUDIO_REPORT_URL)
set_property(SOURCE src/diagnostics/errorreporter.cpp APPEND PROPERTY COMPILE_DEFINITIONS
    POSESTUDIO_REPORT_KEY="${POSESTUDIO_PING_KEY}"
    POSESTUDIO_REPORT_URL="${POSESTUDIO_REPORT_URL}"
)

# Link Qt (Gui is now explicit: QWindow/QVulkanInstance live there) and the Vulkan
# loader. Vulkan::Vulkan also carries the SDK's include path for <vulkan/vulkan.h>.
target_link_libraries(PoseStudio PRIVATE
    posestudio_ik               # the IK core: the Armature + scene/ik (shared with the IK harness)
    posestudio_figureimport     # the native figure importer (shared with the figure and script-link checks)
    posestudio_miniz            # miniz: the figure importer's inflate, tinyexr's, the asset packages' .zip
    posestudio_glm              # GLM with the Vulkan conventions
    Qt6::Widgets
    Qt6::Gui
    Qt6::Sql
    Qt6::Concurrent  # off-thread IBL bake on HDRI switches (QtConcurrent::run + QFutureWatcher)
    Qt6::Network     # the anonymous install ping (src/core/installping.*) and the update check (src/core/updatecheck.*)
    Vulkan::Vulkan
    ${POSESTUDIO_OPENXR_TARGET} # the static OpenXR loader (VR Mode, src/viewport/vr/)
    lightusd_static             # the static USD reader (the USD character importer, src/viewport/import/usd/)
    ${POSESTUDIO_MONITOR_LIBRARIES} # what the Monitor's reader asks the system through (Windows: counters, the cards' list)
    ${POSESTUDIO_DIAG_LIBRARIES}    # what the diagnostics' platform file needs (elsewhere than Windows: dladdr)
)

# ==============================================================================
# [ SHIPPED ASSET CONTENT ]
# ==============================================================================

# THE STOCK CONTENT — everything PoseStudio ships for its users to work with — is ONE folder of
# the source tree, resources/assets, with a folder per kind of asset:
#
#     resources/assets/Reflex      the base figures (Reflex is PoseStudio's base character)
#     resources/assets/Materials   the stock materials
#     resources/assets/HDRIs       the stock lighting environments, under where they come
#                                  from (HDRIs/Poly Haven/<Category>/)
#
# "assets" is the folder's name for DEVELOPMENT only. It is the application's built-in asset
# library, which a user knows as "Built-In" — the name it has in the application and
# the folder it is INSTALLED as. It is real, on-disk content (not embedded in the binary via
# resources.qrc: the library browsers read folders through QDir, not Qt's resource filesystem),
# and it is COMMITTED, all of it, like any other source: a pull brings the stock content.
#
# A BUILD DOES NOT COPY IT. It writes one line beside the executable —
# "Built-In.location", the path of resources/assets — and the application browses the source
# folder itself (src/core/builtinlibrary.h says where it looks, in order). So what is put into
# resources/assets is in the running application at once, the content is on disk once, and
# nothing saved into the library from a development build can be lost to the next build (the
# folder beside the executable used to be a mirror, wiped and copied again whenever the target
# linked).
#
# A PACKAGE HAS THE FOLDER ITSELF beside the executable: the release workflow copies
# resources/assets to "<app>/Built-In" (.github/workflows/release.yml) and never the
# location file.
#
# THE INSTALLED FOLDER'S NAME IS SAID ONCE: Constants::BUILTIN_LIBRARY_DIRNAME in src/constants.h.
# It is read from that line here (for the location file's name), and the release workflow reads
# the same line for the folder it stages — so the name is changed in the header and nowhere else.
set(POSESTUDIO_STOCK_CONTENT_DIR "${CMAKE_SOURCE_DIR}/resources/assets")
file(STRINGS "${CMAKE_SOURCE_DIR}/src/constants.h" _builtin_library_line
     REGEX "BUILTIN_LIBRARY_DIRNAME[ \t]*=[ \t]*\"[^\"]+\"")
string(REGEX MATCH "BUILTIN_LIBRARY_DIRNAME[ \t]*=[ \t]*\"([^\"]+)\"" _builtin_library_match "${_builtin_library_line}")
set(POSESTUDIO_BUILTIN_LIBRARY "${CMAKE_MATCH_1}")
if(NOT _builtin_library_match OR POSESTUDIO_BUILTIN_LIBRARY STREQUAL "")
    message(FATAL_ERROR
        "Could not read the built-in library's folder name from src/constants.h: no line of the form\n"
        "    ... BUILTIN_LIBRARY_DIRNAME = \"<name>\";\n"
        "If the constant has moved or changed its form, update the reading in the root "
        "CMakeLists.txt ([ SHIPPED ASSET CONTENT ]) and in .github/workflows/release.yml.")
endif()
file(GENERATE
    OUTPUT "$<TARGET_FILE_DIR:PoseStudio>/${POSESTUDIO_BUILTIN_LIBRARY}.location"
    CONTENT "${POSESTUDIO_STOCK_CONTENT_DIR}
(Written by the build. The first line is where this copy of PoseStudio finds its built-in library:
the source tree's own stock content folder, resources/assets. A packaged copy has the folder
itself beside the executable instead - \"${POSESTUDIO_BUILTIN_LIBRARY}\" - and no such file.
See src/core/builtinlibrary.h.)
")

# ==============================================================================
# [ SHADERS, TEST TOOLS, THE RENDER ENGINE ]
# ==============================================================================

# Shader compilation (GLSL -> SPIR-V) and the mirror of the compiled shaders next to the
# executable. After the PoseStudio target, which it attaches to.
include(cmake/Shaders.cmake)

# The test tools under tools/ and their tests. CTest collects the tests of the directory
# enable_testing() is called in, and `ctest` is run from the top of the build tree: so it is
# called here, before the first test is added.
enable_testing()
include(cmake/Tools.cmake)

# THE CYCLES RENDER ENGINE, opt-in (-DPOSESTUDIO_WITH_CYCLES=ON; cmake/CyclesEngine.cmake has the
# whole story): fetched, built as the plugin PoseStudioCycles and mirrored to
# <app folder>/engines/cycles. Off, nothing is fetched and the application is built without a
# render engine — which it says where a render is asked for, and is otherwise complete.
# (After the tools: it makes the render engine's check wait for the engine.)
include(cmake/CyclesEngine.cmake)
if(POSESTUDIO_WITH_CYCLES)
    add_dependencies(PoseStudioRenderCheck PoseStudioCyclesEngine)
    # (The check renders with the engine as built, wherever the tool's own folder is.)
    set_tests_properties(render-engine-check PROPERTIES ENVIRONMENT "POSESTUDIO_CYCLES_DIR=${POSESTUDIO_CYCLES_ENGINE_DIR}")
endif()

# THE AI ENHANCE ENGINE, opt-in (-DPOSESTUDIO_WITH_AI_ENHANCE=ON; cmake/EnhanceEngine.cmake): the
# helper process PoseStudioEnhance over stable-diffusion.cpp, fetched, built in a tree of its own
# and mirrored to <app folder>/engines/enhance. Off, nothing is fetched, and an enhance job says
# that this copy has no AI Enhance engine. (The helper's protocol is tested either way, against
# the stand-in helper: enhance-protocol-check, cmake/Tools.cmake.)
include(cmake/EnhanceEngine.cmake)
