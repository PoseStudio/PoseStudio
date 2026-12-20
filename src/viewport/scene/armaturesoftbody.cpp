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

namespace {
/// POSESTUDIO_HAIR_DIALS_REPOSE=1: the A/B — a Style Hold or Weight turned re-poses the hair from
/// scratch at once, as first built (applySoftBodySettings' note).
const bool kHairDialsRepose = pose::envSet("POSESTUDIO_HAIR_DIALS_REPOSE");
} // namespace

glm::vec3 Armature::worldInBoneFrame(int bone, const glm::vec3& world) const {
    // The model transform taken off first; the bone's rotation is its world rotation away from the
    // bind (binds are translation-only).
    const glm::mat3 toModel = glm::inverse(glm::mat3(m_transform));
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
    // attached to her, a model of its own: follow).
    bool hairWoken = applyHairSettings();
    for (Armature* follower : m_follow.followers) {
        hairWoken = follower->applyHairSettings() || hairWoken;
    }
    computeSkinMatrices(); // (on: the resting swing; off: the bind's pectorals again)
    return hairWoken;
}

bool Armature::applyHairSettings() {
    bool hairWoken = false;
    const bool hairSwitch = softbody::hairMotion() != m_hairSettingOn;
    if (hairSwitch || softbody::hairHold() != m_hairSettingHold || softbody::hairWeight() != m_hairSettingWeight) {
        // ITS OWN SETTINGS MOVED (a dial of the breasts must move nothing of the hair: re-posed
        // from scratch, a lock resting on a shoulder may come to rest on the other side of it).
        // The SWITCH re-poses it at once — hanging, or rigid with the head. A STYLE HOLD or a
        // WEIGHT turned with the switch on wakes it where it lies and it moves into the rest it
        // now has, ticked by the window's soft tail: a scrub of the dial is live, and costs a
        // tick a frame. (Re-posed from scratch at every step of a scrub, as first built, each step
        // waited for the hair to come to rest — 40 to 150 ms a step on a test figure lying down,
        // the scrub at a handful of frames a second.) Where the drag ticks the soft body (the
        // harness; POSESTUDIO_SOFTBODY_TAIL_IN_DRAG) nothing would tick it: re-posed. The Sway moves
        // nothing of where the hair rests: it re-poses nothing.
        m_hairSettingOn = softbody::hairMotion();
        m_hairSettingHold = softbody::hairHold();
        m_hairSettingWeight = softbody::hairWeight();
        // (Whose tail ticks a follower is the figure's: her flag, the window's soft tail or the drag.)
        const bool tailOutside = m_follow.parent != nullptr ? m_follow.parent->m_softBodyTailOutside : m_softBodyTailOutside;
        if (hairSwitch || !tailOutside || !softbody::hairMotion() || kHairDialsRepose) {
            reposeOwnHair();
        } else {
            hairWoken = wakeHair();
        }
    }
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
    const bool hair = softbody::hairMotion() && !m_hair.empty();
    // (... and the hair of every armature that follows her: a hair attached to her, a model of its own.)
    bool followersHair = false;
    for (const Armature* follower : m_follow.followers) {
        followersHair = followersHair || (softbody::hairMotion() && !follower->m_hair.empty());
    }
    if (!breasts && !buttocks && !thighs && !hair && !followersHair) {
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
        tickHair(dt, moving); // (armaturehair.cpp: the head as the pose has it; the joints written by the skin matrices)
    }
    // (A follower's bones are hers as of her last pose change — the pose this tick is of: its hair
    // steps from them, and the skin matrices below write its joints with hers.)
    for (Armature* follower : m_follow.followers) {
        if (softbody::hairMotion() && !follower->m_hair.empty()) {
            follower->tickHair(dt, moving);
        }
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
    m_hair.stop();
    m_hairDynamic = false;
    for (Armature* follower : m_follow.followers) {
        follower->m_hair.stop(); // (a hair attached to her stops with hers)
        follower->m_hairDynamic = false;
    }
    if (was) {
        computeSkinMatrices(); // (the resting displacement; the buttocks' and the thighs' weights back to 0)
    }
}

bool Armature::softBodyMoving() const {
    if (breastsMoving() || buttocksMoving() || thighsMoving() || (m_hairDynamic && m_hair.moving())) {
        return true;
    }
    for (const Armature* follower : m_follow.followers) {
        if (follower->m_hairDynamic && follower->m_hair.moving()) {
            return true; // (a hair attached to her, still moving)
        }
    }
    return false;
}

void Armature::primeSoftBody() {
    bool followerRuns = false;
    for (const Armature* follower : m_follow.followers) {
        followerRuns = followerRuns || follower->m_hairDynamic;
    }
    if (m_breastDynamic || m_buttockDynamic || m_thighDynamic || m_hairDynamic || followerRuns) {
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
