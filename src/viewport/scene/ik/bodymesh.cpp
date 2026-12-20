// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file bodymesh.cpp
 * @brief The body mesh sample's text sidecar (see bodymesh.h).
 */

#include "bodymesh.h"

#include <cstdio>
#include <fstream>
#include <sstream>

namespace pose {

bool saveBodyMesh(const std::string& path, const std::vector<BodyMeshPoint>& mesh) {
    std::ofstream out(path);
    if (!out) {
        return false;
    }
    out << "# posestudio body mesh v2 " << mesh.size() << '\n';
    char line[128];
    for (const BodyMeshPoint& p : mesh) {
        std::snprintf(line, sizeof(line), "%.4f %.4f %.4f %d %.3f %.3f %.3f\n", static_cast<double>(p.pos.x),
                      static_cast<double>(p.pos.y), static_cast<double>(p.pos.z), p.bone, static_cast<double>(p.normal.x),
                      static_cast<double>(p.normal.y), static_cast<double>(p.normal.z));
        out << line;
    }
    return static_cast<bool>(out);
}

bool loadBodyMesh(const std::string& path, std::vector<BodyMeshPoint>& out) {
    out.clear();
    std::ifstream in(path);
    if (!in) {
        return false;
    }
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::istringstream ss(line);
        BodyMeshPoint p;
        if (!(ss >> p.pos.x >> p.pos.y >> p.pos.z >> p.bone)) {
            out.clear();
            return false;
        }
        glm::vec3 n(0.0f); // (a first-version line ends at the bone: no normal)
        if (ss >> n.x >> n.y >> n.z) {
            p.normal = n;
        }
        out.push_back(p);
    }
    return !out.empty();
}

} // namespace pose
