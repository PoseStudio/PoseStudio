// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file cgltf_impl.cpp
 * @brief The project's single translation unit that compiles cgltf's implementation (the
 *        pattern of vma_impl.cpp, stb_impl.cpp and tinyexr_impl.cpp): every other file of the
 *        glTF reader includes <cgltf.h> for its declarations alone.
 */

// cgltf parses the JSON's numbers with atof, which follows the C locale's decimal separator.
// main.cpp sets LC_NUMERIC to "C" after QApplication (Qt installs the desktop's locale) and the
// glTF reader depends on it: under a comma-decimal locale a matrix entry like -4.37e-08 reads as -4.
#define CGLTF_IMPLEMENTATION
#include <cgltf.h>
