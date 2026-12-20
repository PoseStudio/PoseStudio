// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armatureiksolvepinsfoot.cpp
 * @brief The solve's PIN ROWS, the part for a STANDING FOOT (ikPinRowFootModel): the foot contact
 *        model — the ball held hard, the heel's soft target (the tiptoe's lift, the lying place),
 *        the bearing row, the sole's and the toes' orientation holds — with the lying foot's
 *        variants of each, and the two readings of a foot as the drag found it that the flat-foot
 *        part shares (footYawFound, standingBallOffset).
 *
 * The fourth of the parts ikPinRows calls for a pin, for a pin that has a ball (armatureiksolvepins.cpp
 * has the family's map). Qt-free (std + GLM).
 */

#include "armature.h"
#include "armatureiksolvegeometry.h"
#include "armatureiksolvestate.h"
#include "armatureiksolvetuning.h"

#include "ikrig.h"
#include "jointsolver.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <tuple>

namespace pose {

namespace {
// (An A/B lever read at more than one site of this TU.)
const double kKneeHeadingW = envOr("IK_JS_KNEEHEADING", kKneeFootHeadingWeight);
} // namespace

/// The HEADING the drag found foot @p node at — how far its LATERAL axis (the foot's own, across
/// the ankle-to-ball line at bind, which a pitch about it does not move) has turned about the
/// vertical — into @p yaw; false where that axis stands too near the vertical to read. (Read off
/// the WORLD's lateral axis until 2026-09-30: a foot stands toed out at bind, the world's x is not
/// its pitch axis, and pitched half a turn — lying on its top behind a kneel — that axis read a
/// heading up to twice the toe-out off; with the frames right, a foot rolled back onto its toes
/// was re-seated 35 degrees toed out, its heel 7cm inside its ball, and the leg flipped basins to
/// get there — 14cm at a thigh in one tick. IK_JS_FOOT_HEADING_WORLD_X is the A/B.)
bool Armature::footYawFound(std::size_t node, int ballBone, float& yaw) const {
    static const bool kWorldX = std::getenv("IK_JS_FOOT_HEADING_WORLD_X") != nullptr; // A/B probe
    glm::vec3 fore = m_ikBindPos[static_cast<std::size_t>(ballBone)] - m_ikBindPos[node];
    fore.y = 0.0f;
    const glm::vec3 lateralBind = (!kWorldX && glm::length(fore) > 1.0e-4f)
                                      ? glm::normalize(glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), fore))
                                      : glm::vec3(1.0f, 0.0f, 0.0f);
    glm::vec3 lateralFound = node < m_jsStartRot.size() ? m_jsStartRot[node] * lateralBind : lateralBind;
    lateralFound.y = 0.0f;
    if (glm::length(lateralFound) <= 0.3f) {
        return false;
    }
    lateralFound = glm::normalize(lateralFound);
    yaw = std::atan2(glm::cross(lateralBind, lateralFound).y, glm::dot(lateralBind, lateralFound));
    return true;
}

/// The STANDING ball offset from ankle @p node: the bind's, turned to the foot's heading as the
/// drag found it (footYawFound).
glm::vec3 Armature::standingBallOffset(std::size_t node, int ballBone) const {
    glm::vec3 standing = m_ikBindPos[static_cast<std::size_t>(ballBone)] - m_ikBindPos[node];
    float     yaw = 0.0f;
    if (footYawFound(node, ballBone, yaw)) {
        standing = glm::mat3_cast(glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f))) * standing;
    }
    return standing;
}

