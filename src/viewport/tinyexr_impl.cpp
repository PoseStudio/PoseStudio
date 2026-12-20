// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file tinyexr_impl.cpp
 * @brief The single translation unit that compiles tinyexr's implementation.
 *
 * tinyexr is header-only: exactly one TU must define TINYEXR_IMPLEMENTATION (the same one-TU
 * pattern as stb_impl.cpp for stb_image and vma_impl.cpp for VMA). Everyone else includes
 * <tinyexr.h> for declarations only. Used by environmentsource.cpp to decode `.exr` panoramas.
 *
 * TINYEXR_USE_MINIZ (tinyexr's default) routes its ZIP inflate through <miniz.h> — satisfied by
 * the same miniz objects the figure importer inflates its files with (the build's
 * posestudio_miniz library, in CMakeLists.txt), so EXR support adds no zlib dependency.
 *
 * A third party's code keeps its own warning level: tinyexr's header is found through a SYSTEM
 * include directory (cmake/CompilerSettings.cmake), and the compiler reports nothing from it.
 * One diagnostic gets past that under MSVC, because it comes from the code generator, which no
 * longer knows which header a line came from: C4702, unreachable code (a `return` after a switch
 * whose every case returns). It is switched off around the include, for this header alone.
 */

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4702)
#endif
#define TINYEXR_IMPLEMENTATION
#include <tinyexr.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif
