// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file report.cpp
 * @brief PoseStudioFigureCheck --report and --dump: a real preset through the real importer,
 *        printed. See report.h.
 */

#include "report.h"

#include "figureimporter.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace figurecheck {

namespace {

namespace fs = std::filesystem;

// ================================================================================================
// --report
// ================================================================================================

std::string baseName(const std::string& path) {
    return path.empty() ? std::string("-") : fs::path(path).filename().string();
}

// The content root a preset's "/data/…" references resolve against, as the application detects
// it for an imported file (none: an empty list).
std::vector<std::string> detectRoots(const std::string& file) {
    const std::string root = pose::FigureImporter::contentRootOf(file);
    return root.empty() ? std::vector<std::string>() : std::vector<std::string>{root};
}

} // namespace

int report(const std::string& preset, std::vector<std::string> roots) {
    if (roots.empty()) {
        roots = detectRoots(preset);
    }
    pose::FigureData fig;
    try {
        fig = pose::FigureImporter().load(preset, roots);
    } catch (const std::exception& e) {
        std::printf("FAILED %s\n", e.what());
        return 1;
    }

    std::printf("scale %.4f\n", static_cast<double>(fig.figureScale));
    std::printf("correctives %zu\n", fig.correctives.size());

    std::printf("shape %zu morphs, %d joints moved\n", fig.shape.applied.size(), fig.shape.jointsMoved);
    for (const pose::ShapeReport::Morph& m : fig.shape.applied) {
        std::printf("  morph %s weight %.4f deltas %zu\n", m.id.c_str(), static_cast<double>(m.weight),
                    m.deltas);
    }
    for (const pose::ShapeReport::HiddenPart& part : fig.shape.hidden) {
        std::printf("  hidden part %s polygons %zu\n", part.id.c_str(), part.polygons);
    }
    for (const std::string& missing : fig.shape.missing) {
        std::printf("  MISSING %s\n", missing.c_str());
    }
    for (const std::string& skipped : fig.skipped) {
        std::printf("  LEFT OUT %s\n", skipped.c_str());
    }

    glm::dvec3 originSum(0.0);
    for (const pose::FigureBone& b : fig.bones) {
        originSum += glm::dvec3(b.origin);
    }
    std::printf("bones %zu origins %.2f %.2f %.2f\n", fig.bones.size(), originSum.x, originSum.y,
                originSum.z);
    for (const pose::FigureBone& b : fig.bones) {
        std::printf("  bone %s %.3f %.3f %.3f\n", b.name.c_str(), static_cast<double>(b.origin.x),
                    static_cast<double>(b.origin.y), static_cast<double>(b.origin.z));
    }

    std::printf("meshes %zu\n", fig.meshes.size());
    for (const pose::FigureMesh& m : fig.meshes) {
        glm::dvec3 sum(0.0);
        glm::vec3  lo(1e30f), hi(-1e30f);
        for (const pose::Vertex& v : m.vertices) {
            sum += glm::dvec3(v.pos);
            lo = glm::min(lo, v.pos);
            hi = glm::max(hi, v.pos);
        }
        if (m.vertices.empty()) {
            lo = hi = glm::vec3(0.0f);
        }
        const pose::FigureMaterial& mat = m.material;
        std::printf("  mesh %s verts %zu sum %.1f %.1f %.1f box %.2f %.2f %.2f .. %.2f %.2f %.2f\n",
                    m.materialZone.c_str(), m.vertices.size(), sum.x, sum.y, sum.z,
                    static_cast<double>(lo.x), static_cast<double>(lo.y), static_cast<double>(lo.z),
                    static_cast<double>(hi.x), static_cast<double>(hi.y), static_cast<double>(hi.z));
        std::printf("    material base %.3f %.3f %.3f opacity %.3f rough %.3f spec %.3f | diffuse %s | "
                    "normal %s | bump %s | cutout %s\n",
                    static_cast<double>(mat.baseColor.r), static_cast<double>(mat.baseColor.g),
                    static_cast<double>(mat.baseColor.b), static_cast<double>(mat.opacity),
                    static_cast<double>(mat.roughness), static_cast<double>(mat.specularWeight),
                    baseName(mat.diffuseMapPath).c_str(), baseName(mat.normalMapPath).c_str(),
                    baseName(mat.bumpMapPath).c_str(), baseName(mat.opacityMapPath).c_str());
    }
    return 0;
}

