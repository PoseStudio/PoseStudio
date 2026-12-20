// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file zoneclass.cpp
 * @brief The cartoon renderer's zone-name rules: a name cut into words, the tables of words, and
 *        the one classification a Model applies to each of its meshes. See zoneclass.h.
 */

#include "zoneclass.h"

#include "toonmap.h" // ToonEyeParts: the constants an eyeball's part is named by (pure std)

#include <algorithm>
#include <cstddef>

namespace pose {
namespace zoneclass {

// A zone's name as lowercase words: cut at everything that is no letter and where a lowercase
// letter meets an uppercase one ("Std_Eye_L" -> std eye l, "EyeMoisture" -> eye moisture,
// "Eyelashes" -> eyelashes).
std::vector<std::string> wordsOf(const std::string& name) {
    std::vector<std::string> words;
    std::string              word;
    char                     previous = 0;
    for (const char c : name) {
        const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        const bool upper = c >= 'A' && c <= 'Z';
        if (!letter || (upper && previous >= 'a' && previous <= 'z')) {
            if (!word.empty()) {
                words.push_back(word);
                word.clear();
            }
        }
        if (letter) {
            word.push_back(upper ? static_cast<char>(c - 'A' + 'a') : c);
        }
        previous = c;
    }
    if (!word.empty()) {
        words.push_back(word);
    }
    return words;
}

namespace {

// THE WORDS, EACH TYPED ONCE. A rule below asks whether a name holds a word of one table; what
// lies BESIDE the eye — and so is no surface of the eyeball, whatever bone it rides — is the
// lashes', the brows' and the dressing's words and the table of the rest (besideTheEye), never a
// second list of them: typed twice, a word added to one list and not the other made a zone that
// rides an eye bone an eye SURFACE (lit flat, given an eye's cartoon map) instead of what it is.

/// Lashes (drawnHairZone).
const char* const kLashes[] = {"lash", "lashes", "eyelash", "eyelashes"};
/// A brow (drawnHairZone).
const char* const kBrows[] = {"brow", "brows", "eyebrow", "eyebrows"};
/// An eye's dressing (isEyeDressingZone): the lids' shadow on the eyeball and the tear line —
/// and a painted REFLECTION: older figures wear a shell over the eye with a window's reflection
/// painted on it — cut solid in a cartoon it is white blots across the iris, and a drawn eye
/// has its catchlight.
const char* const kDressing[] = {"occlusion", "tearline", "tear", "tears", "reflection", "reflections"};
/// What else lies beside the eye and is named with it: an eye socket's skin, an eyelid, eye
/// shadow, a pair of glasses — and what is named with the word and is no eye at all: a sleep or
/// masquerade MASK, a corset's HOOK and eye, an eye LINE (a liner's card), an eye COVER, an eye
/// PIECE. (Taken for an eyeball, such a zone is lit flat, whitened, and given an iris, a pupil
/// and a catchlight wherever its picture has a round patch.)
const char* const kOtherBeside[] = {"lid",  "lids",  "eyelid", "eyelids", "socket", "sockets", "shadow", "liner", "glass",
                                    "glasses", "wear", "patch", "makeup", "bag", "bags", "mask", "masks", "hook",
                                    "hooks", "line", "lines", "cover", "covers", "piece", "pieces"};
/// The word "eye" itself.
const char* const kEye[] = {"eye", "eyes"};

/// Whether one of @p words is one of the @p count words of @p list.
bool hasWord(const std::vector<std::string>& words, const char* const* list, std::size_t count) {
    for (const std::string& word : words) {
        for (std::size_t i = 0; i < count; ++i) {
            if (word == list[i]) {
                return true;
            }
        }
    }
    return false;
}
template <std::size_t N>
bool hasWord(const std::vector<std::string>& words, const char* const (&list)[N]) {
    return hasWord(words, list, N);
}

/// drawnHairZone, of a name already cut into words: 0 neither, 1 lashes, 2 a brow — by the
/// FIRST word that says either.
int drawnHairOf(const std::vector<std::string>& words) {
    for (const std::string& word : words) {
        for (const char* lash : kLashes) {
            if (word == lash) {
                return 1;
            }
        }
        for (const char* brow : kBrows) {
            if (word == brow) {
                return 2;
            }
        }
    }
    return 0;
}

/// The name says the zone is something BESIDE the eye, not a surface of the eyeball.
bool besideTheEye(const std::vector<std::string>& words) {
    return drawnHairOf(words) != 0 || hasWord(words, kDressing) || hasWord(words, kOtherBeside);
}

} // namespace

// WHICH MESHES ARE AN EYEBALL'S SURFACES (Mesh::isEyeSurface): a zone whose skin rides an EYE
// bone (the rig standard's role: @p ridesEyeBone) — the white, the iris, the pupil, the clear
// shells — unless its name says it is something BESIDE the eye that a rig may hang on the same
// bone (lashes, a tear line); or, where no rig says (a static model, a rig with no eye bones), a
// zone NAMED as one: an anatomical word of the eye, or "eye" itself with no word that makes it
// something else (an eye socket's skin, an eyelid, eye shadow, a pair of glasses).
bool isEyeSurfaceZone(const std::string& name, bool ridesEyeBone) {
    static const char* const kOfTheEye[] = {"sclera", "scleras", "iris", "irises", "pupil", "pupils", "cornea", "corneas", "eyeball",
                                            "eyeballs"};
    const std::vector<std::string> words = wordsOf(name);
    if (besideTheEye(words)) {
        return false;
    }
    if (ridesEyeBone || hasWord(words, kOfTheEye)) {
        return true;
    }
    return hasWord(words, kEye);
}

// WHICH PART OF THE EYEBALL A ZONE IS (Mesh::eyePart), by the zone's name: ToonEyeParts'
// kWhite / kIris / kPupil, or kUnknown. One word says it — the first that names a part — or,
// for the white, two: avatars name their eye materials "EyeIris", "EyeWhite", "EyeHighlight",
// and "white" alone is a color (a white shirt), so it is the white of an eye only beside "eye".
int eyePartZone(const std::string& name) {
    static const char* const kWhite[] = {"sclera", "scleras", "sclerae"};
    static const char* const kIris[] = {"iris", "irises"};
    static const char* const kPupil[] = {"pupil", "pupils"};
    static const char* const kWhiteOfTheEye[] = {"white", "whites"};
    const std::vector<std::string> words = wordsOf(name);
    for (const std::string& word : words) {
        for (const char* iris : kIris) {
            if (word == iris) {
                return ToonEyeParts::kIris;
            }
        }
        for (const char* pupil : kPupil) {
            if (word == pupil) {
                return ToonEyeParts::kPupil;
            }
        }
        for (const char* white : kWhite) {
            if (word == white) {
                return ToonEyeParts::kWhite;
            }
        }
    }
    if (hasWord(words, kEye) && hasWord(words, kWhiteOfTheEye)) {
        return ToonEyeParts::kWhite;
    }
    return ToonEyeParts::kUnknown;
}

// WHICH ZONES ARE AN EYE'S DRESSING (Mesh::isEyeDressing), by the zone's name: the lids' shadow
// on the eyeball and the tear line. THE NAME IS NOT ENOUGH BY ITSELF — the words are ordinary
// ones (a window's reflection, a floor's occlusion card, a tear in a garment), and a zone that
// is taken for dressing is LEFT OUT of a cartoon altogether: classifyZone asks also that the
// zone be where an eye can be, and settleModelZones that the model have an eye.
bool isEyeDressingZone(const std::string& name) {
    return hasWord(wordsOf(name), kDressing); // (the table, above, says what each word is)
}

// A zone named as the eye's clear front: a cornea.
bool isCorneaZone(const std::string& name) {
    for (const std::string& word : wordsOf(name)) {
        if (word == "cornea" || word == "corneas") {
            return true;
        }
    }
    return false;
}

// WHICH ZONES ARE LASHES, AND WHICH A BROW (Mesh::isLashZone / isBrowZone), by the zone's name:
// 0 neither, 1 lashes, 2 a brow.
int drawnHairZone(const std::string& name) {
    return drawnHairOf(wordsOf(name));
}

// WHICH ZONES A DRAWING OUTLINES AS FEATURES (Mesh::isOutlinedZone): the ones a figure's
// materials set apart from the skin and a pen goes round — lips, a nipple. By the zone's name:
// where a model has no such zone the feature is found in the texture instead, if at all.
bool isOutlinedZone(const std::string& name) {
    static const char* const kOutlined[] = {"lip", "lips", "nipple", "nipples", "areola", "areolae", "areolas"};
    for (const std::string& word : wordsOf(name)) {
        for (const char* outlined : kOutlined) {
            if (word == outlined) {
                return true;
            }
        }
    }
    return false;
}

ZoneClass classifyZone(const std::string& name, bool ridesEyeBone, bool onHead, const ZoneSurface& surface) {
    // The eyeballs' surfaces, the zones outlined as features, the lashes and the brows
    // (isEyeSurfaceZone, isOutlinedZone and drawnHairZone above). An eye surface is nothing else.
    ZoneClass zone;
    zone.eyeSurface = isEyeSurfaceZone(name, ridesEyeBone);
    zone.outlined = !zone.eyeSurface && isOutlinedZone(name);
    const int drawnHair = zone.eyeSurface ? 0 : drawnHairZone(name);
    zone.lashes = drawnHair == 1;
    zone.brow = drawnHair == 2;
    // An eye's dressing: a see-through zone NAMED as one, on the head (a prop's "Lens_Reflection",
    // a garment's "Tear" decal on the chest are neither).
    zone.eyeDressing = !zone.eyeSurface && onHead && surface.transparent && isEyeDressingZone(name);
    // (... and a CORNEA that is a masked card and no clear shell — older figures lay one over
    // the iris, opaque where its mask says, for a photoreal highlight: cut solid in a cartoon
    // it shows the photographed iris over the drawn one. It is left out with the dressing.)
    if (zone.eyeSurface && surface.hasOpacityMask && !surface.transmissive && isCorneaZone(name)) {
        zone.eyeDressing = true;
    }
    // An eyeball's PART, where the zone names one — a solid surface's only (a clear shell
    // over the eye is no part of what is drawn under it).
    const bool solidEye = zone.eyeSurface && !surface.transmissive && surface.opacity >= 0.9f;
    zone.eyePart = solidEye ? eyePartZone(name) : static_cast<int>(ToonEyeParts::kUnknown);
    return zone;
}

void settleModelZones(std::vector<ZoneClass>& zones) {
    // (THE WHITE is taken at its zone's word only where the model also has a zone for the IRIS:
    // a model with a "sclera" and no iris zone may well paint the iris on the sclera.)
    const bool namesIris = std::any_of(zones.begin(), zones.end(), [](const ZoneClass& zone) { return zone.eyePart == ToonEyeParts::kIris; });
    // (A MODEL WITH NO EYE HAS NO EYE DRESSING: a see-through zone named "Window_Reflection" or
    // "Ground_Occlusion" on a prop is the prop's, and left out of a cartoon it was simply gone
    // from the picture, with nothing to say why.)
    const bool hasEye = std::any_of(zones.begin(), zones.end(), [](const ZoneClass& zone) { return zone.eyeSurface; });
    for (ZoneClass& zone : zones) {
        if (!namesIris && zone.eyePart == ToonEyeParts::kWhite) {
            zone.eyePart = ToonEyeParts::kUnknown;
        }
        if (!hasEye) {
            zone.eyeDressing = false;
        }
    }
}

} // namespace zoneclass
} // namespace pose
