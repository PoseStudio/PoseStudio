// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file materialparams.cpp
 * @brief The canonical material's TABLES and non-trivial functions (materialparams.h): the
 *        slots', fields' and colors' names, a slot's source and its marks, the fields' display
 *        values and their setters, the material's comparisons and the hold to its ranges.
 *        (The overlays' own are materialoverlay.cpp's.)
 *
 * They live here rather than in the header because the header is a plain-data contract that
 * most of the viewport includes (through mesh.h and scene.h): a name table edited in a header
 * rebuilt all of it. Qt-free: std + glm.
 */

#include "materialparams.h"

#include "materialrange.h" // hold(): a value held to its range

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>

namespace pose {

namespace {

/// The bound of a value that has none of its own (a weight with no ceiling, an offset, an
/// angle): nothing the application reads or makes comes near it, and held to it the arithmetic
/// downstream — a product of a few such values, a float turned into a count — stays finite.
constexpr float kValueBound = 1.0e6f;

} // namespace

// ============================================================================================
// THE TEXTURE SLOTS — a slot's source, and the slots' script names
// ============================================================================================

std::string textureSourceWithChannel(const std::string& path, int channel, bool inverted) {
    if (path.empty() || path == kImportedTexture) {
        return path;
    }
    std::string source = path;
    if (channel > 0 && channel <= 3) {
        source += std::string(kTextureChannelMark) + "rgba"[channel];
    }
    if (inverted) {
        source += kTextureInvertMark;
    }
    return source;
}

std::string textureSourcePath(const std::string& source, int* channel, bool* inverted) {
    if (channel != nullptr) {
        *channel = 0;
    }
    if (inverted != nullptr) {
        *inverted = false;
    }
    // The invert mark is the last thing of a source that has one; the channel mark before it.
    std::string       rest = source;
    const std::string invert(kTextureInvertMark);
    if (rest.size() > invert.size() && rest.compare(rest.size() - invert.size(), invert.size(), invert) == 0) {
        rest.erase(rest.size() - invert.size());
        if (inverted != nullptr) {
            *inverted = true;
        }
    }
    const std::string mark(kTextureChannelMark);
    const std::size_t at = rest.rfind(mark);
    if (at == std::string::npos || at + mark.size() + 1 != rest.size()) {
        return rest;
    }
    const char letter = rest.back();
    const int  index = letter == 'r' ? 0 : letter == 'g' ? 1 : letter == 'b' ? 2 : letter == 'a' ? 3 : -1;
    if (index < 0) {
        return rest;
    }
    if (channel != nullptr) {
        *channel = index;
    }
    return rest.substr(0, at);
}

const char* materialMapName(MaterialMap map) {
    switch (map) {
    case MaterialMap::BaseColor: return "basecolor";
    case MaterialMap::Normal: return "normal";
    case MaterialMap::Bump: return "bump";
    case MaterialMap::Roughness: return "roughness";
    case MaterialMap::Metalness: return "metalness";
    case MaterialMap::SpecularMask: return "specmask";
    case MaterialMap::Translucency: return "translucency";
    case MaterialMap::Emission: return "emission";
    case MaterialMap::PoreDetail: return "pore";
    case MaterialMap::Opacity: return "cutout";
    case MaterialMap::DiffuseRoughness: return "diffuseroughness";
    case MaterialMap::CoatWeight: return "coatweight";
    case MaterialMap::CoatColor: return "coatcolor";
    case MaterialMap::CoatRoughness: return "coatroughness";
    case MaterialMap::CoatReflectivity: return "coatreflectivity";
    case MaterialMap::CoatBump: return "coatbump";
    case MaterialMap::TranslucencyWeight: return "translucencyweight";
    case MaterialMap::SpecularColor: return "specularcolor";
    case MaterialMap::Anisotropy: return "anisotropy";
    case MaterialMap::AnisotropyRotation: return "anisotropyrotation";
    case MaterialMap::Lobe2Roughness: return "lobe2";
    case MaterialMap::LobeRatio: return "loberatio";
    case MaterialMap::DetailWeight: return "detailweight";
    case MaterialMap::DetailRoughness: return "detailroughness";
    case MaterialMap::Displacement: return "displacement";
    case MaterialMap::AmbientOcclusion: return "ao";
    case MaterialMap::TransmissionColor: return "transmissioncolor";
    case MaterialMap::TransmissionWeight: return "transmissionweight";
    case MaterialMap::CoatAnisotropy: return "coatanisotropy";
    case MaterialMap::CoatAnisotropyRotation: return "coatanisotropyrotation";
    case MaterialMap::SheenWeight: return "sheen";
    case MaterialMap::SheenColor: return "sheencolor";
    case MaterialMap::SheenRoughness: return "sheenroughness";
    case MaterialMap::ThinFilmWeight: return "thinfilm";
    case MaterialMap::ThinFilmThickness: return "thinfilmthickness";
    default: return "";
    }
}

bool materialMapByName(const std::string& name, MaterialMap& out) {
    for (int i = 0; i < kMaterialMapCount; ++i) {
        if (name == materialMapName(static_cast<MaterialMap>(i))) {
            out = static_cast<MaterialMap>(i);
            return true;
        }
    }
    return false;
}


// ============================================================================================
// THE MATERIAL'S VALUES — the roughness with its two lobes, and the comparisons
// ============================================================================================

void MaterialParams::setRoughness(float r) {
    if (!std::isfinite(r)) {
        return; // (what is no number sets nothing: see setMaterialField)
    }
    r = std::clamp(r, 0.0f, 1.0f);
    // The two lobes of a dual-lobe material follow in proportion — scaled FROM A FLOOR, so that the
    // proportion survives a Roughness of 0: scaled by r / roughness alone, the bottom of the row's
    // range made both lobes 0, the way back up found nothing to scale and set them EQUAL, and a
    // skin scrubbed to 0 and back was a single-lobe skin that still said "dual lobe". At the floor
    // the lobes are a thousandth of their proportion (nothing a picture shows) and come back from
    // it. Above the floor on both sides this is r / roughness, as it always was.
    constexpr float kLobeFloor = 1.0e-3f;
    if (dualLobe() && (lobe1Roughness > 0.0f || lobe2Roughness > 0.0f)) {
        const float k = std::max(r, kLobeFloor) / std::max(roughness, kLobeFloor);
        lobe1Roughness = std::clamp(lobe1Roughness * k, 0.0f, 1.0f);
        lobe2Roughness = std::clamp(lobe2Roughness * k, 0.0f, 1.0f);
    } else {
        lobe1Roughness = r;
        lobe2Roughness = r;
    }
    roughness = r;
}

void MaterialParams::blendLobes() {
    if (dualLobe()) {
        roughness = std::clamp(lobeRatio * lobe1Roughness + (1.0f - lobeRatio) * lobe2Roughness, 0.0f, 1.0f);
    } else {
        roughness = lobe1Roughness;
    }
}

bool MaterialParams::sameValues(const MaterialParams& o) const {
    return baseColor == o.baseColor && metalness == o.metalness && diffuseRoughness == o.diffuseRoughness &&
           specular == o.specular && specularColor == o.specularColor && roughness == o.roughness && ior == o.ior &&
           anisotropy == o.anisotropy && anisotropyRotation == o.anisotropyRotation && transmission == o.transmission &&
           transmissionColor == o.transmissionColor && transmissionDepth == o.transmissionDepth && dispersion == o.dispersion &&
           transmissionRoughness == o.transmissionRoughness && thinWalled == o.thinWalled && translucency == o.translucency && subsurfaceColor == o.subsurfaceColor &&
           subsurfaceRadius == o.subsurfaceRadius && subsurfaceRadiusColor == o.subsurfaceRadiusColor &&
           subsurfaceAnisotropy == o.subsurfaceAnisotropy && sheen == o.sheen && sheenColor == o.sheenColor &&
           sheenRoughness == o.sheenRoughness && topCoat == o.topCoat && topCoatRoughness == o.topCoatRoughness &&
           coatColor == o.coatColor && coatIor == o.coatIor && coatBumpStrength == o.coatBumpStrength && thinFilm == o.thinFilm &&
           coatAnisotropy == o.coatAnisotropy && coatAnisotropyRotation == o.coatAnisotropyRotation && uvRotation == o.uvRotation &&
           doubleSided == o.doubleSided && flipNormal == o.flipNormal && topCoatEnabled == o.topCoatEnabled && sheenEnabled == o.sheenEnabled && thinFilmEnabled == o.thinFilmEnabled && transmissionEnabled == o.transmissionEnabled && subsurfaceEnabled == o.subsurfaceEnabled && emissionEnabled == o.emissionEnabled && displacementEnabled == o.displacementEnabled && detailEnabled == o.detailEnabled && baseEnabled == o.baseEnabled && specularEnabled == o.specularEnabled && geometryEnabled == o.geometryEnabled && tilingEnabled == o.tilingEnabled &&
           smoothByAngle == o.smoothByAngle && smoothAngle == o.smoothAngle &&
           thinFilmThickness == o.thinFilmThickness && thinFilmIor == o.thinFilmIor && emissionColor == o.emissionColor &&
           emission == o.emission && opacity == o.opacity && normalStrength == o.normalStrength &&
           bumpStrength == o.bumpStrength && detailWeight == o.detailWeight && detailTiles == o.detailTiles &&
           detailTilesV == o.detailTilesV && detailOffset == o.detailOffset && detailRoughness == o.detailRoughness &&
           displacementStrength == o.displacementStrength && displacementMidLevel == o.displacementMidLevel &&
           displacementSubdiv == o.displacementSubdiv && aoWeight == o.aoWeight &&
           uvTiling == o.uvTiling && uvOffset == o.uvOffset && lobe1Roughness == o.lobe1Roughness &&
           lobe2Roughness == o.lobe2Roughness && lobeRatio == o.lobeRatio;
}

bool MaterialParams::nearlyEqual(const MaterialParams& o, float eps) const {
    const auto close = [eps](float a, float b) { return std::abs(a - b) <= eps; };
    const auto close3 = [&](const glm::vec3& a, const glm::vec3& b) {
        return close(a.x, b.x) && close(a.y, b.y) && close(a.z, b.z);
    };
    return close3(baseColor, o.baseColor) && close(metalness, o.metalness) && close(diffuseRoughness, o.diffuseRoughness) &&
           close(specular, o.specular) && close3(specularColor, o.specularColor) && close(roughness, o.roughness) &&
           close(ior, o.ior) && close(anisotropy, o.anisotropy) && close(anisotropyRotation, o.anisotropyRotation) &&
           close(transmission, o.transmission) && close3(transmissionColor, o.transmissionColor) &&
           close(transmissionDepth, o.transmissionDepth) && close(dispersion, o.dispersion) &&
           close(transmissionRoughness, o.transmissionRoughness) && thinWalled == o.thinWalled &&
           close(translucency, o.translucency) && close3(subsurfaceColor, o.subsurfaceColor) &&
           close(subsurfaceRadius, o.subsurfaceRadius) && close3(subsurfaceRadiusColor, o.subsurfaceRadiusColor) &&
           close(subsurfaceAnisotropy, o.subsurfaceAnisotropy) && close(sheen, o.sheen) && close3(sheenColor, o.sheenColor) &&
           close(sheenRoughness, o.sheenRoughness) && close(topCoat, o.topCoat) && close(topCoatRoughness, o.topCoatRoughness) &&
           close3(coatColor, o.coatColor) && close(coatIor, o.coatIor) && close(coatBumpStrength, o.coatBumpStrength) &&
           close(coatAnisotropy, o.coatAnisotropy) && close(coatAnisotropyRotation, o.coatAnisotropyRotation) &&
           close(uvRotation, o.uvRotation) && doubleSided == o.doubleSided && flipNormal == o.flipNormal && topCoatEnabled == o.topCoatEnabled && sheenEnabled == o.sheenEnabled && thinFilmEnabled == o.thinFilmEnabled && transmissionEnabled == o.transmissionEnabled && subsurfaceEnabled == o.subsurfaceEnabled && emissionEnabled == o.emissionEnabled && displacementEnabled == o.displacementEnabled && detailEnabled == o.detailEnabled && baseEnabled == o.baseEnabled && specularEnabled == o.specularEnabled && geometryEnabled == o.geometryEnabled && tilingEnabled == o.tilingEnabled &&
           close(thinFilm, o.thinFilm) &&
           close(thinFilmThickness, o.thinFilmThickness) && close(thinFilmIor, o.thinFilmIor) &&
           close3(emissionColor, o.emissionColor) && close(emission, o.emission) && close(opacity, o.opacity) &&
           close(normalStrength, o.normalStrength) && close(bumpStrength, o.bumpStrength) && close(detailWeight, o.detailWeight) &&
           close(detailTiles, o.detailTiles) && close(detailTilesV, o.detailTilesV) && close(detailOffset.x, o.detailOffset.x) &&
           close(detailOffset.y, o.detailOffset.y) && close(detailRoughness, o.detailRoughness) &&
           close(displacementStrength, o.displacementStrength) && close(displacementMidLevel, o.displacementMidLevel) &&
           close(displacementSubdiv, o.displacementSubdiv) && close(aoWeight, o.aoWeight) &&
           close(uvTiling.x, o.uvTiling.x) && close(uvTiling.y, o.uvTiling.y) &&
           close(uvOffset.x, o.uvOffset.x) && close(uvOffset.y, o.uvOffset.y) && close(lobe1Roughness, o.lobe1Roughness) &&
           close(lobe2Roughness, o.lobe2Roughness) && close(lobeRatio, o.lobeRatio);
}


void clampMaterialParams(MaterialParams& p) {
    const auto share = [](float& v) { hold(v, 0.0f, 1.0f); };                    // a 0 .. 1 weight
    const auto amount = [](float& v) { hold(v, 0.0f, kValueBound); };            // 0 and up
    const auto anywhere = [](float& v) { hold(v, -kValueBound, kValueBound); }; // an offset, an angle
    const auto color = [&](glm::vec3& c) {
        amount(c.x);
        amount(c.y);
        amount(c.z);
    };
    // Base and specular (the two lobes with them).
    color(p.baseColor);
    share(p.metalness);
    share(p.diffuseRoughness);
    amount(p.specular);
    color(p.specularColor);
    share(p.roughness);
    hold(p.ior, 1.0f, 3.0f);
    share(p.anisotropy);
    anywhere(p.anisotropyRotation);
    share(p.lobe1Roughness);
    share(p.lobe2Roughness);
    share(p.lobeRatio);
    // Transmission (a negative roughness of its own = the surface's).
    share(p.transmission);
    color(p.transmissionColor);
    amount(p.transmissionDepth);
    hold(p.transmissionRoughness, -1.0f, 1.0f);
    share(p.dispersion);
    // Subsurface.
    amount(p.translucency);
    color(p.subsurfaceColor);
    color(p.subsurfaceRadiusColor);
    hold(p.subsurfaceRadius, 0.0f, 100.0f);
    hold(p.subsurfaceAnisotropy, -1.0f, 1.0f);
    // Sheen, coat, thin film, emission.
    share(p.sheen);
    color(p.sheenColor);
    share(p.sheenRoughness);
    amount(p.topCoat);
    share(p.topCoatRoughness);
    color(p.coatColor);
    hold(p.coatIor, 1.0f, 3.0f);
    hold(p.coatBumpStrength, 0.0f, 8.0f);
    share(p.coatAnisotropy);
    anywhere(p.coatAnisotropyRotation);
    share(p.thinFilm);
    amount(p.thinFilmThickness);
    hold(p.thinFilmIor, 1.0f, 3.0f);
    color(p.emissionColor);
    amount(p.emission);
    // Geometry. (A normal strength of 8 is what three importers clamp to, a little over the
    // row's 7.9; a bump strength below 0 is a MaterialX height read inverted.)
    share(p.opacity);
    hold(p.normalStrength, 0.0f, 8.0f);
    hold(p.bumpStrength, -8.0f, 8.0f);
    share(p.aoWeight);
    hold(p.smoothAngle, 0.0f, 180.0f);
    // The detail layer (a tile count of 0: no layer, or "as the horizontal count") and displacement.
    share(p.detailWeight);
    hold(p.detailTiles, 0.0f, 512.0f);
    hold(p.detailTilesV, 0.0f, 512.0f);
    anywhere(p.detailOffset.x);
    anywhere(p.detailOffset.y);
    hold(p.detailRoughness, 0.0f, 4.0f);
    hold(p.displacementStrength, -100.0f, 100.0f);
    share(p.displacementMidLevel);
    hold(p.displacementSubdiv, 0.0f, 5.0f);
    // The placement (a tiling below 0 is a mirrored map: glTF's texture transform gives one).
    anywhere(p.uvTiling.x);
    anywhere(p.uvTiling.y);
    anywhere(p.uvOffset.x);
    anywhere(p.uvOffset.y);
    anywhere(p.uvRotation);
}

// ============================================================================================
// THE TAB'S ROWS AS FIELDS — ONE TABLE: each field's script name, the member it stands for, the
// units the tab shows it in and the range its row allows. The display value, the setter and
// the name are read off it, so a field is said once.
// ============================================================================================

namespace {

/// How a field's value is kept, and what setting it does.
enum class FieldKind {
    Value,     ///< A float member: shown × `units`, set held to the row's range.
    Count,     ///< … a whole number: set ROUNDED, then held.
    Switch,    ///< A bool member: shown 0 / 1, set on from a half.
    Roughness, ///< The roughness: set through MaterialParams::setRoughness (the two lobes follow it).
    Lobe,      ///< One of the dual lobe's three values: set, then the single roughness re-blended.
};

/// A row with no upper end (a weight an importer may hold above 1, a depth, an emission).
constexpr float kNoCeiling = std::numeric_limits<float>::max();

/// One field. `value` hands out the float member it stands for (null for a Switch), `flag` the
/// bool member (a Switch alone). `units` is one of the member's units in the tab's: 100 where
/// the tab shows a share as percent — or metres as centimetres —, 1 where it shows the member as
/// it is. `lo` and `hi` are the row's range in the MEMBER's units (kNoCeiling: none above).
struct FieldRow {
    MaterialField field;
    const char*   name; ///< In the scripted test: `material <name> <value>`, `mat.<name>`.
    FieldKind     kind;
    float& (*value)(MaterialParams&);
    bool& (*flag)(MaterialParams&);
    float units;
    float lo;
    float hi;
};

// (The member a row stands for, as the two accessors of a FieldRow — a component of a pair is a
// member too, which a pointer to a member cannot say.)
#define POSE_FIELD_VALUE(member) [](MaterialParams& p) -> float& { return p.member; }, nullptr
#define POSE_FIELD_FLAG(member) nullptr, [](MaterialParams& p) -> bool& { return p.member; }, 1.0f, 0.0f, 1.0f

/// THE TABLE, in MaterialField's own order (asserted below).
constexpr FieldRow kFields[] = {
    {MaterialField::Roughness, "roughness", FieldKind::Roughness, POSE_FIELD_VALUE(roughness), 100.0f, 0.0f, 1.0f},
    {MaterialField::Metallic, "metallic", FieldKind::Value, POSE_FIELD_VALUE(metalness), 100.0f, 0.0f, 1.0f},
    {MaterialField::Specular, "specular", FieldKind::Value, POSE_FIELD_VALUE(specular), 100.0f, 0.0f, kNoCeiling},
    {MaterialField::NormalStrength, "normal", FieldKind::Value, POSE_FIELD_VALUE(normalStrength), 100.0f, 0.0f, 7.9f},
    {MaterialField::PoreDetail, "pore", FieldKind::Value, POSE_FIELD_VALUE(detailWeight), 100.0f, 0.0f, 0.99f},
    // (The detail layer's two tile counts share one range — the tab's rows', the importer's:
    // the shader reads the count from MaterialGpu::detail, which holds any of them.)
    {MaterialField::PoreTiles, "tiles", FieldKind::Count, POSE_FIELD_VALUE(detailTiles), 1.0f, 1.0f, 512.0f},
    {MaterialField::Opacity, "opacity", FieldKind::Value, POSE_FIELD_VALUE(opacity), 100.0f, 0.0f, 1.0f},
    {MaterialField::Subsurface, "subsurface", FieldKind::Value, POSE_FIELD_VALUE(translucency), 100.0f, 0.0f, kNoCeiling},
    {MaterialField::TopCoat, "topcoat", FieldKind::Value, POSE_FIELD_VALUE(topCoat), 100.0f, 0.0f, kNoCeiling},
    {MaterialField::TopCoatRoughness, "topcoatrough", FieldKind::Value, POSE_FIELD_VALUE(topCoatRoughness), 100.0f, 0.0f, 1.0f},
    {MaterialField::Ior, "ior", FieldKind::Value, POSE_FIELD_VALUE(ior), 1.0f, 1.0f, 3.0f},
    {MaterialField::Anisotropy, "anisotropy", FieldKind::Value, POSE_FIELD_VALUE(anisotropy), 100.0f, 0.0f, 1.0f},
    {MaterialField::AnisotropyRotation, "anisotropyrotation", FieldKind::Value, POSE_FIELD_VALUE(anisotropyRotation), 1.0f, 0.0f, 360.0f},
    {MaterialField::DiffuseRoughness, "diffuserough", FieldKind::Value, POSE_FIELD_VALUE(diffuseRoughness), 100.0f, 0.0f, 1.0f},
    {MaterialField::Transmission, "transmission", FieldKind::Value, POSE_FIELD_VALUE(transmission), 100.0f, 0.0f, 1.0f},
    {MaterialField::TransmissionDepth, "transmissiondepth", FieldKind::Value, POSE_FIELD_VALUE(transmissionDepth), 100.0f, 0.0f, kNoCeiling}, // metres as cm
    {MaterialField::Dispersion, "dispersion", FieldKind::Value, POSE_FIELD_VALUE(dispersion), 100.0f, 0.0f, 1.0f},
    {MaterialField::SubsurfaceRadius, "subsurfaceradius", FieldKind::Value, POSE_FIELD_VALUE(subsurfaceRadius), 1.0f, 0.0f, 100.0f}, // cm
    {MaterialField::Sheen, "sheen", FieldKind::Value, POSE_FIELD_VALUE(sheen), 100.0f, 0.0f, 1.0f},
    {MaterialField::SheenRoughness, "sheenrough", FieldKind::Value, POSE_FIELD_VALUE(sheenRoughness), 100.0f, 0.0f, 1.0f},
    {MaterialField::CoatIor, "coatior", FieldKind::Value, POSE_FIELD_VALUE(coatIor), 1.0f, 1.0f, 3.0f},
    {MaterialField::ThinFilm, "thinfilm", FieldKind::Value, POSE_FIELD_VALUE(thinFilm), 100.0f, 0.0f, 1.0f},
    {MaterialField::ThinFilmThickness, "thinfilmthickness", FieldKind::Value, POSE_FIELD_VALUE(thinFilmThickness), 1.0f, 0.0f, 2000.0f}, // nm
    {MaterialField::ThinFilmIor, "thinfilmior", FieldKind::Value, POSE_FIELD_VALUE(thinFilmIor), 1.0f, 1.0f, 3.0f},
    {MaterialField::Emission, "emission", FieldKind::Value, POSE_FIELD_VALUE(emission), 1.0f, 0.0f, kNoCeiling},
    {MaterialField::BumpStrength, "bump", FieldKind::Value, POSE_FIELD_VALUE(bumpStrength), 100.0f, 0.0f, 7.9f},
    {MaterialField::TilingX, "tilingx", FieldKind::Value, POSE_FIELD_VALUE(uvTiling.x), 1.0f, 0.01f, 1000.0f},
    {MaterialField::TilingY, "tilingy", FieldKind::Value, POSE_FIELD_VALUE(uvTiling.y), 1.0f, 0.01f, 1000.0f},
    {MaterialField::OffsetX, "offsetx", FieldKind::Value, POSE_FIELD_VALUE(uvOffset.x), 1.0f, -1000.0f, 1000.0f},
    {MaterialField::OffsetY, "offsety", FieldKind::Value, POSE_FIELD_VALUE(uvOffset.y), 1.0f, -1000.0f, 1000.0f},
    {MaterialField::CoatBumpStrength, "coatbump", FieldKind::Value, POSE_FIELD_VALUE(coatBumpStrength), 100.0f, 0.0f, 7.9f},
    // A lobe edited directly re-blends the single-lobe roughness the way the import does
    // (ratio x lobe 1 + (1 - ratio) x lobe 2): the analytic modes, the env mip and the Roughness
    // Map view read that blend, the PBR mode the lobes themselves.
    {MaterialField::Lobe1Roughness, "lobe1", FieldKind::Lobe, POSE_FIELD_VALUE(lobe1Roughness), 100.0f, 0.0f, 1.0f},
    {MaterialField::Lobe2Roughness, "lobe2", FieldKind::Lobe, POSE_FIELD_VALUE(lobe2Roughness), 100.0f, 0.0f, 1.0f},
    {MaterialField::LobeRatio, "loberatio", FieldKind::Lobe, POSE_FIELD_VALUE(lobeRatio), 100.0f, 0.0f, 1.0f},
    {MaterialField::DetailRoughness, "detailroughness", FieldKind::Value, POSE_FIELD_VALUE(detailRoughness), 100.0f, 0.0f, 4.0f},
    {MaterialField::DetailTilesV, "detailtilesv", FieldKind::Count, POSE_FIELD_VALUE(detailTilesV), 1.0f, 1.0f, 512.0f},
    {MaterialField::DetailOffsetU, "detailoffsetu", FieldKind::Value, POSE_FIELD_VALUE(detailOffset.x), 1.0f, -1000.0f, 1000.0f},
    {MaterialField::DetailOffsetV, "detailoffsetv", FieldKind::Value, POSE_FIELD_VALUE(detailOffset.y), 1.0f, -1000.0f, 1000.0f},
    {MaterialField::DisplacementStrength, "displacement", FieldKind::Value, POSE_FIELD_VALUE(displacementStrength), 1.0f, -100.0f, 100.0f}, // cm
    {MaterialField::DisplacementMidLevel, "displacementmid", FieldKind::Value, POSE_FIELD_VALUE(displacementMidLevel), 100.0f, 0.0f, 1.0f},
    {MaterialField::DisplacementSubdiv, "displacementsubd", FieldKind::Count, POSE_FIELD_VALUE(displacementSubdiv), 1.0f, 0.0f, 5.0f},
    {MaterialField::AmbientOcclusion, "aoweight", FieldKind::Value, POSE_FIELD_VALUE(aoWeight), 100.0f, 0.0f, 1.0f},
    {MaterialField::SubsurfaceAnisotropy, "sssdirection", FieldKind::Value, POSE_FIELD_VALUE(subsurfaceAnisotropy), 100.0f, -1.0f, 1.0f},
    {MaterialField::CoatAnisotropy, "coatanisotropy", FieldKind::Value, POSE_FIELD_VALUE(coatAnisotropy), 100.0f, 0.0f, 1.0f},
    {MaterialField::CoatAnisotropyRotation, "coatanisotropyrotation", FieldKind::Value, POSE_FIELD_VALUE(coatAnisotropyRotation), 1.0f, 0.0f, 360.0f},
    {MaterialField::TilingRotation, "tilingrotation", FieldKind::Value, POSE_FIELD_VALUE(uvRotation), 1.0f, -360.0f, 360.0f},
    {MaterialField::TopCoatEnabled, "topcoatenabled", FieldKind::Switch, POSE_FIELD_FLAG(topCoatEnabled)},
    {MaterialField::SheenEnabled, "sheenenabled", FieldKind::Switch, POSE_FIELD_FLAG(sheenEnabled)},
    {MaterialField::ThinFilmEnabled, "thinfilmenabled", FieldKind::Switch, POSE_FIELD_FLAG(thinFilmEnabled)},
    {MaterialField::TransmissionEnabled, "transmissionenabled", FieldKind::Switch, POSE_FIELD_FLAG(transmissionEnabled)},
    {MaterialField::SubsurfaceEnabled, "subsurfaceenabled", FieldKind::Switch, POSE_FIELD_FLAG(subsurfaceEnabled)},
    {MaterialField::EmissionEnabled, "emissionenabled", FieldKind::Switch, POSE_FIELD_FLAG(emissionEnabled)},
    {MaterialField::DisplacementEnabled, "displacementenabled", FieldKind::Switch, POSE_FIELD_FLAG(displacementEnabled)},
    {MaterialField::DetailEnabled, "detailenabled", FieldKind::Switch, POSE_FIELD_FLAG(detailEnabled)},
    {MaterialField::BaseEnabled, "baseenabled", FieldKind::Switch, POSE_FIELD_FLAG(baseEnabled)},
    {MaterialField::SpecularEnabled, "specularenabled", FieldKind::Switch, POSE_FIELD_FLAG(specularEnabled)},
    {MaterialField::GeometryEnabled, "geometryenabled", FieldKind::Switch, POSE_FIELD_FLAG(geometryEnabled)},
    {MaterialField::TilingEnabled, "tilingenabled", FieldKind::Switch, POSE_FIELD_FLAG(tilingEnabled)},
    {MaterialField::ThinWalled, "thinwalled", FieldKind::Switch, POSE_FIELD_FLAG(thinWalled)},
    {MaterialField::FlipNormal, "flipnormal", FieldKind::Switch, POSE_FIELD_FLAG(flipNormal)},
    {MaterialField::SmoothByAngle, "smooth", FieldKind::Switch, POSE_FIELD_FLAG(smoothByAngle)},
    {MaterialField::SmoothAngle, "smoothangle", FieldKind::Value, POSE_FIELD_VALUE(smoothAngle), 1.0f, 0.0f, 180.0f},
    {MaterialField::DoubleSided, "doublesided", FieldKind::Switch, POSE_FIELD_FLAG(doubleSided)},
};

#undef POSE_FIELD_VALUE
#undef POSE_FIELD_FLAG

constexpr bool fieldsInEnumOrder() {
    for (std::size_t i = 0; i < std::size(kFields); ++i) {
        if (static_cast<std::size_t>(kFields[i].field) != i) {
            return false;
        }
    }
    return true;
}
static_assert(std::size(kFields) == static_cast<std::size_t>(MaterialField::Count), "every MaterialField has its row in kFields");
static_assert(fieldsInEnumOrder(), "kFields is in MaterialField's order: a field's row is found by its number");

/// @p field's row; null for what is no field (MaterialField::Count).
const FieldRow* rowOf(MaterialField field) {
    const std::size_t i = static_cast<std::size_t>(field);
    return i < std::size(kFields) ? &kFields[i] : nullptr;
}

} // namespace

float materialFieldValue(const MaterialParams& p, MaterialField field) {
    const FieldRow* row = rowOf(field);
    if (row == nullptr) {
        return 0.0f;
    }
    MaterialParams& params = const_cast<MaterialParams&>(p); // (the accessors hand out references; nothing is written)
    if (row->kind == FieldKind::Switch) {
        return row->flag(params) ? 1.0f : 0.0f;
    }
    return row->value(params) * row->units;
}

void setMaterialField(MaterialParams& p, MaterialField field, float v) {
    const FieldRow* row = rowOf(field);
    // A value that is NO NUMBER sets nothing. std::clamp hands a NaN straight through (both of
    // its comparisons are false), and one typed into a row ("nan" parses as a number) became the
    // material's value: a zone that equals nothing, not even itself — edited for ever, its
    // linked zones lost — and a project that saved it as `null` and could not be opened again.
    if (row == nullptr || !std::isfinite(v)) {
        return;
    }
    switch (row->kind) {
    case FieldKind::Switch: row->flag(p) = v >= 0.5f; break;
    case FieldKind::Roughness: p.setRoughness(v / row->units); break;
    case FieldKind::Count: row->value(p) = std::clamp(std::round(v / row->units), row->lo, row->hi); break;
    case FieldKind::Value:
    case FieldKind::Lobe:
        row->value(p) = row->hi == kNoCeiling ? std::max(row->lo, v / row->units) : std::clamp(v / row->units, row->lo, row->hi);
        if (row->kind == FieldKind::Lobe) {
            p.blendLobes();
        }
        break;
    }
}

void copyMaterialField(MaterialParams& dst, const MaterialParams& src, MaterialField field) {
    const FieldRow* row = rowOf(field);
    if (row == nullptr) {
        return;
    }
    MaterialParams& from = const_cast<MaterialParams&>(src); // (the accessors hand out references; nothing is written)
    switch (row->kind) {
    case FieldKind::Switch: row->flag(dst) = row->flag(from); break;
    case FieldKind::Value:
    case FieldKind::Count: row->value(dst) = row->value(from); break;
    case FieldKind::Roughness:
        // The row stands for the dual lobe too: the lobes come back as they are in the source,
        // not scaled from the single value.
        dst.roughness = src.roughness;
        dst.lobe1Roughness = src.lobe1Roughness;
        dst.lobe2Roughness = src.lobe2Roughness;
        dst.lobeRatio = src.lobeRatio;
        break;
    case FieldKind::Lobe:
        row->value(dst) = row->value(from);
        if (dst.lobe1Roughness == src.lobe1Roughness && dst.lobe2Roughness == src.lobe2Roughness && dst.lobeRatio == src.lobeRatio) {
            dst.roughness = src.roughness; // the whole dual lobe is the source's again: so is its blend
        } else {
            dst.blendLobes();
        }
        break;
    }
}

const char* materialFieldName(MaterialField field) {
    const FieldRow* row = rowOf(field);
    return row != nullptr ? row->name : "";
}

bool materialFieldByName(const std::string& name, MaterialField& out) {
    for (const FieldRow& row : kFields) {
        if (name == row.name) {
            out = row.field;
            return true;
        }
    }
    return false;
}

const char* materialColorName(MaterialColor which) {
    switch (which) {
    case MaterialColor::Base: return "color";
    case MaterialColor::Specular: return "specularcolor";
    case MaterialColor::Transmission: return "transmissioncolor";
    case MaterialColor::Subsurface: return "subsurfacecolor";
    case MaterialColor::Sheen: return "sheencolor";
    case MaterialColor::Coat: return "coatcolor";
    case MaterialColor::Emission: return "emissioncolor";
    case MaterialColor::ScatterColor: return "scattercolor";
    default: return "";
    }
}

bool materialColorByName(const std::string& name, MaterialColor& out) {
    for (int i = 0; i < static_cast<int>(MaterialColor::Count); ++i) {
        if (name == materialColorName(static_cast<MaterialColor>(i))) {
            out = static_cast<MaterialColor>(i);
            return true;
        }
    }
    return false;
}

} // namespace pose
