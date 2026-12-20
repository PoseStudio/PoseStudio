// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_zoneclass.cpp
 * @brief The guard of the cartoon renderer's zone rules (src/viewport/scene/zoneclass.h): what a
 *        material zone is taken for — an eyeball's surface and its part, a feature a drawing
 *        outlines, lashes, a brow, an eye's dressing — from its name and a few facts of its
 *        surface.
 *
 * The rules are tables of words, and what they decide is seen only in a cartoon picture of a
 * model that happens to name a zone that way: a word added to one table changes what OTHER names
 * are taken for (a zone on an eye bone is an eyeball's surface unless its name says otherwise).
 * So the names are pinned here, as a table: each row a zone as some model names it, where it is,
 * what its surface is, and what the renderer must take it for. The names are the kinds the
 * formats' exporters write — a figure's "Sclera" and "EyeMoisture", a game rig's "Std_Eye_L" and
 * "Std_Tearline_R", an avatar's "EyeWhite" — and the ones that must NOT be taken for an eye: a
 * masquerade mask, a corset's hook and eye, a window's reflection.
 *
 * Pure std: it compiles scene/zoneclass.cpp alone (no GLM, no Vulkan, no Qt).
 * CTest: zone-class-check. Exit code = number of failed checks (never 0 when none ran).
 */

#include "toonmap.h" // ToonEyeParts: the constants an eyeball's part is named by
#include "zoneclass.h"

#include "checktool.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

using pose::ToonEyeParts;
using pose::zoneclass::ZoneClass;
using pose::zoneclass::ZoneSurface;

namespace {

using checktool::check;

// --- What a zone's surface is, as the Model reads it off its Mesh ---

/// An opaque surface.
ZoneSurface solid() { return ZoneSurface{}; }
/// A masked card (lashes, an occlusion shell): see-through by its mask, opacity 1.
ZoneSurface card() {
    ZoneSurface s;
    s.transparent = true;
    s.hasOpacityMask = true;
    return s;
}
/// A clear shell (a cornea, the eye's moisture): transmissive, all but invisible.
ZoneSurface shell() {
    ZoneSurface s;
    s.transparent = true;
    s.transmissive = true;
    s.opacity = 0.05f;
    return s;
}
/// A blended surface with no mask (a tear line dialled to nothing, a pane).
ZoneSurface blended(float opacity) {
    ZoneSurface s;
    s.transparent = true;
    s.opacity = opacity;
    return s;
}

/// What the renderer takes a zone for, as one word a row can name.
enum class Is { Nothing, Eye, White, Iris, Pupil, Outlined, Lashes, Brow, Dressing, EyeAndDressing };

Is whatItIs(const ZoneClass& zone) {
    if (zone.eyeSurface && zone.eyeDressing) {
        return Is::EyeAndDressing;
    }
    if (zone.eyeSurface) {
        return zone.eyePart == ToonEyeParts::kWhite  ? Is::White
               : zone.eyePart == ToonEyeParts::kIris ? Is::Iris
               : zone.eyePart == ToonEyeParts::kPupil ? Is::Pupil
                                                      : Is::Eye;
    }
    if (zone.eyeDressing) {
        return Is::Dressing;
    }
    if (zone.lashes) {
        return Is::Lashes;
    }
    if (zone.brow) {
        return Is::Brow;
    }
    return zone.outlined ? Is::Outlined : Is::Nothing;
}

const char* word(Is is) {
    switch (is) {
    case Is::Nothing: return "nothing special";
    case Is::Eye: return "an eye surface";
    case Is::White: return "the white of an eye";
    case Is::Iris: return "an iris";
    case Is::Pupil: return "a pupil";
    case Is::Outlined: return "an outlined feature";
    case Is::Lashes: return "lashes";
    case Is::Brow: return "a brow";
    case Is::Dressing: return "an eye's dressing";
    case Is::EyeAndDressing: return "an eye surface left out as dressing";
    }
    return "?";
}

/// Where a zone's skin rides, as the Model asks its rig.
enum class On { EyeBone, Head, Body };

struct Zone {
    const char* name;
    On          on;
    ZoneSurface surface;
    Is          expected;
};

/// One model's zones through the rules as the Model's constructor runs them: each by itself,
/// then the rules that take the whole model. Checks every zone against its row.
void checkModel(const char* model, const std::vector<Zone>& zones) {
    std::vector<ZoneClass> classes;
    for (const Zone& zone : zones) {
        classes.push_back(pose::zoneclass::classifyZone(zone.name, zone.on == On::EyeBone, zone.on != On::Body, zone.surface));
    }
    pose::zoneclass::settleModelZones(classes);
    for (std::size_t i = 0; i < zones.size(); ++i) {
        const Is got = whatItIs(classes[i]);
        std::string label = std::string(model) + ": '" + zones[i].name + "' is " + word(zones[i].expected);
        if (got != zones[i].expected) {
            label += std::string(" (taken for ") + word(got) + ")";
        }
        check(got == zones[i].expected, label);
    }
}

void checkWords() {
    using pose::zoneclass::wordsOf;
    const auto is = [](const std::vector<std::string>& got, std::initializer_list<const char*> want) {
        return got.size() == want.size() && std::equal(got.begin(), got.end(), want.begin(), [](const std::string& a, const char* b) { return a == b; });
    };
    check(is(wordsOf("Std_Eye_L"), {"std", "eye", "l"}), "words: cut at what is no letter");
    check(is(wordsOf("EyeMoisture"), {"eye", "moisture"}), "words: cut where a lowercase letter meets an uppercase one");
    check(is(wordsOf("Eyelashes"), {"eyelashes"}), "words: a word is not cut inside");
    check(is(wordsOf("N00_000_00_EyeWhite_00_EYE"), {"n", "eye", "white", "eye"}), "words: digits part words, capitals in a row stay one");
    check(wordsOf("").empty() && wordsOf("__12__").empty(), "words: a name with no letter has none");
}

void checkNames() {
    // A FIGURE of the native format: the eyeball's zones ride the eye bones, the lashes the head.
    checkModel("a figure", {
        {"Torso", On::Body, solid(), Is::Nothing},
        {"Face", On::Head, solid(), Is::Nothing},
        {"Lips", On::Head, solid(), Is::Outlined},
        {"Nipples", On::Body, solid(), Is::Outlined},
        {"EyeSocket", On::Head, solid(), Is::Nothing},
        {"Sclera", On::EyeBone, solid(), Is::White},
        {"Irises", On::EyeBone, solid(), Is::Iris},
        {"Pupils", On::EyeBone, solid(), Is::Pupil},
        {"Cornea", On::EyeBone, shell(), Is::Eye},
        {"EyeMoisture", On::EyeBone, shell(), Is::Eye},
        {"Eyelashes", On::Head, card(), Is::Lashes},
        {"Fingernails", On::Body, solid(), Is::Nothing},
    });
    // AN OLDER FIGURE: a painted reflection shell and a tear line over the eye, a cornea that is
    // a masked card — all three left out of a cartoon.
    checkModel("an older figure", {
        {"Sclera", On::EyeBone, solid(), Is::White},
        {"Irises", On::EyeBone, solid(), Is::Iris},
        {"Pupils", On::EyeBone, solid(), Is::Pupil},
        {"EyeReflection", On::EyeBone, card(), Is::Dressing},
        {"Tear", On::Head, blended(0.0f), Is::Dressing},
        {"Cornea", On::EyeBone, card(), Is::EyeAndDressing},
        {"Eyelashes", On::Head, card(), Is::Lashes},
        {"Eyebrows", On::Head, card(), Is::Brow},
    });
    // A GAME RIG: one zone an eye, its shells named beside it.
    checkModel("a game rig", {
        {"Std_Skin_Head", On::Head, solid(), Is::Nothing},
        {"Std_Eye_L", On::EyeBone, solid(), Is::Eye},
        {"Std_Eye_R", On::EyeBone, solid(), Is::Eye},
        {"Std_Cornea_L", On::EyeBone, shell(), Is::Eye},
        {"Std_Eye_Occlusion_L", On::Head, card(), Is::Dressing},
        {"Std_Tearline_R", On::Head, card(), Is::Dressing},
        {"Std_Eyelash", On::Head, card(), Is::Lashes},
        {"Std_Upper_Teeth", On::Head, solid(), Is::Nothing},
    });
    // A zone that rides an eye bone and is NOT the eyeball: every word that says so.
    checkModel("what a rig hangs on an eye bone", {
        {"Eye", On::EyeBone, solid(), Is::Eye},
        {"Lashes_Upper", On::EyeBone, card(), Is::Lashes},
        {"Tears", On::EyeBone, blended(0.4f), Is::Dressing},
        {"Tearline", On::EyeBone, card(), Is::Dressing},
        {"Eyelid", On::EyeBone, solid(), Is::Nothing},
        {"Eye_Shadow", On::EyeBone, solid(), Is::Nothing},
        {"Eye_Liner", On::EyeBone, solid(), Is::Nothing},
        {"Eye_Line", On::EyeBone, card(), Is::Nothing},
        {"Eye_Cover", On::EyeBone, solid(), Is::Nothing},
        {"Lens_Piece", On::EyeBone, solid(), Is::Nothing},
    });
    // AN AVATAR whose eye materials are named with two words: the iris at its word, the white
    // by "eye" + "white".
    checkModel("an avatar", {
        {"N00_000_00_EyeIris_00_EYE", On::Head, solid(), Is::Iris},
        {"N00_000_00_EyeWhite_00_EYE", On::Head, solid(), Is::White},
        {"N00_000_00_EyeHighlight_00_EYE", On::Head, card(), Is::Eye},
        {"N00_000_00_FaceEyeline_00_FACE", On::Head, card(), Is::Nothing},
        {"N00_000_00_FaceEyelash_00_FACE", On::Head, card(), Is::Lashes},
        {"N00_000_00_FaceBrow_00_FACE", On::Head, card(), Is::Brow},
        {"N00_000_00_Body_00_SKIN", On::Body, solid(), Is::Nothing},
        {"N00_001_01_Tops_01_CLOTH_White", On::Body, solid(), Is::Nothing},
    });
    // The white is taken at its word only where the model also names an iris: with none, the
    // iris may well be painted on the white.
    checkModel("an avatar with no iris zone", {
        {"Avatar_eye", On::Head, solid(), Is::Eye},
        {"Avatar_eye_white", On::Head, solid(), Is::Eye},
    });
    checkModel("a figure with a sclera and no iris zone", {
        {"Sclera", On::EyeBone, solid(), Is::Eye},
        {"Cornea", On::EyeBone, shell(), Is::Eye},
    });
    // A clear shell names no PART, whatever its name: it is no part of what is drawn under it.
    checkModel("a see-through iris shell", {
        {"Irises", On::EyeBone, solid(), Is::Iris},
        {"Iris_Shell", On::EyeBone, shell(), Is::Eye},
        {"Sclera_Faded", On::EyeBone, blended(0.5f), Is::Eye},
        {"Sclera", On::EyeBone, solid(), Is::White},
    });
}

void checkNotAnEye() {
    // "eye" in a name that is no eye: clothes and accessories on a character WITH eyes.
    checkModel("accessories", {
        {"Eyes", On::EyeBone, solid(), Is::Eye},
        {"Eye_Mask", On::Head, solid(), Is::Nothing},
        {"Sleep_Masks", On::Head, solid(), Is::Nothing},
        {"Hook_and_Eye", On::Body, solid(), Is::Nothing},
        {"Eye_Hooks", On::Body, solid(), Is::Nothing},
        {"EyeGlasses", On::Head, blended(0.3f), Is::Nothing},
        {"Eyewear_Frame", On::Head, solid(), Is::Nothing},
        {"Eye_Patch", On::Head, solid(), Is::Nothing},
        {"EyeMakeup", On::Head, card(), Is::Nothing},
        {"Eye_Bags", On::Head, solid(), Is::Nothing},
        {"Eyelets", On::Body, solid(), Is::Nothing},
    });
}

void checkDressingNeedsAnEye() {
    // THE DEFECT THIS TOOL WAS MADE WITH: a see-through zone named as dressing was left out of a
    // cartoon on ANY model. A prop has no eye: its zones are its own.
    checkModel("a prop (no eye, no rig)", {
        {"Frame", On::Head, solid(), Is::Nothing},
        {"Window_Reflection", On::Head, blended(0.3f), Is::Nothing},
        {"Lens_Reflections", On::Head, shell(), Is::Nothing},
        {"Ground_Occlusion", On::Head, card(), Is::Nothing},
    });
    // On a character, the same names off the head are a garment's or a prop's in her hand.
    checkModel("a clothed character", {
        {"Std_Eye_L", On::EyeBone, solid(), Is::Eye},
        {"Std_Eye_Occlusion_L", On::Head, card(), Is::Dressing},
        {"Shirt_Tear", On::Body, card(), Is::Nothing},
        {"Visor_Reflection", On::Body, blended(0.4f), Is::Nothing},
        {"Belt_Occlusion", On::Body, card(), Is::Nothing},
    });
    // A STATIC character (no rig can say where a zone is): the names decide, and her eye makes
    // the dressing hers.
    checkModel("a static character", {
        {"Eye_L", On::Head, solid(), Is::Eye},
        {"Tearline_L", On::Head, card(), Is::Dressing},
        {"Eye_Occlusion_L", On::Head, card(), Is::Dressing},
    });
    // Dressing is a SEE-THROUGH shell: an opaque zone of that name is drawn.
    checkModel("an opaque zone named as dressing", {
        {"Eye", On::EyeBone, solid(), Is::Eye},
        {"Occlusion", On::Head, solid(), Is::Nothing},
    });
}

void checkRulesApart() {
    using namespace pose::zoneclass;
    check(drawnHairZone("Eyelashes") == 1 && drawnHairZone("Lash_Lower") == 1 && drawnHairZone("Brows") == 2 && drawnHairZone("EyeBrow") == 2 &&
              drawnHairZone("Hair") == 0,
          "lashes and brows by their words, hair is neither");
    check(drawnHairZone("Brow_Lashes") == 2 && drawnHairZone("Lash_Brow") == 1, "... the first word that says either decides");
    check(isOutlinedZone("Lips") && isOutlinedZone("Lip_Upper") && isOutlinedZone("Areolae") && !isOutlinedZone("Lipstick") && !isOutlinedZone("Slip"),
          "outlined features by whole words (a lipstick and a slip are neither)");
    check(isCorneaZone("Cornea") && isCorneaZone("Std_Cornea_L") && !isCorneaZone("Corneal"), "a cornea by its word");
    check(eyePartZone("Sclera") == ToonEyeParts::kWhite && eyePartZone("Iris_L") == ToonEyeParts::kIris && eyePartZone("Pupils") == ToonEyeParts::kPupil &&
              eyePartZone("Eye") == ToonEyeParts::kUnknown,
          "an eyeball's part by its word");
    check(eyePartZone("EyeWhite") == ToonEyeParts::kWhite && eyePartZone("eye_whites") == ToonEyeParts::kWhite &&
              eyePartZone("White") == ToonEyeParts::kUnknown && eyePartZone("Shirt_White") == ToonEyeParts::kUnknown,
          "the white by two words: \"white\" alone is a color");
    check(eyePartZone("EyeWhite_Iris") == ToonEyeParts::kIris, "... and a part's own word comes before it");
    check(isEyeSurfaceZone("Anything", true) && !isEyeSurfaceZone("Anything", false), "a zone on an eye bone is an eye surface whatever its name");
    check(isEyeSurfaceZone("Eyeball", false) && isEyeSurfaceZone("Left_Iris", false) && isEyeSurfaceZone("Eyes", false),
          "... and without a rig, one named as the eyeball or a part of it");
    check(isEyeDressingZone("Tear") && isEyeDressingZone("Tears") && isEyeDressingZone("EyeReflection") && isEyeDressingZone("Occlusion") &&
              !isEyeDressingZone("Teardrop") && !isEyeDressingZone("Reflector"),
          "dressing by whole words");
    // Every dressing word, lash word and brow word keeps a zone on an eye bone from being the
    // eyeball's surface: the lists cannot drift apart again.
    bool beside = true;
    for (const char* name : {"occlusion", "tearline", "tear", "tears", "reflection", "reflections", "lash", "lashes", "eyelash", "eyelashes",
                             "brow", "brows", "eyebrow", "eyebrows"}) {
        beside = beside && !isEyeSurfaceZone(name, true);
    }
    check(beside, "every dressing, lash and brow word is beside the eye");
}

/// What the tool says of itself: for --help, and for an argument it does not know.
const char* const kUsage =
    "usage: PoseStudioZoneClassCheck    the checks of the cartoon renderer's zone rules (CTest zone-class-check); it takes no arguments\n";

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {}, kUsage); code >= 0) {
        return code;
    }
    checkWords();
    checkNames();
    checkNotAnEye();
    checkDressingNeedsAnEye();
    checkRulesApart();
    return checktool::finish();
}