namespace {

// ================================================================================================
// --dump
// ================================================================================================
//
// Everything the importer hands on, to the last bit: every field of every material, every bone
// with its frame and limits, every corrective with its formulas, and a hash of each zone's
// vertices and indices. Two dumps of one preset that compare equal are two imports that differ in
// nothing a caller can see — the test for a change that must be NEUTRAL (--report prints what a
// person reads; a moved roughness lobe or a re-ordered vertex does not show there).

// FNV-1a over a byte range, chained through @p hash.
void hashBytes(std::uint64_t& hash, const void* data, std::size_t size) {
    const unsigned char* bytes = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 1099511628211ull;
    }
}

} // namespace

int dump(const std::string& preset, std::vector<std::string> roots) {
    if (roots.empty()) {
        roots = detectRoots(preset);
    }
    pose::FigureData fig;
    try {
        fig = pose::FigureImporter().load(preset, roots);
    } catch (const std::exception& e) {
        std::printf("FAILED %s\n", e.what());
        return 1;
    }
    const auto num = [](const char* name, double value) { std::printf(" %s %.9g", name, value); };
    const auto vec = [](const char* name, const glm::vec3& v) {
        std::printf(" %s %.9g %.9g %.9g", name, static_cast<double>(v.x), static_cast<double>(v.y),
                    static_cast<double>(v.z));
    };
    const auto vec2 = [](const char* name, const glm::vec2& v) {
        std::printf(" %s %.9g %.9g", name, static_cast<double>(v.x), static_cast<double>(v.y));
    };
    const auto text = [](const char* name, const std::string& value) {
        if (!value.empty()) {
            std::printf("\n      %s %s", name, value.c_str()); // (a map: only where there is one)
        }
    };

    std::printf("scale %.9g baseVertexCount %zu graft %d node '%s' '%s' zonesOnOwnUvSet %d\n",
                static_cast<double>(fig.figureScale), fig.baseVertexCount, fig.graftPopulated ? 1 : 0,
                fig.figureNodeId.c_str(), fig.figureNodeName.c_str(), fig.zonesOnOwnUvSet);

    std::printf("shape %zu morphs, %d joints moved\n", fig.shape.applied.size(), fig.shape.jointsMoved);
    for (const pose::ShapeReport::Morph& m : fig.shape.applied) {
        std::printf("  morph %s weight %.9g deltas %zu\n", m.id.c_str(), static_cast<double>(m.weight), m.deltas);
    }
    for (const pose::ShapeReport::HiddenPart& part : fig.shape.hidden) {
        std::printf("  hidden part %s polygons %zu\n", part.id.c_str(), part.polygons);
    }
    for (const std::string& missing : fig.shape.missing) {
        std::printf("  MISSING %s\n", missing.c_str());
    }
    for (const std::string& skipped : fig.skipped) {
        std::printf("  LEFT OUT %s\n", skipped.c_str());
    }

    std::printf("bones %zu\n", fig.bones.size());
    for (const pose::FigureBone& b : fig.bones) {
        std::printf("  bone %s '%s' parent %d order %s", b.name.c_str(), b.nodeName.c_str(), b.parent,
                    b.rotationOrder.c_str());
        vec("origin", b.origin);
        vec("orientation", b.orientation);
        vec("min", b.rotationMin);
        vec("max", b.rotationMax);
        std::printf(" limited %d%d%d\n", b.rotationLimited.x ? 1 : 0, b.rotationLimited.y ? 1 : 0,
                    b.rotationLimited.z ? 1 : 0);
    }

    std::printf("correctives %zu\n", fig.correctives.size());
    for (const pose::PoseCorrective& c : fig.correctives) {
        std::uint64_t hash = 14695981039346656037ull;
        for (const auto& [index, delta] : c.deltas) {
            hashBytes(hash, &index, sizeof(index));
            hashBytes(hash, &delta, sizeof(delta));
        }
        std::printf("  corrective %s gate %.9g clamped %d %.9g %.9g deltas %zu %016llx\n", c.id.c_str(),
                    static_cast<double>(c.gateScale), c.clamped ? 1 : 0, static_cast<double>(c.clampMin),
                    static_cast<double>(c.clampMax), c.deltas.size(), static_cast<unsigned long long>(hash));
        for (const pose::CorrectiveFormula& f : c.sumFormulas) {
            std::printf("    formula");
            for (const pose::CorrectiveOp& op : f.ops) {
                switch (op.kind) {
                    case pose::CorrectiveOp::Kind::PushRotation:
                        std::printf(" rot(%s,%d)", op.bone.c_str(), op.axis);
                        break;
                    case pose::CorrectiveOp::Kind::PushConst:
                        std::printf(" const(%.9g)", static_cast<double>(op.value));
                        break;
                    case pose::CorrectiveOp::Kind::Spline:
                        std::printf(op.linear ? " linear(" : " spline(");
                        for (const pose::CorrectiveKnot& k : op.knots) {
                            std::printf("%.9g:%.9g ", static_cast<double>(k.x), static_cast<double>(k.y));
                        }
                        std::printf(")");
                        break;
                    case pose::CorrectiveOp::Kind::Mult:
                        std::printf(" mult");
                        break;
                    case pose::CorrectiveOp::Kind::Add:
                        std::printf(" add");
                        break;
                }
            }
            std::printf("\n");
        }
    }

    std::printf("meshes %zu\n", fig.meshes.size());
    for (const pose::FigureMesh& m : fig.meshes) {
        std::uint64_t vertexHash = 14695981039346656037ull;
        std::uint64_t indexHash = 14695981039346656037ull;
        std::uint64_t baseHash = 14695981039346656037ull;
        if (!m.vertices.empty()) {
            hashBytes(vertexHash, m.vertices.data(), m.vertices.size() * sizeof(pose::Vertex));
        }
        if (!m.indices.empty()) {
            hashBytes(indexHash, m.indices.data(), m.indices.size() * sizeof(std::uint32_t));
        }
        if (!m.baseVertex.empty()) {
            hashBytes(baseHash, m.baseVertex.data(), m.baseVertex.size() * sizeof(std::uint32_t));
        }
        std::printf("  mesh %s verts %zu %016llx indices %zu %016llx base %zu %016llx\n", m.materialZone.c_str(),
                    m.vertices.size(), static_cast<unsigned long long>(vertexHash), m.indices.size(),
                    static_cast<unsigned long long>(indexHash), m.baseVertex.size(),
                    static_cast<unsigned long long>(baseHash));
        const pose::FigureMaterial& mat = m.material;
        std::printf("    material");
        vec("base", mat.baseColor);
        num("opacity", mat.opacity);
        num("rough", mat.roughness);
        num("spec", mat.specularWeight);
        num("specWithMap", mat.specularWeightWithMap);
        num("metallic", mat.metallic);
        num("lobe1", mat.lobe1Roughness);
        num("lobe2", mat.lobe2Roughness);
        num("lobeRatio", mat.lobeRatio);
        num("normalStrength", mat.normalStrength);
        num("bumpStrength", mat.bumpStrength);
        std::printf("\n     ");
        num("coat", mat.topCoatWeight);
        num("coatOn", mat.topCoatEnabled ? 1.0 : 0.0);
        num("coatRough", mat.topCoatRoughness);
        vec("coatColor", mat.coatColor);
        num("coatIor", mat.coatIor);
        num("coatAniso", mat.coatAnisotropy);
        num("coatAnisoRot", mat.coatAnisotropyRotation);
        num("coatBump", mat.coatBumpStrength);
        std::printf("\n     ");
        num("translucency", mat.translucencyWeight);
        num("detail", mat.detailWeight);
        num("detailTiles", mat.detailTiles);
        num("detailTilesV", mat.detailTilesV);
        vec2("detailOffset", mat.detailOffset);
        num("detailRough", mat.detailRoughness);
        num("disp", mat.displacementStrength);
        num("dispMid", mat.displacementMidLevel);
        num("dispSubdiv", mat.displacementSubdiv);
        std::printf("\n     ");
        vec("emissionColor", mat.emissionColor);
        num("emission", mat.emission);
        num("ior", mat.ior);
        num("transmission", mat.transmission);
        vec("transmissionColor", mat.transmissionColor);
        num("transmissionDepth", mat.transmissionDepth);
        num("transmissionRough", mat.transmissionRoughness);
        num("thinWalled", mat.thinWalled ? 1.0 : 0.0);
        std::printf("\n     ");
        vec("sssColor", mat.subsurfaceColor);
        vec("sssRadiusColor", mat.subsurfaceRadiusColor);
        num("sssRadius", mat.subsurfaceRadius);
        num("sssAniso", mat.subsurfaceAnisotropy);
        num("sheen", mat.sheen);
        vec("sheenColor", mat.sheenColor);
        num("sheenRough", mat.sheenRoughness);
        std::printf("\n     ");
        num("thinFilm", mat.thinFilm);
        num("thinFilmThickness", mat.thinFilmThickness);
        num("thinFilmIor", mat.thinFilmIor);
        num("aniso", mat.anisotropy);
        num("anisoRot", mat.anisotropyRotation);
        num("diffuseRough", mat.diffuseRoughness);
        vec2("uvTiling", mat.uvTiling);
        vec2("uvOffset", mat.uvOffset);
        text("diffuse", mat.diffuseMapPath);
        text("normal", mat.normalMapPath);
        text("bump", mat.bumpMapPath);
        text("cutout", mat.opacityMapPath);
        text("roughness", mat.roughnessMapPath);
        text("specMask", mat.specMaskMapPath);
        text("translucency", mat.translucencyMapPath);
        text("translucencyWeight", mat.translucencyWeightMapPath);
        text("detailNormal", mat.detailNormalMapPath);
        text("detailWeight", mat.detailWeightMapPath);
        text("detailRoughness", mat.detailRoughnessMapPath);
        text("displacement", mat.displacementMapPath);
        text("emission", mat.emissionMapPath);
        text("transmissionColor", mat.transmissionColorMapPath);
        text("transmissionWeight", mat.transmissionWeightMapPath);
        text("coatAnisotropy", mat.coatAnisotropyMapPath);
        text("coatAnisotropyRotation", mat.coatAnisotropyRotationMapPath);
        text("sheenWeight", mat.sheenWeightMapPath);
        text("sheenColor", mat.sheenColorMapPath);
        text("sheenRoughness", mat.sheenRoughnessMapPath);
        text("thinFilmThickness", mat.thinFilmThicknessMapPath);
        text("diffuseRoughness", mat.diffuseRoughnessMapPath);
        text("coatWeight", mat.coatWeightMapPath);
        text("coatColor", mat.coatColorMapPath);
        text("coatRoughness", mat.coatRoughnessMapPath);
        text("coatReflectivity", mat.coatReflectivityMapPath);
        text("coatBump", mat.coatBumpMapPath);
        text("specularColor", mat.specularColorMapPath);
        text("anisotropy", mat.anisotropyMapPath);
        text("anisotropyRotation", mat.anisotropyRotationMapPath);
        text("lobe2Roughness", mat.lobe2RoughnessMapPath);
        text("lobeRatio", mat.lobeRatioMapPath);
        std::printf("\n");
    }
    return 0;
}

} // namespace figurecheck
