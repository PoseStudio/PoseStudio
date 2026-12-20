// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file zoneclass.h
 * @brief WHAT A MATERIAL ZONE IS TO THE CARTOON RENDERER — an eyeball's surface and which part of
 *        it, a feature a drawing outlines, lashes, a brow, an eye's dressing — read off the
 *        zone's NAME and a few facts of its surface (pure std: no GLM, no Vulkan, no Qt).
 *
 * The cartoon renderer (scene/toonsettings.h, mesh.frag's toonShade) draws some surfaces its own
 * way: an eye as a drawing has it, lips and a nipple with a pen's line round them, lashes as one
 * stroke, a brow as one shape, and the see-through shells a photoreal eye wears not at all. No
 * file format says which zone is which, so it is read from what every format does carry: the
 * zone's name, as its author typed it ("Sclera", "Std_Eye_L", "EyeMoisture", "Eyelashes"), with
 * the rig's word where there is one (a zone whose skin rides an EYE bone — the rig standard's
 * role, scene/ik/rigroles.h).
 *
 * WHERE IT FITS: Model's constructor (model.cpp) calls classifyZone() once per mesh, then
 * settleModelZones() over the model's meshes together, and hands each Mesh its ZoneClass
 * (Mesh::setZoneClass). Nothing else reads zone names. The rules live here, apart from the
 * Model, so that they can be read — and tested — without a device: they are tables of English
 * words (the names are English by the formats' own convention) and a handful of lines.
 *
 * TO TEACH IT A NAME: add the word to the table it belongs in (zoneclass.cpp), in lowercase,
 * singular and plural. A name is cut into words first (wordsOf), so "Eye_Mask" is the words
 * `eye` and `mask`, and a table entry matches a whole word, never a part of one.
 */

#ifndef ZONECLASS_H
#define ZONECLASS_H

#include <string>
#include <vector>

namespace pose {
namespace zoneclass {

/// What classifyZone needs to know of a zone's surface besides its name (the Mesh's own
/// readings: Mesh::isTransparent, hasOpacityMask, isTransmissive and its material's opacity).
struct ZoneSurface {
    bool  transparent = false;    ///< Drawn in the see-through pass (translucent, masked or transmitting).
    bool  hasOpacityMask = false; ///< Its shape is (partly) an opacity mask.
    bool  transmissive = false;   ///< It transmits light (glass, a clear shell).
    float opacity = 1.0f;         ///< The material's opacity, 0..1.
};

/// What one zone is to the cartoon renderer (Mesh keeps it: isEyeSurface, eyePart,
/// isOutlinedZone, isLashZone, isBrowZone, isEyeDressing say what each means for the drawing).
struct ZoneClass {
    bool eyeSurface = false;  ///< A surface of an eyeball: the white, the iris, the pupil, the clear shells.
    bool outlined = false;    ///< A feature a drawing outlines: lips, a nipple.
    bool lashes = false;      ///< A figure's lashes.
    bool brow = false;        ///< A brow that is a mesh of its own.
    bool eyeDressing = false; ///< A see-through shell a photoreal eye wears, which a drawn eye has not.
    int  eyePart = 0;         ///< Which part of the eyeball an eye surface is: a ToonEyeParts constant (0 = not said).
};

/// One zone's class from its @p name, whether its skin rides an EYE bone of the rig
/// (@p ridesEyeBone: false for a static model and for a rig with no eye bones), whether it is
/// where an eye can be (@p onHead: its skin rides the head, the face rig or an eye bone — and
/// true where no rig can say: a static model, a rig whose head the standard's roles did not
/// find) and @p surface.
ZoneClass classifyZone(const std::string& name, bool ridesEyeBone, bool onHead, const ZoneSurface& surface);

/// The rules that take the WHOLE model: applied to the classes of one model's zones, in place,
/// after each has been classified by itself. (The white of an eye is taken at its zone's word
/// only where the model also names an iris; a model with no eye surface has no eye dressing.)
void settleModelZones(std::vector<ZoneClass>& zones);

// --- The rules one by one (classifyZone is their only caller in the application; a test reads
// --- them apart). zoneclass.cpp has each one's reasoning beside its table.

/// A zone's name as lowercase words: cut at everything that is no letter and where a lowercase
/// letter meets an uppercase one.
std::vector<std::string> wordsOf(const std::string& name);
/// Whether a zone is a surface of an eyeball, by the rig's word (@p ridesEyeBone) and its name.
bool isEyeSurfaceZone(const std::string& name, bool ridesEyeBone);
/// Which part of the eyeball a zone's name says it is: a ToonEyeParts constant (0 = it does not say).
int eyePartZone(const std::string& name);
/// Whether a zone's name says it is an eye's dressing (the lids' shadow, a tear line, a painted reflection).
bool isEyeDressingZone(const std::string& name);
/// Whether a zone's name says it is a cornea.
bool isCorneaZone(const std::string& name);
/// 0 neither, 1 lashes, 2 a brow, by the zone's name.
int drawnHairZone(const std::string& name);
/// Whether a zone's name says it is a feature a drawing outlines (lips, a nipple).
bool isOutlinedZone(const std::string& name);

} // namespace zoneclass
} // namespace pose

#endif // ZONECLASS_H
