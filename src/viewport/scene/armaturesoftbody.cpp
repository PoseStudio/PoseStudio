// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armaturesoftbody.cpp
 * @brief THE SOFT BODY's common entry points: what the drag tick, the settle, the fall, the landing
 *        and the Soft Body Physics tab call for ALL ITS PARTS TOGETHER — one tick, the landing's
 *        kick, the settle, "still moving", the settings applied — the set-up of the delta fields
 *        the Model bakes at import, the weights the GPU blends them by (softBodyWeight: the one
 *        table of the fields' indices), and the acceleration reader every mass reads its joint's
 *        jolt with.
 *
 * The parts themselves:
 *   armaturebreasts.cpp      the mass a breast is, on a pectoral bone (a turn of its skin transform)
 *   armaturebreastfield.cpp  the same mass on a rig with no breast bone: a delta field
 *   armaturebuttocks.cpp     the cheeks: a delta field, jiggling with the hips
 *   armaturethighs.cpp       the thighs' flesh: a delta field, jiggling with the legs
 *   armaturefoldcontact.cpp  FOLD CONTACT at the knees and the elbows: no mass — a baked field per
 *                            fold angle, weighted by the pose
 * Each has its own model and tuning: the breasts' integrator (a floor, a wall, a tether) is
 * deliberately not the delta-field masses' (armaturesoftbodyshared.h has the one step the cheeks
 * and the thighs share). OFF unless the Soft Body Physics tab turns a part on (softbodysettings.h):
 * the IK harness runs the engine as it was. Qt-free (std + GLM).
 */

#include "armature.h"
#include "armaturesoftbodyshared.h" // the acceleration reader's levers and the dead band's knee

#include "ikmath.h" // normalizedFrame
#include "softbodysettings.h"

#include "envlever.h"

#include <algorithm>
#include <cmath>

