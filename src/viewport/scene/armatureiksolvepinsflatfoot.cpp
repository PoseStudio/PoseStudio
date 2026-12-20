// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file armatureiksolvepinsflatfoot.cpp
 * @brief The solve's PIN ROWS, the part for A KNEELING FOOT LIES FLAT (ikPinRowFlatFoot): the foot
 *        behind a knee that is on the floor lies on its top, toes back — this pin's eased share of
 *        that lying model, the ankle's and the toes' lying references, the roll onto the top, the
 *        unroll back onto the toes when the knee lets go, the handover to the standing model, and
 *        the dragged knee's foot found lying (it rides its shin).
 *
 * The first of the parts ikPinRows calls for a pin (armatureiksolvepins.cpp has the family's map; the
 * standing foot's rows that read what this part leaves in the IkPinRowState are
 * armatureiksolvepinsfoot.cpp). The tuning is kKneelFlat* in armatureiksolvetuning.h; the state that
 * persists across drags is banner E of armature.h, the drag-local part G4. Qt-free (std + GLM).
 */

#include "armature.h"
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

/// The ankle's PITCH channel of the foot at @p node (m_jsFootFlatAxis, with its plantar limit and its
/// tuck: m_jsFootFlatLimit / Tuck) — the one whose axis lies along the foot's lateral axis (the bind's,
/// across the ankle-to-ball line); its plantar direction is the one that takes the ball DOWN. (Every
/// bind is translation-only: a channel's orientation axis is a world axis at rest.) Found once per
/// foot, for the lying model and for the knee-drag's foot alike; -1 where the foot has none.
void Armature::ensureFootFlatAxis(std::size_t node, int ball) {
    m_jsFootFlatAxis[node] = -1;
    glm::vec3 fore = m_ikBindPos[static_cast<std::size_t>(ball)] - m_ikBindPos[node];
    fore.y = 0.0f;
    if (glm::length(fore) > 1.0e-4f) {
        const glm::vec3 lateral = glm::normalize(glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), fore));
        float bestAlong = 0.7f;
        for (int a = 0; a < 3; ++a) {
            const glm::vec3 axis = glm::normalize(glm::vec3(m_bones[node].orient[a]));
            const float along = std::abs(glm::dot(axis, lateral));
            if (along > bestAlong && m_bones[node].rotLimited[a]) {
                bestAlong = along;
                m_jsFootFlatAxis[node] = a;
                const glm::vec3 lever = m_ikBindPos[static_cast<std::size_t>(ball)] - m_ikBindPos[node];
                const bool plantarPositive = glm::cross(axis, lever).y < 0.0f;
                m_jsFootFlatLimit[node] = plantarPositive ? m_bones[node].rotMax[a] : m_bones[node].rotMin[a];
                m_jsFootFlatTuck[node] = plantarPositive ? m_bones[node].rotMin[a] : m_bones[node].rotMax[a];
            }
        }
    }
}

