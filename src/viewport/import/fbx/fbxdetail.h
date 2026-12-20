// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file fbxdetail.h
 * @brief What the two halves of the FBX reader (fbxfigureimporter.cpp, fbxmaterial.cpp) both
 *        need of ufbx's types. Private to import/fbx/; inline.
 */

#ifndef FBXDETAIL_H
#define FBXDETAIL_H

#include <ufbx.h>

#include <string>

namespace pose {
namespace fbx {

/// A ufbx string (pointer + length, UTF-8) as a std::string.
inline std::string toStd(const ufbx_string& s) {
    return std::string(s.data, s.length);
}

} // namespace fbx
} // namespace pose

#endif // FBXDETAIL_H