namespace pose {

glm::vec3 Armature::worldInBoneFrame(int bone, const glm::vec3& world) const {
    // The model transform's ROTATION taken off first (a figure's Scale is no part of gravity's or a
    // jolt's size: a scaled figure hangs and jiggles as she does unscaled); the bone's rotation is
    // its world rotation away from the bind (binds are translation-only).
    const glm::mat3 toModel = glm::transpose(transformRotation());
    const glm::mat3 frame = normalizedFrame(m_poseGlobal[static_cast<std::size_t>(bone)]);
    return glm::transpose(frame) * (toModel * world);
}

void Armature::setupSoftBodyFields() {
    if ((m_buttocksReady && m_breastFieldsReady && m_foldsReady && m_thighsReady && m_breastsReady) || m_bodyMesh.empty() || !ensureIkRig()) {
        return;
    }
    if (!m_buttocksReady) {
        setupButtocks();
    }
    if (!m_thighsReady) {
        setupThighs(); // (armaturethighs.cpp: the thighs' flesh)
    }
    if (!m_breastFieldsReady) {
        setupBreastFields(); // (armaturebreastfield.cpp: a breast no pectoral bone carries)
    }
    if (!m_foldsReady) {
        setupFoldContacts(); // (armaturefoldcontact.cpp: the knees and the elbows)
    }
    if (!m_breastsReady) {
        // THE BREASTS THEMSELVES, whether or not the tab has them on: their squash's delta fields
        // (armaturebreastsquash.cpp) are baked into the vertex data once, at the import, and need
        // to know where each breast's body stands. (Off, nothing reads them: every use asks the switch.)
        setupBreasts();
    }
}

bool Armature::applySoftBodySettings() {
    if (softbody::breastMotion()) {
        if (!m_breastsReady && !m_bodyMesh.empty() && ensureIkRig()) {
            setupBreasts();
        }
    }
    if (!softbody::breastMotion()) {
        // (Off, nothing reads the contact, and nothing keeps it: a push, its shape and the memory of
        // which limb held the breast up would wait through any posing done meanwhile, and be read
        // from when the breasts are switched on again.)
        forgetBreastContacts();
    }
    updateBreastGive(); // (how far a limb may sink into a breast follows the switch and the Softness: armaturebreastcontact.cpp)
    settleBreasts(); // (the spring, its reader and the effective gravity at rest: a dial turned mid-bounce otherwise drew the rest pose with a stale jolt)
    settleButtocks(); // (the buttocks' field exists from the import; off, its weights read 0)
    settleThighs();   // (the thighs' likewise)
    // THE HAIR'S SETTINGS: her own hair's, and the hair of every armature that follows her (a hair
    // attached to her, a model of its own: armaturehair.cpp).
    const bool hairWoken = applyAllHairSettings();
    computeSkinMatrices(); // (on: the resting swing; off: the bind's pectorals again)
    return hairWoken;
}

bool Armature::tickSoftBody(float dt) {
    // ONE TICK OF THE SOFT BODY: the breasts (armaturebreasts.cpp), the buttocks
    // (armaturebuttocks.cpp) and the thighs (armaturethighs.cpp), then the skin matrices once —
    // the breasts' skin transform, and the version bump the corrective weights (the buttocks' and
    // the thighs' fields) are re-read on at the next recorded frame.
    // TWO LENGTHS OF ONE TICK (2026-12-01). The springs are integrated over at most a twentieth of
    // a second (`dt`, clamped: a frame stall must not become one giant step), but the acceleration
    // readers difference the joints' places over the time they REALLY travelled (`readDt`): the
    // fall and the landing pass wall-clock time, and divided by the clamped length a 200 ms frame
    // of a fall read four times its speed — 14 g of jolt that never happened, thrown at the caps
    // and thrown back by the next frame. At a 60 Hz tick the two are one number.
    const float readDt = std::max(dt, 1.0f / 240.0f);
    dt = std::min(readDt, 1.0f / 20.0f);
    const bool breasts = softbody::breastMotion() && m_breastsReady && !m_breasts.empty();
    const bool buttocks = softbody::buttockMotion() && m_buttocksReady && !m_buttocks.empty();
    const bool thighs = softbody::thighMotion() && m_thighsReady && !m_thighs.empty();
    const bool hair = anyHairToTick(); // (hers, and the hair of every armature that follows her)
    if (!breasts && !buttocks && !thighs && !hair) {
        return false;
    }
    bool moving = false;
    if (breasts) {
        tickBreasts(dt, readDt, moving);
    }
    if (buttocks) {
        tickButtocks(dt, readDt, moving);
    }
    if (thighs) {
        tickThighs(dt, readDt, moving);
    }
    if (hair) {
        tickAllHair(dt, moving); // (armaturehair.cpp: the head as the pose has it; the joints written by the skin matrices)
    }
    computeSkinMatrices();
    return moving;
}

glm::vec3 armaturestate::SoftBodyAccelReader::sample(const glm::vec3& p, float dt, float velSmooth, float accelSmooth, float deadG,
                                                float maxG, float& magOut) {
    // THE SMOOTHING IS PER SECOND: each share is a 60 Hz tick's, and a sample over another length
    // takes as much as that many ticks would (1 - (1 - a)^(dt x 60)). The fall and the landing
    // tick on the wall clock, and taken per sample the filters' time in seconds — the dead band,
    // what a landing's stop reads as — went with the frame rate. A 60 Hz tick (every drag's, and
    // every scripted run's) is the share as it stands, to the bit.
    const float ticks = dt * 60.0f;
    if (std::abs(ticks - 1.0f) > 1.0e-4f && ticks > 0.0f) {
        velSmooth = 1.0f - std::pow(1.0f - glm::clamp(velSmooth, 0.0f, 1.0f), ticks);
        accelSmooth = 1.0f - std::pow(1.0f - glm::clamp(accelSmooth, 0.0f, 1.0f), ticks);
    }
    if (samples == 0 && fromRest && !kSoftBodyReaderColdStart) {
        // (A sequence's first sample, of a body that stood still: the place, and a velocity of nothing.)
        pos = p;
        vel = accel = glm::vec3(0.0f);
        samples = 2;
        fromRest = false;
        magOut = 0.0f;
        return glm::vec3(0.0f);
    }
    glm::vec3 raw(0.0f);
    if (samples >= 1) {
        const glm::vec3 velRaw = (p - pos) / dt;
        const glm::vec3 v = samples >= 2 ? glm::mix(vel, velRaw, velSmooth) : velRaw;
        if (samples >= 2) {
            raw = (v - vel) / dt;
        }
        vel = v;
    }
    pos = p;
    ++samples;
    constexpr float g = 9.81f;
    accel = glm::mix(accel, raw / g, accelSmooth);
    glm::vec3 felt = accel;
    float     mag = glm::length(felt);
    if (mag < deadG) {
        felt = glm::vec3(0.0f);
        mag = 0.0f;
    } else {
        if (!kSoftBodyDeadBandHard && mag < deadG * kSoftBodyDeadBandKnee) {
            const float knee = glm::smoothstep(deadG, deadG * kSoftBodyDeadBandKnee, mag); // (the band's knee: armaturesoftbodyshared.h)
            felt *= knee;
            mag *= knee;
        }
        if (mag > maxG) {
            felt *= maxG / mag;
            mag = maxG;
        }
    }
    magOut = mag;
    return felt;
}

void Armature::kickSoftBody(float impactSpeed) {
    kickBreasts(impactSpeed);
    kickButtocks(impactSpeed);
    kickThighs(impactSpeed);
}

void Armature::settleSoftBody() {
    const bool was = m_breastDynamic || m_buttockDynamic || m_thighDynamic;
    settleBreasts();
    settleButtocks();
    settleThighs();
    // THE HAIR STOPS WHERE IT IS: a sequence that ends ends at rest (the soft tail's last tick, a
    // drag's end in the harness), and the hair lies where it came to rest — on a shoulder, behind
    // it. Put back at the rest the pose would give it from scratch it could land on the other side
    // of the shoulder. A pose that JUMPED re-poses it (reposeHair, at applyPose and the utilities).
    stopAllHair(); // (hers, and a hair attached to her with it)
    if (was) {
        computeSkinMatrices(); // (the resting displacement; the buttocks' and the thighs' weights back to 0)
    }
}

bool Armature::softBodyMoving() const {
    return breastsMoving() || buttocksMoving() || thighsMoving() || anyHairMoving();
}

void Armature::primeSoftBody() {
    if (m_breastDynamic || m_buttockDynamic || m_thighDynamic || anyHairRunning()) {
        return; // (a sequence is running: it feels what comes next as it is)
    }
    // A tick of a body at rest: each part starts a sequence (its readers at the place they stand,
    // still; the breasts' free mass at its rest) and nothing moves. The pose change that follows is
    // read by the next tick as motion — and the breasts' mass, left at THIS pose's rest, lags the
    // new one and swings to it.
    tickSoftBody(1.0f / 60.0f); // (a 60 Hz tick: the window's soft tail and every drag tick at it)
}

// softBodyWeight decodes an index by these: the folds' block is kMaxFolds x kFoldFields wide,
// a press and a swell per rung, and the thighs' indices begin where it ends.
static_assert(Armature::kSoftBodyThighBase == Armature::kSoftBodyFoldBase + Armature::kMaxFolds * Armature::kFoldFields &&
                  Armature::kFoldFields == 2 * Armature::kFoldSamples,
              "the soft-body corrective indices: the folds' block, then the thighs'");

float Armature::softBodyWeight(int index) const {
    if (index >= kSoftBodySquashBase) {
        // A breast's squash (armaturebreastsquash.cpp): side × 6 + the strain's component — the
        // strain itself, a number: the field's deltas are the levers it acts on.
        const int k = index - kSoftBodySquashBase;
        return k < kSoftBodySquashFields ? breastSquashField(k / 6, k % 6) : 0.0f;
    }
    if (index >= kSoftBodyThighBase) {
        // A thigh's field (armaturethighs.cpp): thigh × 3 + the bind axis.
        const int k = index - kSoftBodyThighBase;
        return k < kSoftBodyThighFields ? thighDisplacement(k / 3, k % 3) : 0.0f;
    }
    if (index >= kSoftBodyFoldBase) {
        // A fold's contact field (armaturefoldcontact.cpp): fold × kFoldFields + the rung for its
        // press, kFoldSamples further on for its swell. Its
        // weight is the POSE's — a hat about the rung's angle — not a mass's displacement.
        const int k = index - kSoftBodyFoldBase;
        const int r = k % kFoldFields;
        return foldContactWeight(k / kFoldFields, r % kFoldSamples, r >= kFoldSamples);
    }
    if (index >= kSoftBodyBreastBase) {
        // A boneless breast's field (armaturebreastfield.cpp): side × 3 + the chest axis.
        // (For a breast a BONE carries the same three fields hold its CARRY: what a limb's push
        // moves the breast's body by beyond its skin weights — armaturebreastsquash.cpp.)
        const int k = index - kSoftBodyBreastBase;
        return k < kSoftBodyBreastFields ? breastFieldDisplacement(k / 3, k % 3) + breastCarryField(k / 3, k % 3) : 0.0f;
    }
    if (!softbody::buttockMotion() || !m_buttocksReady || !m_buttockDynamic || index < 0) {
        return 0.0f;
    }
    const int cheek = index / 2;
    const int axis = index % 2;
    if (cheek < 0 || static_cast<std::size_t>(cheek) >= m_buttocks.size()) {
        return 0.0f;
    }
    return m_buttocks[static_cast<std::size_t>(cheek)].disp[axis];
}

} // namespace pose