/// A KNEELING FOOT LIES FLAT: this pin's share of the lying model, its references, the roll and the unroll.
void Armature::ikPinRowFlatFoot(IkSolveScratch& s, IkPinRowState& st) {
    IkRig& rig = s.rig;
    const std::size_t n = s.n;
    const int root = s.root;
    const std::vector<IkEffector>& pins = s.pins;
    const float& legScale = s.legScale;
    float& kneeLift = s.kneeLift;
    std::vector<char>& footFreed = s.footFreed;
    const std::size_t p = st.p;
    const IkEffector& pin = *st.pin;
    const std::size_t node = st.node;
    const int ball = st.ball;
    const bool kneeFoot = st.kneeFoot;
    float& flat = st.flat;
    float& flip = st.flip;
    bool& flatFoot = st.flatFoot;
    bool& unrolling = st.unrolling;
    bool& toLying = st.toLying;
    float& rollProgress = st.rollProgress;
    bool& lyingKneeFoot = st.lyingKneeFoot;

    // A KNEELING FOOT LIES FLAT (2026-09-26; kKneelFlat* in the tuning header, IK_JS_NO_KNEEL_FLAT).
    // The foot behind a knee that is ON the floor is no standing foot: it lies on its top, toes
    // pointing back, as every kneeling person's does — where this model stood it on its tucked
    // toes (the ball pinned hard at the floor, the toes held level, the ankle at its dorsiflexion
    // limit), the first thing the user saw wrong in every kneel. Its share `flat` eases in once
    // the knee above it has LANDED and while that knee's hold stands (the knee's contact fade is
    // the share's ceiling: a body getting up unloads its knees first, and the foot's model turns
    // back to the standing one as it does). Here: the share and the knee; the rows read it below —
    // the ball's row and the toes' hold fall by decades over it (the ball's target tracking the
    // ball, so a returning row starts from where the ball lies), the floor's rows come onto the
    // foot (footFreed), the lying ball and heel offsets are re-seated on the pose, and the ankle's
    // pitch channel gets its plantar REFERENCE (ikPostureModel reads m_jsFootFlatRef: a price can
    // only prefer less travel, so the pose is given and the floor stops it).
    static const bool kNoKneelFlat = std::getenv("IK_JS_NO_KNEEL_FLAT") != nullptr; // A/B probe: the tucked-toe kneel
    // (The STANDING ball offset from the ankle and the HEADING the drag found the foot at are
    // standingBallOffset and footYawFound, in armatureiksolvepinsfoot.cpp.)
    // (The ankle's PITCH channel, found once per foot: ensureFootFlatAxis.)
    if (ball >= 0 && m_jsFootFlat.size() == n && m_jsFootFlatAxis[node] == -2) {
        ensureFootFlatAxis(node, ball);
    }
    if (!kNoKneelFlat && ball >= 0 && !kneeFoot && !rig.pinIsUser(p) && !rig.pinIsLive(p) && m_jsFootFlat.size() == n) {
        const float scale = rig.sizeScale();
        int kneePin = -1;
        for (std::size_t q = 0; q < pins.size() && kneePin < 0; ++q) {
            // (A KNEE: a leg joint with a foot below it. Any live pin among the foot's ancestors
            // was taken for one, and a floor-sitter's SEAT — the pelvis bone, a live contact on
            // the floor — flattened both her feet: 252mm jumps and 77mm through the floor in the
            // floor-seat phases.)
            // (... and not a SHADOW: a lifted contact the body still leans on is no knee on the floor.)
            if (q == p || !rig.pinIsLive(q) || rig.pinIsShadow(q) || pins[q].node < 0 || !rig.isLegJointAboveFoot(pins[q].node)) {
                continue;
            }
            for (int cur = m_bones[node].parent; cur >= 0 && cur != root; cur = m_bones[static_cast<std::size_t>(cur)].parent) {
                if (cur == pins[q].node) {
                    kneePin = static_cast<int>(q);
                    break;
                }
            }
        }
        float want = 0.0f;
        float kneeAboveTrace = 0.0f, kneePinYTrace = 0.0f; // (for the trace)
        if (kneePin >= 0) {
            const std::size_t kneeNode = static_cast<std::size_t>(pins[static_cast<std::size_t>(kneePin)].node);
            m_jsFootKnee[node] = static_cast<int>(kneeNode);
            const float above = m_poseGlobal[kneeNode][3].y - pins[static_cast<std::size_t>(kneePin)].target.y;
            kneeAboveTrace = above;
            kneePinYTrace = pins[static_cast<std::size_t>(kneePin)].target.y;
            const float landed = 1.0f - glm::smoothstep(kKneelFlatLandFrom * scale, kKneelFlatLandTo * scale, above);
            // The foot LIES while its knee is ON the floor (landed: the knee joint within 2cm of its
            // planted height) and the body is not getting up; it rolls back onto its toes with the
            // body's RISE (m_jsRootRise / m_jsContactRise, over its first 30%) or once the knee has
            // really left the floor. Not with the knee's HOLD fading, as until 2026-09-26: the hold
            // fades for a dip of the target too, and a kneel sat back onto its heels — a body going
            // DOWN — unrolled both feet in mid-air on the third generation, 102mm at a toe, where the
            // user's photo has them lying flat under her.
            // (... and only when the knee is being UNLOADED by that rise: a knee held down by its
            // ceiling — one the hips were LOW over at the press, kneeBelowHips: a body pushed up off
            // its belly — keeps its foot lying, and from prone onto all fours the feet stay flat, as a
            // person's do. Read off the rise alone the push-up rolled both feet onto their toes under
            // held knees, and the returning rows brought them down in a tick: 107-117mm at a toe.)
            const bool kneeHeld = kneeNode < m_jsKneeHeldDownPrev.size() && m_jsKneeHeldDownPrev[kneeNode];
            const float bodyRise = kneeHeld ? 0.0f : std::max(m_jsRootRise, m_jsContactRise);
            want = landed * (1.0f - glm::smoothstep(0.0f, 0.3f, bodyRise));
            // (The lying ankle's height: the knee's planted height — the shin lies level along the
            // floor on its front, and the ankle joint sits as high over it as the knee joint does.
            // Held at its STANDING height, 7.5cm, the foot floated level 5cm off the floor: the
            // rig's 65 degrees of plantar flexion are spent bringing a foot that points 20 degrees
            // down at rest — the ankle stands above the ball — up to the shin's line.)
            m_jsFlatLyingY[node] = pins[static_cast<std::size_t>(kneePin)].target.y;
        }
        const int axis = m_jsFootFlatAxis[node];
        if (!m_jsFootFlatSeen[node]) {
            // The first tick of a drag: is this foot FLAT? No planted knee — no (whatever a kneel
            // let go of and Reset left in the share); a planted knee and the ankle within
            // kKneelFlatNearLimitDeg of its plantar limit — yes, from the first tick.
            m_jsFootFlatSeen[node] = 1;
            if (want < 0.5f) {
                m_jsFootFlat[node] = 0.0f;
            } else if (axis >= 0 && std::abs(m_boneEuler[node][axis] - m_jsFootFlatLimit[node]) < kKneelFlatNearLimitDeg) {
                m_jsFootFlat[node] = want;
            }
            m_jsFootWasFlat[node] = m_jsFootFlatAtStart[node] = m_jsFootFlat[node] > 0.5f ? 1 : 0;
        }
        if (axis < 0) {
            want = 0.0f;
        }
        // THE FOOT'S STATE. Toward LYING while its knee holds (want); let go of, it UNROLLS first —
        // its references run back to standing at the turn's pace, in the air, every row of the
        // foot still off, the ankle riding its shin — and only once it stands again does its
        // share fade and the standing model return (below: the rows come back by decades as the
        // ball's target eases from where the ball is to its planted spot — a landing). Turned back
        // by the knee's LIFT while the rows hardened, a chest rise that lifted the knee 13cm in a
        // tick had the ball's row haul the ball 16cm forward along the floor and the leg shot
        // straight: the knee 51cm up in two ticks, 578mm at a toe.
        // (... to the TUCKED foot — the ankle's other limit, the ball coming down under the ankle
        // on the floor — not to standing: unrolled to standing the foot hung in the air on a shin
        // the rise had lifted, and landing it onto a spot 20cm ahead snapped the knee straight, 267mm
        // in a tick. Tucked, it is the tucked kneel's own foot, and that kneel's rise — the ball
        // planted, the heel turning flat with the progress — is the path every rig gets up by.)
        toLying = want > 0.5f;
        if (!toLying && m_jsFootWasFlat[node] && m_jsFootFlatRefValid[node] && axis >= 0) {
            glm::vec3 left = m_jsFootFlatRef[node];
            left[axis] -= m_jsFootFlatTuck[node];
            unrolling = std::abs(left.x) + std::abs(left.y) + std::abs(left.z) > 1.0f;
        }
        const float flatGoal = toLying ? want : (unrolling ? m_jsFootFlat[node] : 0.0f);
        // (How far the foot has rolled back onto its toes — 0 while it lies, 1 once handed over — for
        // the ceiling on the knee above it, below in the live contacts: the knee lifts as the toes tuck.)
        if (m_jsFootUnrollProgress.size() == n) {
            if (toLying) {
                m_jsFootUnrollProgress[node] = 0.0f;
            } else if (unrolling && axis >= 0 && m_jsFootFlatRefValid[node]) {
                const float whole = m_jsFootFlatTuck[node] - m_jsFootFlatLimit[node];
                m_jsFootUnrollProgress[node] = std::abs(whole) > 0.5f
                                                   ? glm::clamp((m_jsFootFlatRef[node][axis] - m_jsFootFlatLimit[node]) / whole, 0.0f, 1.0f)
                                                   : 1.0f;
            } else {
                m_jsFootUnrollProgress[node] = 1.0f;
            }
        }
        {
            const float d = glm::clamp(flatGoal - m_jsFootFlat[node], -kKneelFlatEaseStep, kKneelFlatEaseStep);
            m_jsFootFlat[node] += d;
            if (std::abs(d) > 1.0e-4f) {
                s.flatEasing = true; // (the settle waits for it: settleIkSolveTick)
            }
        }
        flat = m_jsFootFlat[node];
        if (flat > 0.5f) {
            m_jsFootWasFlat[node] = 1;
        }
        flatFoot = m_jsFootWasFlat[node] != 0;
        // The references: from where the channels stand when the share first rises, the pitch's
        // toward the plantar limit and the two others' toward 0 — in line with the shin — at
        // kKneelFlatTurnStepDeg a tick. (Asked there at once, a foot on tucked toes has 100
        // degrees to turn, and would turn them in a tick; and the other two channels, which a
        // tucked foot under a kneel's turned-in shin holds 17 and 25 degrees off to keep the
        // standing heading the sole's hold asks for, sprang back 78mm at the toes the tick that
        // hold went — every channel of a lying foot eases to its lying value.)
        if (flat > 0.0f && axis >= 0) {
            if (!m_jsFootFlatRefValid[node]) {
                m_jsFootFlatRefValid[node] = 1;
                m_jsFootFlatRef[node] = m_boneEuler[node];
                m_jsFlatRollStartY[node] = m_poseGlobal[node][3].y;
                m_jsFlatRollStartRef[node] = m_boneEuler[node][axis];
                if (flat > 0.5f) {
                    m_jsFootFlatRef[node][axis] = m_jsFootFlatLimit[node];
                }
            }
            const float turnStep = toLying ? kKneelFlatTurnStepDeg : kKneelFlatUnrollStepDeg; // (the unroll is quicker: the body is on its way up, its knee lifting with the roll)
            for (int a = 0; a < 3; ++a) {
                const float goal = a == axis ? (toLying ? m_jsFootFlatLimit[node] : m_jsFootFlatTuck[node]) : 0.0f; // (tucked, once its knee lets go)
                const float gap = goal - m_jsFootFlatRef[node][a];
                const float d = glm::clamp(gap, -turnStep, turnStep);
                m_jsFootFlatRef[node][a] += d;
                if (std::abs(d) > 1.0e-3f) {
                    s.flatEasing = true;
                }
            }
            // (The roll's progress: the pitch reference's way from where it began to the limit —
            // 1 at once for a foot found lying.)
            const float whole = m_jsFootFlatLimit[node] - m_jsFlatRollStartRef[node];
            rollProgress = std::abs(whole) < 0.5f ? 1.0f : glm::clamp((m_jsFootFlatRef[node][axis] - m_jsFlatRollStartRef[node]) / whole, 0.0f, 1.0f);
            // The TOES and the mid-foot — EVERY joint below the ankle: the ball's chain, the toe
            // segments, the toe mates — ease STRAIGHT at the same pace: a tucked foot's toes are
            // folded back under it, and rolled over with them folded — and the floor's rows on their
            // joints — the roll locked and let go at once. (The ball's chain alone until 2026-09-26:
            // the toe segments rode at their weak posture and the floor bent them, a big toe 32
            // degrees through a kneel's hold on the generation whose toes fan from the mid-foot.)
            std::vector<int>& footBelow = s.subtreeBuf; // (the scratch's buffer)
            footBelow.clear();
            collectSubtree(pin.node, footBelow);
            for (const int cur : footBelow) {
                if (cur == pin.node) {
                    continue;
                }
                const std::size_t c = static_cast<std::size_t>(cur);
                if (!m_jsToeFlatValid[c]) {
                    m_jsToeFlatValid[c] = 1;
                    m_jsToeFlatRef[c] = m_boneEuler[c];
                }
                for (int a = 0; a < 3; ++a) {
                    const float d = glm::clamp(-m_jsToeFlatRef[c][a], -kKneelFlatTurnStepDeg, kKneelFlatTurnStepDeg);
                    m_jsToeFlatRef[c][a] += d;
                    if (std::abs(d) > 1.0e-3f) {
                        s.flatEasing = true;
                    }
                }
                // (While the foot rolls ONTO its top, or lies: through the UNROLL back onto tucked toes
                // the toes must BEND — a tucked foot's are folded back against the floor under the
                // ankle — and held straight at the lying stiffness the foot could not tuck: the male
                // rig's getting-up by the hip jumped 133mm where it had passed, the third generation's 140.)
                m_jsToeFlatShare[c] = toLying ? flat : 0.0f;
            }
        } else {
            m_jsFootFlatRefValid[node] = 0;
            std::vector<int>& footBelow = s.subtreeBuf; // (the scratch's buffer)
            footBelow.clear();
            collectSubtree(pin.node, footBelow);
            for (const int cur : footBelow) {
                if (cur != pin.node) {
                    m_jsToeFlatValid[static_cast<std::size_t>(cur)] = 0;
                    m_jsToeFlatShare[static_cast<std::size_t>(cur)] = 0.0f;
                }
            }
        }
        // The lying model, re-seated on the pose while the foot lies (the ball where it rests, the
        // ankle where it stands), and its turn back to the standing one once the foot has rolled
        // back onto its toes (flip, below).
        const glm::vec3 ballNow(m_poseGlobal[static_cast<std::size_t>(ball)][3]);
        const glm::vec3 pinNow(m_poseGlobal[node][3]);
        // The model SWITCHES back to the standing one once the foot stands again (flip: 0 while it
        // lies or unrolls, 1 after) — and its posture references are the standing ones from then
        // (a foot found lying has the plantar limit as its drag-start reference, and as the share
        // fades that would draw it back toward the floor).
        if (flatFoot && !toLying && !unrolling) {
            flip = 1.0f;
            if (!m_jsFootUnrolled[node]) {
                // (From here the foot is the tucked kneel's: its posture references and the sole's and
                // toes' held orientations are re-read off the tucked foot, as a drag that found it
                // tucked would have them, and the rise turns them flat with its progress.)
                m_jsFootUnrolled[node] = 1;
                m_jsFlatRiseBase[node] = m_jsRiseProgress;
                // The RIG's ankle pin goes where the standing ankle will stand: a heel's length
                // behind the ball, which stays where it lay. Left at the spot the ankle LAY at — a
                // foot's length ahead — the rig's support polygon (balance, the steps) stood 24cm
                // ahead of the feet, the heel row pulled the ankle 21cm forward, and every rise
                // ended on a straight leg on tiptoe with the hips 12.5cm short of the cursor.
                // (Re-seating it where the ankle STANDS at the handover, with the ball slid under
                // the ankle through the unroll, was tried on 2026-09-26 and taken out: it moved the
                // getting-up's jumps about between rigs without settling them.)
                {
                    const glm::vec3 standing = standingBallOffset(node, ball);
                    const glm::vec3 lyingBall = pin.target + m_jsFlatBallOffset[node];
                    const glm::vec3 newAnkle = lyingBall - standing;
                    rig.reseatPin(p, newAnkle.x, newAnkle.z);
                    m_jsFlatBallOffset[node] = lyingBall - pin.target; // (relative to the re-seated pin: the ball where it lay)
                }
                // The ball's row is back at its FULL weight from this tick: its target starts where the
                // ball IS and eases to the floor from there. Through the unroll the target's height —
                // no row's business then, the spring holds the ball's place only — was set to the
                // ball's and then walked a pin's step (2.5cm) back toward the LYING height by the
                // easing below, every tick: the handover found it 3cm under the ball, and 1e8 hauled
                // the ball there in one tick. A foot that had unrolled in the air took it as a twitch;
                // one standing on its toes on the floor had the next solve fail under it — the knees
                // back on the floor and the hips 25cm from the cursor for a tick, then back: 17-27cm.
                // (IK_JS_HANDOVER_BALL_TARGET_STALE is the A/B.)
                static const bool kStaleBallTarget = std::getenv("IK_JS_HANDOVER_BALL_TARGET_STALE") != nullptr; // A/B probe
                if (!kStaleBallTarget) {
                    m_jsBallTarget[node] = ballNow;
                    m_jsBallTargetValid[node] = 1;
                }
                for (std::size_t k = 0; k < m_ikFlatNodes.size(); ++k) {
                    if (m_ikFlatOwner[k] == pin.node && m_ikFlatNodes[k] >= 0 && static_cast<std::size_t>(m_ikFlatNodes[k]) < n) {
                        m_ikFlatRot[k] = glm::mat3(m_poseGlobal[static_cast<std::size_t>(m_ikFlatNodes[k])]);
                        if (static_cast<std::size_t>(m_ikFlatNodes[k]) < m_ikStartEuler.size()) {
                            m_ikStartEuler[static_cast<std::size_t>(m_ikFlatNodes[k])] = m_boneEuler[static_cast<std::size_t>(m_ikFlatNodes[k])];
                        }
                    }
                }
            }
        }
        // (The ball's target TRACKS the ball while its row is soft — whatever the model: a target
        // that ran ahead while the row hardened yanked the ball 16cm in the tick the row was back.)
        if (flat > kKneelFlatTrackFrom) {
            if (toLying) {
                m_jsFlatBallOffset[node] = ballNow - pin.target; // (the lying ball, where it rests)
                m_jsFlatHeelOffset[node] = pinNow - ballNow;
                m_jsBallTarget[node] = ballNow;
                m_jsBallTargetValid[node] = 1;
            } else if (unrolling) {
                // (Rolling back onto its toes IN PLACE: the ball's spot is the lying one, frozen; the
                // heel's relation to it is read to the switch — the tucked foot's, for the rise. Sliding
                // the spot under the ankle through the roll was tried, 2026-09-26, and taken out with
                // the rest of that variant.)
                // (... and the ball is held DOWN too, softly, its height target easing to the ball's
                // floor height at the landing pace and never above where the ball is: free in its
                // height, the foot flew 15cm into the air on a leg the rise folded up while the foot's
                // rows were off, and the returning rows brought it down in a tick — 175mm at a
                // fingertip on the third generation; that variant is gone.)
                // (... held DOWN too, behind IK_JS_UNROLL_BALL_DOWN: it measured worse than the plane-only
                // spring on all three rigs it was tried on — the knee's ceiling, below, is what keeps the
                // foot from flying.)
                const float ballFloorY = pin.target.y + standingBallOffset(node, ball).y;
                // THE FOOT COMES OFF THE FLOOR TO TURN OVER (2026-09-30; kKneelUnrollBallLift,
                // IK_JS_UNROLL_BALL_LIFT, 0 = the plane-only spring): the ball's height target rises
                // with the roll's progress, softly, and never below where the ball is. A lying foot's
                // toes point back, on their tops; a tucked foot's point forward, on their pads — the
                // toes turn OVER between the two, and on the floor they can only do it on their tips,
                // the ball a toe's length up: where the handover then found the foot, and whether the
                // returning ball row folded the toes forward (the tuck) or back (the foot lying down
                // again, the knee after it, the hips 25cm from their cursor for a tick) was the lean of
                // a toe a few degrees from vertical — 12-27cm pops on three of the eight rigs. Lifted,
                // the toes swing under in the air and the foot LANDS on them, as a person's does.
                // (It had been doing just that by accident: until the bones' frames were put right the
                // foot pitched about an axis 7 degrees off its own, its toes dug at the floor's rows,
                // and the leg folded the foot 25cm into the air.)
                const float liftY = ballFloorY + kUnrollBallLift * rig.sizeScale() * (node < m_jsFootUnrollProgress.size() ? m_jsFootUnrollProgress[node] : 0.0f);
                const float ballY = kUnrollBallLifted ? std::max(liftY, ballNow.y)
                                    : kUnrollBallDown ? std::max(ballFloorY, ballNow.y - kKneelFlatLandStep * rig.sizeScale()) : ballNow.y;
                m_jsFlatHeelOffset[node] = pinNow - ballNow;
                m_jsBallTarget[node] = glm::vec3(pin.target.x + m_jsFlatBallOffset[node].x, ballY, pin.target.z + m_jsFlatBallOffset[node].z);
                m_jsBallTargetValid[node] = 1;
            }
        }
        if (flat > 0.0f || flatFoot) {
            footFreed[p] = 1; // (the floor's rows keep the lying foot up: its ball row is gone)
        }
        if (flat > 0.0f) {
            s.footLying[p] = 1; // (... all but the ankle's and the mid-foot's, which read standing heights)
        }
        if (kKneelFlatTrace) {
            std::fprintf(stderr, "[kneel-flat] %s: want %.2f flat %.2f flip %.2f axis %d ref %.1f limit %.1f euler %.1f knee %d (pinY %.3f above %.3f) ball(%.3f %.3f %.3f) ankle(%.3f %.3f %.3f) pinY %.3f",
                         m_boneNames[node].c_str(), want, flat, flip, axis, axis >= 0 ? m_jsFootFlatRef[node][axis] : 0.0f, m_jsFootFlatLimit[node],
                         axis >= 0 ? m_boneEuler[node][axis] : 0.0f, m_jsFootKnee[node], kneePinYTrace, kneeAboveTrace, ballNow.x, ballNow.y, ballNow.z, pinNow.x, pinNow.y, pinNow.z, pin.target.y);
            {
                const int bp = m_bones[static_cast<std::size_t>(ball)].parent;
                if (bp >= 0) {
                    std::fprintf(stderr, " %s(%.3f %.3f %.3f) e(%.1f %.1f %.1f)", m_boneNames[static_cast<std::size_t>(bp)].c_str(), m_poseGlobal[static_cast<std::size_t>(bp)][3].x,
                                 m_poseGlobal[static_cast<std::size_t>(bp)][3].y, m_poseGlobal[static_cast<std::size_t>(bp)][3].z, m_boneEuler[static_cast<std::size_t>(bp)].x,
                                 m_boneEuler[static_cast<std::size_t>(bp)].y, m_boneEuler[static_cast<std::size_t>(bp)].z);
                }
            }
            if (m_jsFootKnee[node] >= 0) {
                const std::size_t k = static_cast<std::size_t>(m_jsFootKnee[node]);
                const int kp = m_bones[k].parent;
                std::fprintf(stderr, " knee(%.3f %.3f %.3f) shin(%.1f %.1f %.1f) parent %s(%.1f %.1f %.1f) foot(%.1f %.1f %.1f)", m_poseGlobal[k][3].x, m_poseGlobal[k][3].y, m_poseGlobal[k][3].z,
                             m_boneEuler[k].x, m_boneEuler[k].y, m_boneEuler[k].z, kp >= 0 ? m_boneNames[static_cast<std::size_t>(kp)].c_str() : "-",
                             kp >= 0 ? m_boneEuler[static_cast<std::size_t>(kp)].x : 0.0f, kp >= 0 ? m_boneEuler[static_cast<std::size_t>(kp)].y : 0.0f, kp >= 0 ? m_boneEuler[static_cast<std::size_t>(kp)].z : 0.0f,
                             m_boneEuler[node].x, m_boneEuler[node].y, m_boneEuler[node].z);
            }
            std::fprintf(stderr, " rise %.2f progress %.2f base %.2f unroll %.2f pin(%.3f %.3f %.3f)", m_jsRootRise, m_jsRiseProgress,
                         node < m_jsFlatRiseBase.size() ? m_jsFlatRiseBase[node] : 0.0f,
                         node < m_jsFootUnrollProgress.size() ? m_jsFootUnrollProgress[node] : 0.0f, pin.target.x, pin.target.y, pin.target.z);
            std::fputc(10, stderr);
        }
    } else if (m_jsFootFlat.size() == n && !rig.pinIsLive(p) && !rig.pinIsUser(p) && ball >= 0) {
        if (kneeFoot && !kNoKneelFlat) {
            // A LYING FOOT UNDER A DRAWN-UP KNEE RIDES ITS SHIN (2026-09-26). The knee-drag's foot
            // has no lying model — it is planted, swung over, let go of and landed by the knee
            // drag's own rows — and found LYING (its share from the kneel that made it, and the
            // ankle at its plantar limit) it was given the STANDING foot's: the sole's and toes'
            // holds at the lying orientation IN THE WORLD, which a shin lifting off the floor
            // cannot keep — the ankle dorsiflexed to its limit, the foot stood up on its toe pads
            // with the ankle 16cm up, and when the hang brought the ankle down under the knee the
            // toes flipped 147mm in one tick (the half kneel out of a flat kneel). Such a foot
            // now RIDES: its ankle keeps its lying height (footLying: the ankle's and mid-foot's
            // floor rows read standing heights), its ball row is off, and the sole's and toes'
            // holds come in with the trail's flatten toward LEVEL — the foot hangs from its shin
            // as the shin rises and turns flat for the landing, as a person's does.
            if (!m_jsFootFlatSeen[node]) {
                m_jsFootFlatSeen[node] = 1;
                const int axis = m_jsFootFlatAxis[node];
                const bool lying = axis >= 0 && m_jsFootFlat[node] > 0.5f &&
                                   std::abs(m_boneEuler[node][axis] - m_jsFootFlatLimit[node]) < kKneelFlatNearLimitDeg;
                m_jsFootFlatAtStart[node] = lying ? 1 : 0;
                m_jsFootFlat[node] = lying ? 1.0f : 0.0f;
                m_jsFlatLyingY[node] = m_poseGlobal[node][3].y; // (the lying ankle's height, as found)
                m_jsFlatRollStartY[node] = m_jsFlatLyingY[node];
            }
            lyingKneeFoot = m_jsFootFlatAtStart[node] != 0;
            s.lyingKneeFoot = s.lyingKneeFoot || lyingKneeFoot;
            flat = lyingKneeFoot ? 1.0f : 0.0f;
            float refLevel = 0.0f, pitchNowDeg = 0.0f; // (for the trace)
            if (lyingKneeFoot) {
                footFreed[p] = 1;     // (the floor's rows on the toes and the ball keep the lying foot up)
                s.footLying[p] = 1;   // (... the ankle's and the mid-foot's, which read standing heights, off)
                // ... and its TOES are held STRAIGHT at the lying stiffness (m_jsToeFlatRef/Share,
                // ikPostureModel) while it rides: at their own weak posture, bending a toe 40 degrees
                // against the floor cost less than lifting the ankle 3cm against its hang, so the
                // floor's rows bent them to their limits tick by tick as the foot turned — the hang's
                // clearance, read off the bent shape, could never take hold — and they sprang back
                // 100mm at a tip when the turning foot lifted them off. Held, the floor lifts the ankle.
                {
                    std::vector<int>& footBelow = s.subtreeBuf; // (the scratch's buffer)
                    footBelow.clear();
                    collectSubtree(pin.node, footBelow);
                    for (const int cur : footBelow) {
                        if (cur == pin.node) {
                            continue;
                        }
                        const std::size_t c = static_cast<std::size_t>(cur);
                        if (c < m_jsToeFlatValid.size()) {
                            m_jsToeFlatValid[c] = 1;
                            m_jsToeFlatRef[c] = glm::vec3(0.0f);
                            m_jsToeFlatShare[c] = 1.0f;
                        }
                    }
                }
                // ... AND TURNS TOWARD LEVEL IN THE AIR: the ankle's pitch REFERENCE (ikPostureModel reads
                // m_jsFootFlatRef at kKneelFlatStiffness over the share) eases from the plantar limit
                // the lying foot has toward the value that LEVELS the sole — read off the shin's
                // orientation as it stands, each tick — at kKneelFlatTurnStepDeg a tick, once the knee
                // has lifted the foot (over kKneeLiftFull .. kKneeTrailFull of lift). A lying foot's
                // level is 180 degrees away in pitch: no orientation row can say which way round, and
                // a foot left hanging plantar until its ankle came down landed on its toe tips pointing
                // down and back — a local minimum (any forward turn dipped the toes into the floor's
                // rows first), the foot 88 degrees from level and 15cm from its hang on every rig.
                const int axis = m_jsFootFlatAxis[node];
                if (axis >= 0) {
                    if (!m_jsFootFlatRefValid[node]) {
                        m_jsFootFlatRefValid[node] = 1;
                        m_jsFootFlatRef[node] = m_boneEuler[node]; // (the two other channels stay as found)
                    }
                    const glm::mat3 R(m_poseGlobal[node]);
                    glm::vec3 bindFore = m_ikBindPos[static_cast<std::size_t>(ball)] - m_ikBindPos[node];
                    glm::vec3 bindForeH = bindFore;
                    bindForeH.y = 0.0f;
                    if (glm::length(bindFore) > 1.0e-4f && glm::length(bindForeH) > 1.0e-4f) {
                        const glm::vec3 lateralLocal0 = glm::normalize(glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), bindForeH));
                        glm::vec3 lateralNow = R * lateralLocal0;
                        lateralNow.y = 0.0f;
                        if (glm::length(lateralNow) > 0.2f) {
                            lateralNow = glm::normalize(lateralNow);
                            const glm::vec3 headingDir = glm::normalize(glm::cross(lateralNow, glm::vec3(0.0f, 1.0f, 0.0f)));
                            const glm::vec3 fore = glm::normalize(R * bindFore);
                            const float pitchNow = std::atan2(-fore.y, glm::dot(fore, headingDir));      // toes down positive; back and down > 90
                            const float pitchBind = std::atan2(-bindFore.y, glm::length(bindForeH));     // the level sole's droop (~20 degrees)
                            const bool plantarPositive = m_jsFootFlatLimit[node] > m_jsFootFlatTuck[node];
                            const float dPlantar = glm::degrees(pitchBind - pitchNow);
                            pitchNowDeg = glm::degrees(pitchNow);
                            s.lyingFootPitchExcessDeg = std::max(s.lyingFootPitchExcessDeg, glm::degrees(pitchNow - pitchBind));
                            refLevel = glm::clamp(m_boneEuler[node][axis] + (plantarPositive ? dPlantar : -dPlantar),
                                                  m_bones[node].rotMin[axis], m_bones[node].rotMax[axis]);
                            const float turn = glm::smoothstep(kKneeLiftFull * legScale, kKneeTrailFull * legScale, kneeLift);
                            const float step = kKneelFlatTurnStepDeg * 2.0f * turn;
                            const float d = glm::clamp(refLevel - m_jsFootFlatRef[node][axis], -step, step);
                            m_jsFootFlatRef[node][axis] += d;
                            if (std::abs(d) > 1.0e-3f) {
                                s.flatEasing = true;
                            }
                        }
                    }
                }
            }
            if (kKneelFlatTrace) {
                std::fprintf(stderr, "[kneel-flat] %s: the dragged knee's foot, lying %d, pitch now %.1f, ref %.1f -> level %.1f, lift %.3f\n", m_boneNames[node].c_str(),
                             lyingKneeFoot ? 1 : 0, pitchNowDeg, m_jsFootFlatAxis[node] >= 0 ? m_jsFootFlatRef[node][m_jsFootFlatAxis[node]] : 0.0f, refLevel, kneeLift);
            }
            if (!lyingKneeFoot) {
                m_jsFootFlatRefValid[node] = 0;
            }
        } else {
            // (A flat kneel A/B'd off: no lying model this drag.)
            m_jsFootFlat[node] = 0.0f;
            m_jsFootFlatRefValid[node] = 0;
        }
    }
}

} // namespace pose