/// A STANDING FOOT's rows: the ball (hard), the heel's soft target (the tiptoe's lift), the sole's and the
/// toes' orientation holds — and the lying foot's variants of each.
void Armature::ikPinRowFootModel(IkSolveScratch& s, IkPinRowState& st) {
    IkRig& rig = s.rig;
    const int root = s.root;
    const std::vector<IkEffector>& pins = s.pins;
    const float& legScale = s.legScale;
    int& kneeFootPin = s.kneeFootPin;
    float& kneeLift = s.kneeLift;
    JointSolver::Problem& problem = s.problem;
    bool& pinsEasing = s.pinsEasing;
    const std::size_t p = st.p;
    const IkEffector& pin = *st.pin;
    const std::size_t node = st.node;
    const double weight = st.weight;
    const int ball = st.ball;
    const bool kneeFoot = st.kneeFoot;
    const std::size_t heelTask = st.heelTask;
    float& flat = st.flat;
    float& flip = st.flip;
    bool& flatFoot = st.flatFoot;
    bool& unrolling = st.unrolling;
    bool& toLying = st.toLying;
    float& rollProgress = st.rollProgress;
    bool& lyingKneeFoot = st.lyingKneeFoot;
    double& footFree = st.footFree;

    // The ball bears, hard, carried with the pin target (a step swings the whole foot)
    // and approached at the pins' pace from where the ball is (see m_jsBallTarget).
    {
        glm::vec3 ballGoal = pin.target + m_jsBallOffset[node];
        if (flatFoot) {
            // (The lying ball, and — once the foot has rolled back onto its toes — the standing
            // model's: the ball where it lay, at its own floor height, the re-seated ankle pin a
            // heel's length behind it.)
            const glm::vec3 standing = standingBallOffset(node, ball);
            // (Where the ball LAY, at its own floor height: a kneeling person stands up without
            // moving her feet — the toes tuck under in place, the ankle rises over them, and the
            // heel comes down behind.)
            ballGoal = pin.target + glm::vec3(m_jsFlatBallOffset[node].x, flip >= 1.0f ? standing.y : m_jsFlatBallOffset[node].y, m_jsFlatBallOffset[node].z);
        }
        if (!m_jsBallTargetValid[node]) {
            m_jsBallTarget[node] = glm::vec3(m_poseGlobal[static_cast<std::size_t>(ball)][3]);
            m_jsBallTargetValid[node] = 1;
        }
        const glm::vec3 ballGap = ballGoal - m_jsBallTarget[node];
        const float     ballLen = glm::length(ballGap);
        // (A foot rolled back to standing lands gently — kKneelFlatLandStep a tick WHILE IT IS
        // LANDING, its ball's target still above its spot; once it stands its target moves at
        // the pins' pace. Eased gently for the rest of the drag, 2026-10-28, a STEP the rig then
        // took — 93cm forward, standing up off a sphinx-like all fours — walked the foot after
        // its pin at a third of the swing's pace: both feet landed 20-50cm behind their spots,
        // the stance error read 0 with the pins there, and she stood on her toes with her legs
        // angled back. Gentle in the HEIGHT alone, with the ball's few centimetres of travel at
        // the handover taken at the pins' pace, the kneel-ups' knee steps read 74-83mm where they
        // read 37-44. IK_JS_LAND_GENTLY_ALWAYS is the A/B.)
        // (... until the HANDOVER's landing is done — the target has met its spot once since the
        // handover, m_jsBallLanded — and the pins' pace from then, a step's swing and its landing
        // included: "while the target is above its spot" read a step's lift arc as a landing and
        // lowered the foot at 1cm a tick under a goal already on the floor, 210mm at the brow.)
        static const bool kLandGentlyAlways = std::getenv("IK_JS_LAND_GENTLY_ALWAYS") != nullptr; // A/B probe
        const bool landing = flatFoot && flip >= 1.0f && (kLandGentlyAlways || (node < m_jsBallLanded.size() && !m_jsBallLanded[node]));
        const float ballStep = landing ? kKneelFlatLandStep : kPinEaseStep;
        if (ballLen > ballStep) {
            m_jsBallTarget[node] += ballGap * (ballStep / ballLen);
            pinsEasing = true;
        } else {
            m_jsBallTarget[node] = ballGoal;
            if (flip >= 1.0f && node < m_jsBallLanded.size()) {
                m_jsBallLanded[node] = 1;
            }
        }
    }
    // The HEEL's soft target, for a foot the drag found PITCHED (toes tucked under a
    // kneel, heels lifted in a deep crouch) or a body that rises: where the ankle sits
    // over the ball — as found, turning to flat on the floor as the body rises — not the
    // rig's pin, which is healed to the ankle's STANDING height the moment the drag
    // begins. From a kneel that was 5cm of pull on each heel from the first tick, as
    // strong as the whole cursor's (2 x 2000 x 0.05): it distorted a kneel under any
    // drag, and rising it preferred whatever put the heels down soonest — hips at full
    // standing height and behind the feet with the chest still 30cm low, the torso bowed
    // to its limits between them. (And as found its horizontal part sat 5cm ahead of
    // where a flat foot's ankle belongs, which is why she stood up on 2cm of heel.)
    {
        const float scale = rig.sizeScale();
        const glm::vec3 bindOffset = m_ikBindPos[node] - m_ikBindPos[static_cast<std::size_t>(ball)];
        const glm::vec3& found = flatFoot ? m_jsFlatHeelOffset[node] : m_jsHeelOffset[node];
        const bool pitched = std::abs(found.y - bindOffset.y) > 0.01f * scale;
        if (pitched || m_jsRootRise > 0.0f || flatFoot) {
            // Flat: the bind offset turned to the foot's heading — its LATERAL axis's, as the
            // drag found it (the bone's own: a pitch does not move it). It was read off the
            // ankle-to-ball offset's horizontal part, which a foot standing on tucked toes
            // PAST upright has pointing backwards: on the oldest generation the "flat" ankle
            // was asked 11cm behind its ball, on the wrong side of it. Nobody saw while a row
            // more than 5cm from its target pulled no harder than at 5 (JointSolver::
            // residuals); pulled in full, she stood up out of a kneel on 3cm of heel.
            glm::vec3 flatOffset = bindOffset; // (the ankle over its ball on a flat foot)
            float     yaw = 0.0f;
            if (footYawFound(node, ball, yaw)) {
                flatOffset = glm::mat3_cast(glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f))) * bindOffset;
            }
            float turn = m_jsRiseProgress;
            if (flatFoot && flip >= 1.0f) { // (from the tucked foot the handover left, not the drag's start)
                const float base = m_jsFlatRiseBase[node];
                turn = base < 0.999f ? glm::clamp((m_jsRiseProgress - base) / (1.0f - base), 0.0f, 1.0f) : 1.0f;
            }
            problem.positions[heelTask].target =
                glm::dvec3(m_jsBallTarget[node] + glm::mix(found, flatOffset, turn));
        }
        // (A KNEELING FOOT LIES FLAT: the SHIN lies down with it, and STAYS. Nothing else brings
        // the ankle down once the foot no longer props it — the floor's rows only push up, and
        // the model has no gravity — so the heel's soft row asks the ankle DOWN to the lying
        // height (the knee's planted height: the shin's radius), by the foot's share; and it
        // holds the ankle at its planted PLACE: a lying shin is held to the floor by friction,
        // and with the ball's pin gone the thigh's twist relaxed to its reference and swung the
        // shin 10cm inward across the floor through a kneel's still hold.)
        // (... and IN THE AIR: the ankle keeps the height the roll found it at through the
        // roll's first half — the ball and the toes swing up and back off the floor — and the
        // shin lies down through the second. Asked down from the first tick, the foot rolled
        // over its ball and toe tips resting on the floor: the toes folded to their limits
        // under it, the floor's rows on their joints locked the roll, and the foot flipped 8cm
        // in the tick the active set gave — 131mm at a toe in a kneel's still hold.)
        // (... and only while the foot LIES or rolls: once it has been handed back to the standing
        // model (flip) the heel's target is the tucked foot's alone. Mixed in through the share's
        // fade after the handover too — until 2026-09-30 — the row, back at its full weight by
        // then, asked the ankle of a foot standing on its toes down to the lying height at the
        // RE-SEATED pin, a foot's length behind: as strong a pull as the cursor's, for the five
        // ticks of the fade. A foot that had unrolled in the air shrugged it off; one that keeps
        // its toes on the floor through the unroll, as a foot pitching about its true axis does,
        // lay down again under it and sprang back, the knee 13cm down and up: 17-27cm in a tick on
        // the rigs with a thigh twist bone. IK_JS_LYING_HEEL_AFTER_HANDOVER is the A/B.)
        static const bool kLyingAfterHandover = std::getenv("IK_JS_LYING_HEEL_AFTER_HANDOVER") != nullptr; // A/B probe
        if (flat > 0.0f && (flip < 1.0f || kLyingAfterHandover)) {
            const float rollDone = glm::smoothstep(0.5f, 1.0f, rollProgress); // (1 for a foot found lying)
            const float lyingY = glm::mix(m_jsFlatRollStartY[node], m_jsFlatLyingY[node], rollDone);
            glm::dvec3 lying(pin.target.x, lyingY, pin.target.z);
            // THE LYING ANKLE'S PLACE IS ON ITS SHIN'S REACH OF THE PLANTED KNEE (2026-09-28;
            // IK_JS_LYING_ANKLE_AT_SPOT is the A/B): toward the spot the foot stood on, a shin's
            // length from where the knee landed, at the height asked. It was the spot itself —
            // which a lying shin does not reach: the knee comes down over a foot standing on
            // its tucked toes, the ankle up over its ball, a palm ahead of where it stood, and
            // the drag that MAKES a kneel ended with the row 2-9cm from its target on every
            // rig (23mm on the base, 87 on the oldest). A soft row that can never be met is a
            // standing pull on the leg, through a hold the solve creeps under: on two
            // long-footed characters both shins went from one side-bend limit to the other in
            // one tick of the still hold, the thighs twisting 5 degrees — 34-38mm at a toe.
            static const bool kLyingAtSpot = std::getenv("IK_JS_LYING_ANKLE_AT_SPOT") != nullptr; // A/B probe
            if (!kLyingAtSpot && toLying && m_jsFootKnee[node] >= 0) {
                const std::size_t kneeNode = static_cast<std::size_t>(m_jsFootKnee[node]);
                for (std::size_t q = 0; q < pins.size(); ++q) {
                    if (pins[q].node != static_cast<int>(kneeNode) || !rig.pinIsLive(q) || rig.pinIsShadow(q)) {
                        continue;
                    }
                    const glm::dvec3 knee(pins[q].target);
                    const double     shin = static_cast<double>(glm::length(m_ikBindPos[node] - m_ikBindPos[kneeNode]));
                    const double     rise = static_cast<double>(lyingY) - knee.y;
                    const double     reach = std::sqrt(std::max(shin * shin - rise * rise, 0.0));
                    const glm::dvec2 toSpot(static_cast<double>(pin.target.x) - knee.x, static_cast<double>(pin.target.z) - knee.z);
                    const double     away = glm::length(toSpot);
                    if (away > 1.0e-4 && reach > 1.0e-4) {
                        lying.x = knee.x + toSpot.x / away * reach;
                        lying.z = knee.z + toSpot.y / away * reach;
                    }
                    break;
                }
            }
            problem.positions[heelTask].target = glm::mix(problem.positions[heelTask].target, lying, static_cast<double>(flat));
            if (kKneelFlatTrace) {
                const glm::dvec3& t = problem.positions[heelTask].target;
                std::fprintf(stderr, "[kneel-flat]   %s lies at (%.3f %.3f %.3f), asked to (%.3f %.3f %.3f): %.1fmm, the spot it stood on (%.3f %.3f)", m_boneNames[node].c_str(),
                             m_poseGlobal[node][3].x, m_poseGlobal[node][3].y, m_poseGlobal[node][3].z, t.x, t.y, t.z,
                             glm::length(t - glm::dvec3(glm::vec3(m_poseGlobal[node][3]))) * 1000.0, pin.target.x, pin.target.z);
                std::fputc(10, stderr);
            }
        }
    }
    // THE TIPTOE (dragIkTick, m_jsTiptoe): a hand pulled up beyond its reach lifts the heels.
    // The root's home rises by the lift, and each heel's target with it — the ankle pitched
    // about ITS ball by m_jsTiptoeTheta: up by d sin t + h0 (cos t - 1), toward the ball by
    // d (1 - cos t) + h0 sin t, this foot's own d and h0 read off the target as it stands (the
    // ankle over its ball). Left where it was, the soft heel row (2000/m^2, twice) pulled the
    // heels down against the root's home and the body rose a fifth of the way.
    if (m_jsTiptoe > 0.0f && !rig.pinIsLive(p) && !rig.pinIsUser(p) && !kneeFoot) {
        const glm::dvec3 off = problem.positions[heelTask].target - glm::dvec3(m_jsBallTarget[node]);
        const glm::dvec3 horizontal(off.x, 0.0, off.z);
        const double d = glm::length(horizontal);
        const double h0 = off.y;
        const double t = m_jsTiptoeTheta;
        glm::dvec3 delta(0.0, d * std::sin(t) + h0 * (std::cos(t) - 1.0), 0.0);
        if (d > 1.0e-6) {
            delta -= horizontal / d * (d * (1.0 - std::cos(t)) + h0 * std::sin(t));
        }
        problem.positions[heelTask].target += delta;
    }
    JointPositionTask bear;
    bear.bone = ball;
    bear.target = glm::dvec3(m_jsBallTarget[node]);
    bear.weight = weight;
    if (kneeFoot) {
        bear.axisScale = glm::dvec3(0.0, 1.0, 0.0);
    }
    // THE FOOT BELOW A KNEE THAT IS ON THE FLOOR bears in its height and keeps its place only
    // softly (kKneelFootHold): the knee is that leg's support now, and a kneeling person's
    // toes are not nailed down. Held in full, the knee's pin and the ball's — two 1e8 rows a
    // shin and a tucked foot at its ankle's limits apart — were never quite compatible, and
    // the difference leaked into the one thing that moves both: the PELVIS's pitch (the
    // ball's rows asked +195 of it, the knee's -148). A kneel dragged a few centimetres off
    // the rig's own tipped the pelvis 27 degrees and the pelvis bone 25 more, to its limit,
    // under an arched back — which no gate measured, and the first rendered frame showed.
    static const bool kKneelFootHard = std::getenv("IK_JS_KNEEL_FOOT_HARD") != nullptr; // A/B probe
    if (!kKneelFootHard && !kneeFoot && !rig.pinIsUser(p)) {
        for (std::size_t q = 0; q < pins.size(); ++q) {
            // (A SHADOW — a lifted contact the body still leans on, its hold long faded — is no
            // knee ON the floor: a foot under one is a standing foot, its place hard. Taken for
            // a knee, the feet of a figure rising by the chest off a kneel kept the kneeling
            // foot's soft place while she stood up on them: 105mm jumps, 175 on one rig.)
            if (q == p || !rig.pinIsLive(q) || rig.pinIsShadow(q) || pins[q].node < 0) {
                continue;
            }
            bool above = false;
            for (int cur = m_bones[node].parent; cur >= 0 && cur != root; cur = m_bones[static_cast<std::size_t>(cur)].parent) {
                above = above || cur == pins[q].node;
            }
            if (above) {
                static const double kFootHold = envOr("IK_JS_KNEELFOOTHOLD", kKneelFootHold);
                const double place = std::sqrt(kFootHold / weight);
                bear.axisScale = glm::dvec3(place, 1.0, place);
                break;
            }
        }
    }
    // (Its HEIGHT and the ankle's place only: the sole's and the toes' orientation holds stay,
    // and the ankle turns under them as the shin comes up. Let go of too, the foot — held
    // at its dorsiflexion limit under the tucked toes — sprang 10cm in the tick.)
    bear.weight *= 1.0 - footFree;
    // (A KNEELING FOOT LIES FLAT: rolling onto its top the ball is no bearing — the row goes by
    // decades over the share, its target tracking the ball. Let go of by its knee the foot
    // rolls back onto its TOES IN PLACE: the ball is pinned where it lay and the ankle rises
    // over it as the shin lifts. Faded through that roll too, the free leg followed its
    // kneeling posture references while the rise drew the hips up and away, and the foot
    // trailed 30cm behind in the air until its rows came back — a 130mm yank.)
    if (toLying || lyingKneeFoot) { // (a lying foot under a drawn-up knee: no bearing either, its toes on the floor's rows)
        bear.weight *= std::pow(10.0, -kKneelFlatRowDecades * static_cast<double>(flat));
    } else if (unrolling) {
        // (A soft spring on the ball's PLACE at its lying spot — and, softly too, on its HEIGHT
        // toward the floor (the tracking above): the toes come up through the roll, and pinned
        // HARD at the lying height they went 9cm through the floor; pinned hard in every axis
        // (tried 2026-09-26) the tuck was infeasible — the toes at their curl limits against a
        // nailed ball, the solve failing, the hips collapsing back onto the knees. Soft, the foot
        // cannot trail after a rising pelvis, nor fly up on a leg the rise folds.)
        bear.weight = kKneelFootHold;
        bear.axisScale = (kUnrollBallDown || kUnrollBallLifted) ? glm::dvec3(1.0, 1.0, 1.0) : glm::dvec3(1.0, 0.0, 1.0); // (lifted: UP, off the floor — see the tracking above)
    }
    // (After the handover the row is HARD at once: its target is the spot the spring held the
    // ball at, so nothing is yanked — faded in over the share the free foot trailed the rising
    // body 22cm and snapped back 195mm when the row was there.)
    // A FREED FOOT KEEPS THE UNROLL'S SPRING THROUGH THE HANDOVER (2026-10-28): a foot the prone
    // rule has freed — the hips ahead of its planted knee, footFree above — has no ball row after
    // the handover (the row returns at (1 - footFree) of its weight: nothing), and the spring that
    // held it through the unroll ended with the unroll. Until the knee's pin lifted off the foot
    // was held by nothing but the floor, and a stand-up by the hips off a sphinx-like all fours —
    // the hips 30cm ahead of the knees (the prone-up's), held 18cm behind the cursor by the knee
    // ceilings — flung the free leg 36cm forward through that gap and yanked it back when the pin
    // went and the row returned at 1e8 with its target 8cm from the ball: 528mm at a toe, the
    // body lurching 10cm toward the cursor and back. The spring stays until the row is back.
    static const bool kNoFreedSpring = std::getenv("IK_JS_FREED_FOOT_NO_SPRING") != nullptr; // A/B probe
    if (!kNoFreedSpring && footFree > 0.0 && flatFoot && flip >= 1.0f && !unrolling && !toLying) {
        bear.weight = std::max(bear.weight, static_cast<double>(kKneelFootHold) * footFree);
        bear.axisScale = glm::dvec3(1.0, 1.0, 1.0);
    }
    problem.positions.push_back(bear);
    // The sole's frame: pitch (about the foot's LATERAL axis), heading (about the
    // vertical), level (about the fore axis) — built from the foot BONE's own lateral
    // axis, which its bind gives (across the ankle-to-ball line, level) and which a
    // pitch does not move. It was built from the ankle-to-ball offset's horizontal part
    // in the pose the drag begins with — a fine heading for a flat foot and no heading at
    // all for one standing nearly upright on tucked toes (a kneel), where that part is a
    // couple of centimetres of roll and yaw: the hardest row of the foot then held a
    // wrong heading, and a figure stood up out of a kneel with both ankles twisted to
    // their limits (35 and 10 degrees), rolled onto the edges of her feet.
    glm::vec3 bindFore = m_ikBindPos[static_cast<std::size_t>(ball)] - m_ikBindPos[node];
    bindFore.y = 0.0f;
    const glm::vec3 lateralLocal = glm::length(bindFore) > 1.0e-4f
                                       ? glm::normalize(glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), bindFore))
                                       : glm::vec3(1.0f, 0.0f, 0.0f);
    // (... and the foot below a DRAGGED KNEE turns flat as it TRAILS — once it is off the
    // floor, over kKneeLiftFull..kKneeTrailFull of lift, with the hang's swing (ikKneeHangOffset):
    // held as the drag found it, tucked toes-down under a kneel, a foot asked forward along
    // the floor under the rising knee ran its toe tips into the floor's rows, and folding the
    // shin to its limit, the foot up against the thigh, was the cheaper pose. Turned by the
    // lift's FIRST centimetres it was worse: a foot still standing on its tucked toes was
    // asked flat, its toes pushed 18mm into the floor against the floor's 1e7 rows, the
    // solve rejected every step from a cost of 6000 and the knee shot 8cm sideways.)
    float flatten = m_jsRootRise > 0.0f ? m_jsRiseProgress : 0.0f;
    if (flatFoot && flip >= 1.0f && m_jsRootRise > 0.0f) { // (a foot rolled back onto its toes turns flat from the handover on)
        const float base = m_jsFlatRiseBase[node];
        flatten = base < 0.999f ? glm::clamp((m_jsRiseProgress - base) / (1.0f - base), 0.0f, 1.0f) : 1.0f;
    }
    if (static_cast<int>(p) == kneeFootPin && !kHangAsFound) {
        flatten = std::max(flatten, glm::smoothstep(kKneeLiftFull * legScale, kKneeTrailFull * legScale, kneeLift));
    }
    const auto isToeMate = [&](int bone) {
        if (pin.node < 0 || static_cast<std::size_t>(pin.node) >= m_jsToeMates.size()) {
            return false;
        }
        for (const int mate : m_jsToeMates[static_cast<std::size_t>(pin.node)]) {
            if (mate == bone) {
                return true;
            }
        }
        return false;
    };
    for (std::size_t k = 0; k < m_ikFlatNodes.size(); ++k) {
        if (m_ikFlatOwner[k] != pin.node) {
            continue;
        }
        if (m_ikFlatNodes[k] == pin.node) {
            JointOrientationTask hold;
            hold.bone = pin.node;
            glm::mat3 target = m_ikFlatRot[k];
            // RISING (m_jsRootRise), the sole's target turns from the orientation the
            // drag began with toward FLAT on the floor, its heading kept (the lateral
            // axis's, which a pitched foot still has): a body that gets up out of a
            // kneel (toes tucked) or a deep crouch (heels lifted) puts its heels down as
            // it stands. Held to the pitched orientation, she stood up with her heels
            // 4cm off the floor — the pitch hold's pull meeting the soft heel row's.
            // (A lying foot under a drawn-up knee: its target is LEVEL from the start — the
            // lying orientation is not one a rising shin can keep — and the hold's weight comes
            // in with the flatten, below.)
            const float soleTurn = lyingKneeFoot ? 1.0f : flatten;
            if (soleTurn > 0.0f) {
                glm::quat level;
                if (flatKeepingHeading(target, lateralLocal, level)) {
                    target = glm::mat3_cast(glm::slerp(glm::quat_cast(target), level, soleTurn));
                }
            }
            hold.target = glm::dmat3(target);
            // (lateral, up made square to it, fore): right-handed like (x, y, z).
            const glm::dvec3 lateral = glm::normalize(glm::dvec3(target * lateralLocal));
            static const double kRoll = envOr("IK_JS_SOLEROLL", kSoleRollWeight);
            hold.perAxis = true;
            hold.frame = frameSquareTo(lateral);
            hold.axisWeights = glm::dvec3(kSolePitchWeight, weight * kPinOrientScale * kPinOrientScale, kRoll);
            if (kneeFoot) {
                hold.axisWeights[1] = kKneeHeadingW;
            }
            // (A KNEELING FOOT LIES FLAT: the sole's hold goes with the foot's share. Its pitch is
            // the plantar reference's; and its HEADING — the standing foot's, as the drag found
            // it — is not a lying foot's: a kneel turns the shins in over the feet by the thighs'
            // twist, and held to the heading it stood with the lying foot twisted 18 and rolled
            // 25 degrees against its shin to keep it. A lying foot follows its shin, its own
            // channels at their references.)
            if (lyingKneeFoot) {
                // (Rides its shin, and is held LEVEL over the trail's second half: a lying foot's
                // level target is 180 degrees away in pitch, and an orientation row that far off
                // cannot say which way round — by the trail's middle the shin has lifted the foot
                // to hang, the error is under 120 degrees, and the hold turns it flat to land.)
                hold.axisWeights *= static_cast<double>(glm::smoothstep(0.3f, 1.0f, flatten));
            } else {
                hold.axisWeights *= std::pow(10.0, -kKneelFlatRowDecades * static_cast<double>(flat));
            }
            // (A foot let go of behind a planted knee — THE FEET COME UP — keeps its sole's
            // hold, but two decades softer: at the heading's 4e6 the floor's rows lost, and
            // the newest generation's toes went 44mm through the floor as she lay down.)
            if (footFree > 0.0) {
                hold.axisWeights *= 0.01;
            }
            problem.orientations.push_back(hold);
        } else if (m_ikFlatNodes[k] == ball || isToeMate(m_ikFlatNodes[k])) {
            JointOrientationTask toes;
            toes.bone = m_ikFlatNodes[k];
            // The toes' target goes FLAT with the sole's as the body rises: tucked under
            // a kneel they are pitched, held there (this row is all but hard) a foot can
            // come no flatter than its toe joint lets it against them — and on the
            // generations with a short toe range the heels stayed 4-7cm up.
            glm::mat3 toeTarget = m_ikFlatRot[k];
            if (flatten > 0.0f) {
                glm::quat level;
                if (flatKeepingHeading(toeTarget, lateralLocal, level)) {
                    toeTarget = glm::mat3_cast(glm::slerp(glm::quat_cast(toeTarget), level, flatten));
                }
            }
            toes.target = glm::dmat3(toeTarget);
            toes.weight = kToeHoldWeight;
            // (A KNEELING FOOT LIES FLAT: the toes' hold — to the level orientation the drag
            // found them at — goes with the foot's share while the foot rolls onto its top; a
            // foot found lying keeps it, its found orientation being the lying one.)
            toes.weight *= std::pow(10.0, -6.0 * static_cast<double>(flat));
            if (kneeFoot) {
                // (The toes turn WITH their foot: their yaw is locked to it, so a toe
                // hold in full was the foot's heading held hard by another name.)
                const glm::dvec3 lateral = glm::normalize(glm::dvec3(toeTarget * lateralLocal));
                toes.perAxis = true;
                toes.frame = frameSquareTo(lateral);
                toes.axisWeights = glm::dvec3(kToeHoldWeight, kKneeHeadingW, kToeHoldWeight);
                if (lyingKneeFoot) {
                    // (A LYING FOOT UNDER A DRAWN-UP KNEE: no toes' hold at all — their posture
                    // reference, the straight toes the lying foot has, is what a landing foot
                    // wants too. Held to "level" — 127 degrees away for toes lying on their top —
                    // at 4e4, the drag's first step pushed them 16mm into the floor.)
                    toes.weight *= 1.0e-8;
                    toes.axisWeights *= 1.0e-8;
                }
            }
            // (The ball and its toe mates together weigh what one ball does: at the full
            // weight each, five level holds against a foot rolling onto its edge under a
            // swung knee ran every toe to its roll limit and a toe joint 6.5mm through the
            // floor on the generation whose toes fan from the mid-foot.)
            if (pin.node >= 0 && static_cast<std::size_t>(pin.node) < m_jsToeMates.size() && !m_jsToeMates[static_cast<std::size_t>(pin.node)].empty()) {
                const double share = 1.0 / static_cast<double>(1 + m_jsToeMates[static_cast<std::size_t>(pin.node)].size());
                toes.weight *= share;
                toes.axisWeights *= share;
            }
            problem.orientations.push_back(toes);
        }
    }
}

} // namespace pose
