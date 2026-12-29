// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file hairsubstep.cpp
 * @brief THE HAIR, ONE SUBSTEP: the free chains moved by one substep of at most 1/240 s (a tick is
 *        cut into them: Sim::step), guide by guide, in its stages. Qt-free (std + GLM).
 *
 * THE STAGES (Sim::Substep, run in this order for each guide that is free and awake):
 *   1a. hang          THE HANG: the guide's styled shape for the head as it stands — the held part
 *                     where the head carries it, and past it the shape RE-HUNG, each segment in
 *                     the direction it was modelled in against the world's down, turned with the
 *                     head's heading and not with its tilt (kHangLength's note) — and how each
 *                     styled place's frame moved over the substep;
 *   1b. carry         THE SWAY or THE WEIGHT below 1: the free nodes carried by that share of
 *                     their styled places' motion over the substep (no velocity in it: it is the
 *                     head's, not a throw);
 *   2a. forces        gravity, and each free node's spring toward its styled place (1a) — the
 *                     place lifted, in the styled pose, by what gravity sags it on that spring
 *                     (across a hanging segment; across and along a rising one), so that a figure
 *                     standing as imported holds her hair exactly as modelled;
 *   2b. bend          the angle the chain turns by at each node drawn toward the angle the styled
 *                     shape turns by there (1a; an energy: no force, no torque of its own);
 *   2c. integrate     held nodes to the head; free nodes' velocities integrated and damped — a
 *                     node the body or the floor held at the substep before lightly, one in free
 *                     air as light hair is, on its speed against the head's motion
 *                     (Settings::airDamping), with a light drag on its speed as it is;
 *   2d. dampBend      each segment's two ends' motion across it damped, exactly;
 *   2e. predict       the free nodes' places predicted;
 *   3.  follow        FOLLOW THE LEADER from the root (each node back at its segment's length from
 *                     the one before, turned back to THE FOLD LIMIT), then out of the body and off
 *                     the floor (the caller's collision), with friction — once, unless THE
 *                     CONTACT ROUNDS are asked for (kContactRounds, 1 by default);
 *   3b. sweepAgain    ... and again from the root, as the collision left the nodes — only where
 *                     more sweeps are asked for (kSweeps, 1 by default: nothing runs);
 *   3c. squashMargins THE SQUASH and THE PINCH: margins given up where the floor holds a node or
 *                     the skin pinches it;
 *   4.  velocities    the velocities from where the nodes went, less the share of the NEXT node's
 *                     correction that follow-the-leader put in (Mueller et al.'s: without it the
 *                     step pumps energy into the chain); a node the collision pushed keeps no
 *                     velocity into the body and slides on it with friction — less what friction
 *                     took of its slip.
 * (Step 1 — the held nodes go where the head carries them, the head interpolated across the tick —
 * is the caller's: Sim::step hands each substep the head as it stands then.)
 *
 * Every stage's arithmetic is the substep's as it was written in one function, in the same order
 * (the split into stages left the hair check's digest, tools/hair/check_hair.cpp --digest, the
 * same to the bit).
 */

#include "hairsim.h"
#include "hairsim_detail.h"

#include "envlever.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>

namespace pose::hair {

using namespace detail; // (the motion's constants and helpers: hairsim_detail.h)

namespace {

/// A/B levers (each the behaviour before the rule it names; util/envlever.h reads them): no bend
/// constraint, the chain as a rope (POSESTUDIO_HAIR_NO_BEND); a push kept in the velocity
/// (POSESTUDIO_HAIR_PUSH_KEEPS_VELOCITY).
const bool kBendOff = pose::envSet("POSESTUDIO_HAIR_NO_BEND");
const bool kPushKeepsVelocity = pose::envSet("POSESTUDIO_HAIR_PUSH_KEEPS_VELOCITY");
/// ... a pushed node's velocity read with the push in it (POSESTUDIO_HAIR_PUSH_VELOCITY_KEPT).
const bool kPushVelocityKept = pose::envSet("POSESTUDIO_HAIR_PUSH_VELOCITY_KEPT");
/// ... the styled place lifted by all of the sag, along the lock too (POSESTUDIO_HAIR_LIFT_WHOLE).
const bool kLiftWhole = pose::envSet("POSESTUDIO_HAIR_LIFT_WHOLE");
/// ... lifted across the segment alone, a RISING segment too, as before 2026-12-17
/// (POSESTUDIO_HAIR_LIFT_ACROSS_ONLY): a lock flipped up at its end, an upswept crest, sags or
/// buckles standing as imported.
const bool kLiftAcrossOnly = pose::envSet("POSESTUDIO_HAIR_LIFT_ACROSS_ONLY");
/// ... no Coulomb friction: a pushed node slides on the skin with the drag alone (POSESTUDIO_HAIR_NO_COULOMB).
const bool kNoCoulomb = pose::envSet("POSESTUDIO_HAIR_NO_COULOMB");
/// ... friction's hold on a node's place left out of its velocity, as before 2026-12-19
/// (POSESTUDIO_HAIR_FRICTION_LEAVES_SPEED): friction held the node still a substep at a time and
/// left it the speed it would have slipped at, which grew until it broke away — under the air's
/// damping a lock lying on the skin crept off it and never came to rest.
const bool kFrictionLeavesSpeed = pose::envSet("POSESTUDIO_HAIR_FRICTION_LEAVES_SPEED");
/// ... the friction of 0.6 and 0.4 as first built (POSESTUDIO_HAIR_SLIPPERY; kStaticFriction's note).
const bool  kSlippery = pose::envSet("POSESTUDIO_HAIR_SLIPPERY");
/// ... a node in free air damped on its speed as it is, at airDamping, as a held node is at the
/// damping (POSESTUDIO_HAIR_AIR_ABSOLUTE; Settings::airDamping's note: hair falls through the air at
/// half a metre a second) — and at the held nodes' damping with POSESTUDIO_HAIR_AIR_AS_CONTACT.
const bool kAirAbsolute = pose::envSet("POSESTUDIO_HAIR_AIR_ABSOLUTE") || kAirAsContact; // (kAirAsContact: hairsim_detail.h)
/// The air's growing drag on ALL of a node's speed against the head's motion, what its own forces
/// drive included (Settings::airDrag's note: what falls, falls in slow motion).
const bool kAirDragAll = pose::envSet("POSESTUDIO_HAIR_AIR_DRAG_ALL");
const float kStaticFrictionUsed = kSlippery ? 0.6f : kStaticFriction;
const float kSlidingFrictionUsed = kSlippery ? 0.4f : kSlidingFriction;
/// A rope moved as a lock is — a lock's grip on the skin and a lock's fold limit
/// (POSESTUDIO_HAIR_ROPE_AS_LOCK; kRopeStaticFriction's note) — and the rope's own numbers
/// (POSESTUDIO_HAIR_ROPE_FRICTION: the static one, the sliding 0.6 of it; POSESTUDIO_HAIR_ROPE_BEND:
/// radians per metre).
const bool  kRopeAsLock = pose::envSet("POSESTUDIO_HAIR_ROPE_AS_LOCK");
const float kRopeStaticUsed = pose::envNonEmptyOr("POSESTUDIO_HAIR_ROPE_FRICTION", kRopeStaticFriction);
const float kRopeSlidingUsed = pose::envSet("POSESTUDIO_HAIR_ROPE_FRICTION") ? 0.6f * kRopeStaticUsed : kRopeSlidingFriction;
const float kRopeBendUsed = pose::envNonEmptyOr("POSESTUDIO_HAIR_ROPE_BEND", kRopeMostBendPerMetre);
/// ... no fold limit (POSESTUDIO_HAIR_NO_FOLD_LIMIT).
const bool kNoFoldLimit = pose::envSet("POSESTUDIO_HAIR_NO_FOLD_LIMIT");
/// ... no pinch: the margins kept in a crease of the skin narrower than they are
/// (POSESTUDIO_HAIR_NO_PINCH).
const bool kNoPinch = pose::envSet("POSESTUDIO_HAIR_NO_PINCH");
/// The squash giving way a margin below nothing too, as before 2026-12-19
/// (POSESTUDIO_HAIR_SQUASH_ALL_MARGINS; Stage's givenWay).
const bool kSquashAllMargins = pose::envSet("POSESTUDIO_HAIR_SQUASH_ALL_MARGINS");
/// How many follow-the-leader and collision sweeps a substep makes (POSESTUDIO_HAIR_SWEEPS, 1-4).
const int kSweeps = std::clamp(pose::envIntOr("POSESTUDIO_HAIR_SWEEPS", 1), 1, 4);
/// THE CONTACT ROUNDS: how many times a node the collision moved is put back at its segment's
/// length from the node before it and collided again, in the same substep
/// (POSESTUDIO_HAIR_CONTACT_ROUNDS, 1-6; 1 = collided once, the segment left as the push left it).
const int kContactRounds = std::clamp(pose::envIntOr("POSESTUDIO_HAIR_CONTACT_ROUNDS", 1), 1, 6);
/// The bend's stiffness at a hold of 1 (POSESTUDIO_HAIR_BEND_STIFFNESS, 1/s^2; kBendStiffness's note).
const float kBendStiffnessUsed = pose::envNonEmptyOr("POSESTUDIO_HAIR_BEND_STIFFNESS", kBendStiffness);
/// POSESTUDIO_HAIR_WATCH=<guide>: that guide's free nodes printed at every substep (a diagnosis:
/// where each went, what the collision and follow-the-leader moved it by, its speed).
const int kWatchGuide = static_cast<int>(pose::envNonEmptyOr("POSESTUDIO_HAIR_WATCH", -1.0f));

int       g_watchCount = 0;

} // namespace

/**
 * @struct Sim::Substep
 * @brief One guide's substep: the substep's numbers (the same for every guide), the guide's state
 *        bound by name, and the stages (the file comment's list), each a member run in order by
 *        Sim::substep. A stage reads and writes the guide's state through these references, so
 *        its body reads as the substep's own code did.
 */
struct Sim::Substep {
    /// What the substep is for every guide (made once a substep, Sim::substep).
    struct Numbers {
        glm::mat4      head{1.0f};      ///< The head as it stands this substep.
        glm::vec3      gravityDir{0.0f}; ///< The world's down (unit).
        float          h = 0.0f;        ///< The substep's length (s).
        float          decay = 1.0f;    ///< The velocities' damping over it where the body or the floor holds a node, e^(-damping h) ...
        float          decayAir = 1.0f; ///< ... in free air, on the speed against the head's motion, e^(-airDamping h) ...
        float          airDrag = 0.0f;  ///< ... which grows by this per metre a second of that speed (Settings::airDrag) ...
        float          decayDrag = 1.0f; ///< ... and the drag on a free node's speed as it is, e^(-drag h) (Settings::damping).
        float          slide = 1.0f;    ///< A pushed node's slide over it, e^(-kFriction h).
        glm::vec3      gravity{0.0f};   ///< kGravity along the world's down, times THE WEIGHT.
        float          liftG = 0.0f;    ///< What the styled place is lifted to answer: kGravity times the weight, at most 1.
        float          carry = 0.0f;    ///< THE SWAY or THE WEIGHT below 1: the share of the head's motion the free nodes are carried by ...
        glm::mat4      headStep{1.0f};  ///< ... the head's motion over the substep (head after times head before, inverted): the carry's, and the free-air damping's ...
        bool           hung = false;    ///< THE HANG: whether the styled shape re-hangs at all (a weight above nothing) ...
        float          hangShare = 0.0f; ///< ... by how much (the weight, at most 1) ...
        glm::mat4      headBefore{1.0f}; ///< ... the head as it stood at the substep before ...
        glm::quat      headQ{1.0f, 0.0f, 0.0f, 0.0f}, headingQ{1.0f, 0.0f, 0.0f, 0.0f}; ///< ... the head's rotation and its heading alone, now ...
        glm::quat      headBeforeQ{1.0f, 0.0f, 0.0f, 0.0f}, headingBeforeQ{1.0f, 0.0f, 0.0f, 0.0f}; ///< ... and before ...
        bool           carries = false; ///< ... whether there is any carry (a sway and a weight of 1 and more: none, the code path not taken).
        float          bendK = 0.0f;    ///< The bend's spring at this hold (1/s^2) ...
        float          stableK = 0.0f;  ///< ... the most it may stiffen to (kBendStableShare's note) ...
        float          bendC = 0.0f;    ///< ... and its damping (1/s).
        float          phasePrev = 0.0f, phase = 0.0f; ///< The substep's place in the tick (Collide).
        const Collide* collide = nullptr;
    };

    Substep(Sim& owner, std::size_t guideIndex, const Numbers& at);

    void hang();          ///< 1a.
    void carry();         ///< 1b.
    void forces();        ///< 2a.
    void bend();          ///< 2b.
    void integrate();     ///< 2c.
    void dampBend();      ///< 2d.
    void predict();       ///< 2e.
    void follow();        ///< 3.
    void sweepAgain();    ///< 3b.
    void squashMargins(); ///< 3c.
    void velocities();    ///< 4.
    /// POSESTUDIO_HAIR_WATCH: node @p n of the watched guide as stage 4 leaves it (@p rawV its
    /// velocity from where it went, @p ftlV the follow-the-leader correction's share of it).
    void watch(std::size_t n, const glm::vec3& rawV, const glm::vec3& ftlV) const;

private:
    /// What node @p n keeps from the head's skin, the body's: its margins less their squash.
    /// What node @p n keeps from the head's skin and the body's now: its margin, given way by its
    /// squash — a margin ABOVE nothing only. (One below nothing says how deep in the skin the node
    /// may stay, as modelled; given way with the rest it shrank toward nothing, and a lock squeezed
    /// between the floor and the skin was pushed OUT of the skin by its own squash.)
    float marginHead(std::size_t n) const { return givenWay(headMargin[n], n); }
    float marginBody(std::size_t n) const { return givenWay(bodyMargin[n], n); }
    /// Whether the guide is a ROPE and moves as one (a braid: kRopeStaticFriction's note).
    bool isRope() const { return guide.rope && !kRopeAsLock; }
    float givenWay(float margin, std::size_t n) const { return margin > 0.0f || kSquashAllMargins ? margin * (1.0f - squash[n]) : margin; }
    /// Where follow-the-leader puts node @p n: at its segment's length from the node before it,
    /// toward where it stands — turned back to THE FOLD LIMIT if it turns further from the segment
    /// before (the root's: the head's straight continuation of the first segment).
    glm::vec3 place(std::size_t n) const;
    /// THE LIFT of node @p n in the styled pose: how far above its styled place the spring's rest
    /// stands so that gravity sags it back onto it (forces' note; nothing for a node with no spring).
    glm::vec3 liftOf(std::size_t n) const;
    /// THE HANG for the head @p headM (its rotation @p hq, its heading alone @p heading): each
    /// node's styled place into @p placed, the frame its segment and its lift are turned by into
    /// @p frame and, where asked for, the place with its lift into @p withLift.
    void styledFor(const glm::mat4& headM, const glm::quat& hq, const glm::quat& heading, glm::vec3* placed, glm::quat* frame, glm::vec3* withLift) const;
    /// How far riding its STYLED PLACE'S FRAME over the substep would move a node of @p n standing
    /// at @p at: the frame's own motion — the head's, whole, on the held part; past it the head's
    /// heading and the travel of where the lock hangs from, and nothing of the head's tilt.
    glm::vec3 styledMove(std::size_t n, const glm::vec3& at) const { return styled[n] + styledTurned[n] * (at - styledWas[n]) - at; }

    // --- the substep (Numbers, copied so that the stages read them by name) ----------------------
    const glm::mat4      head;
    const glm::vec3      gravityDir;
    const float          h;
    const float          decay, decayAir, airDrag, decayDrag, slide;
    const glm::vec3      gravity;
    const float          liftG, carryShare;
    const glm::mat4      headStep;
    const bool           carries;
    const bool           hung;
    const float          hangShare;
    const glm::mat4      headBefore;
    const glm::quat      headQ, headingQ, headBeforeQ, headingBeforeQ;
    const float          bendK, stableK, bendC;
    const float          phasePrev, phase;
    const Collide&       collide;

    // --- the guide --------------------------------------------------------------------------------
    Sim&                            sim; ///< (The step's report: m_travel and which node.)
    const std::size_t               g;
    const Guide&                    guide;
    std::vector<glm::vec3>&         x;    ///< Where each node is (moved to where it went, in 4).
    std::vector<glm::vec3>&         v;    ///< ... how fast it moves.
    std::vector<glm::vec3>&         corr; ///< ... this substep's follow-the-leader correction.
    const std::size_t               count;
    const std::vector<float>&       styleK;     ///< Per node: its stiffness toward its styled place (Sim::m_k).
    const std::vector<float>&       restLen;    ///< Per segment: its rest length (Sim::m_len).
    const std::vector<float>&       restTurn;   ///< Per node: how far the chain turns there as modelled.
    const std::vector<float>&       hangOf;     ///< Per node: how far its styled direction has gone over to the hung one (Sim::m_hang).
    const float*                    styleTurn;  ///< Per node: how far the STYLED shape turns there — as modelled, or re-hung (1a).
    const std::vector<float>&       headMargin; ///< Per node: what it keeps from the head's skin as modelled.
    const std::vector<float>&       bodyMargin; ///< ... and from the body's.
    const std::vector<float>&       reach;      ///< Per node: the floor's line this tick (Sim::floorLine).
    std::vector<float>&             squash;     ///< Per node: THE SQUASH (Sim::m_squash).
    std::vector<glm::vec3>&         skinPush;   ///< Per node: which way the skin alone last pushed it.
    std::vector<char>&              touched;    ///< Per node: whether the collision pushed it at the substep before (Sim::m_touched).
    const glm::vec3                 rootBefore; ///< The head's straight continuation of the first segment, before the root.

    // --- the working buffers (Sim's, one guide at a time) ----------------------------------------
    glm::vec3* p = nullptr;        ///< Where each node is going (predicted, then placed).
    glm::vec3* pushed = nullptr;   ///< What the collision moved it by.
    glm::vec3* carried = nullptr;  ///< How far the surface that pushed it moved.
    glm::vec3* a = nullptr;        ///< Its acceleration.
    glm::vec3* normal = nullptr;   ///< The surface's outward normal where it first pushed it, else nothing.
    char*      squeezed = nullptr; ///< Whether the floor held it or the skin pinched it.
    glm::vec3* friction = nullptr; ///< What friction moved it by, along the surface (kept in its velocity: 4).
    glm::vec3* styled = nullptr;   ///< THE HANG: each node's styled place for the head as it stands ...
    glm::vec3* lifted = nullptr;   ///< ... with its lift (what the spring pulls toward) ...
    glm::vec3* styledWas = nullptr; ///< ... where the styled place stood a substep ago ...
    glm::quat* styledTurned = nullptr; ///< ... and how its frame has turned since (styledMove).
};

Sim::Substep::Substep(Sim& owner, std::size_t guideIndex, const Numbers& at)
    : head(at.head), gravityDir(at.gravityDir), h(at.h), decay(at.decay), decayAir(at.decayAir), airDrag(at.airDrag), decayDrag(at.decayDrag), slide(at.slide),
      gravity(at.gravity),
      liftG(at.liftG),
      carryShare(at.carry), headStep(at.headStep), carries(at.carries), hung(at.hung), hangShare(at.hangShare), headBefore(at.headBefore),
      headQ(at.headQ), headingQ(at.headingQ), headBeforeQ(at.headBeforeQ), headingBeforeQ(at.headingBeforeQ), bendK(at.bendK),
      stableK(at.stableK), bendC(at.bendC), phasePrev(at.phasePrev), phase(at.phase), collide(*at.collide), sim(owner), g(guideIndex),
      guide(owner.m_guides[guideIndex]), x(owner.m_x[guideIndex]), v(owner.m_v[guideIndex]), corr(owner.m_corr[guideIndex]), count(x.size()),
      styleK(owner.m_k[guideIndex]), restLen(owner.m_len[guideIndex]), restTurn(owner.m_restTurn[guideIndex]),
      hangOf(owner.m_hang[guideIndex]), styleTurn(owner.m_restTurn[guideIndex].data()),
      headMargin(owner.m_marginHead[guideIndex]), bodyMargin(owner.m_marginBody[guideIndex]), reach(owner.m_reachUsed[guideIndex]),
      squash(owner.m_squash[guideIndex]), skinPush(owner.m_skinPush[guideIndex]), touched(owner.m_touched[guideIndex]),
      rootBefore(apply(head, 2.0f * guide.rest[0] - guide.rest[1])) {
    if (sim.m_scratch.size() < count) {
        sim.m_scratch.resize(count);
        sim.m_pushed.resize(count);
        sim.m_carried.resize(count);
        sim.m_accel.resize(count);
        sim.m_normal.resize(count);
        sim.m_squeezed.resize(count);
        sim.m_friction.resize(count);
    }
    if (hung && sim.m_styled.size() < count) {
        sim.m_styled.resize(count);
        sim.m_styledLifted.resize(count);
        sim.m_styledWas.resize(count);
        sim.m_styledTurned.resize(count);
        sim.m_styledFrame.resize(count);
        sim.m_styledTurn.resize(count);
    }
    styled = sim.m_styled.data();
    lifted = sim.m_styledLifted.data();
    styledWas = sim.m_styledWas.data();
    styledTurned = sim.m_styledTurned.data();
    p = sim.m_scratch.data();
    pushed = sim.m_pushed.data();
    carried = sim.m_carried.data();
    a = sim.m_accel.data();
    normal = sim.m_normal.data();
    squeezed = sim.m_squeezed.data();
    friction = sim.m_friction.data();
}

void Sim::substep(const glm::mat4& headBefore, const glm::mat4& head, const glm::vec3& gravityDir, float h, float damping,
                  float airDamping, float airDrag, float drag, float hold, float weight, float carry, float phasePrev, float phase,
                  const Collide& collide) {
    Substep::Numbers at;
    at.head = head;
    at.gravityDir = gravityDir;
    at.h = h;
    at.decay = std::exp(-damping * h);
    at.decayAir = std::exp(-airDamping * h);
    at.airDrag = airDrag;
    at.decayDrag = std::exp(-drag * h);
    at.slide = std::exp(-kFriction * h);
    // THE WEIGHT scales gravity; the styled place's lift answers it up to the weight the hair was
    // styled for (1): lighter, the lift is as light and she stands as styled; heavier, the rest of
    // the weight sags it (Settings::weight).
    at.gravity = (kGravity * weight) * gravityDir;
    at.liftG = kGravity * std::min(weight, 1.0f);
    // THE SWAY or THE WEIGHT below 1: the free nodes carried by that share of the head's motion
    // (Settings::sway, Settings::weight) — the head's motion, which the free-air damping is taken
    // against too (2c).
    at.carries = carry > 0.0f;
    at.carry = carry;
    at.headStep = head * glm::inverse(headBefore);
    // THE HANG (kHangLength's note), by the weight: weightless hair keeps the head's tilt whole.
    at.hangShare = kStyleRidesHead ? 0.0f : std::min(weight, 1.0f);
    at.hung = at.hangShare > 0.0f;
    if (at.hung) {
        at.headBefore = headBefore;
        at.headQ = glm::normalize(glm::quat_cast(glm::mat3(head)));
        at.headingQ = headingOf(at.headQ, -gravityDir);
        at.headBeforeQ = glm::normalize(glm::quat_cast(glm::mat3(headBefore)));
        at.headingBeforeQ = headingOf(at.headBeforeQ, -gravityDir);
    }
    // The bend's spring (1/s^2) and its damping (1/s) at this hold, and the most it may stiffen to.
    at.bendK = kBendOff ? 0.0f : kBendStiffnessUsed * hold * hold;
    at.stableK = (kBendStableShare / (4.0f * h)) * (kBendStableShare / (4.0f * h));
    at.bendC = kBendOff ? 0.0f : 2.0f * kBendDampingShare * std::sqrt(std::max(at.bendK, 0.0f));
    at.phasePrev = phasePrev;
    at.phase = phase;
    at.collide = &collide;
    for (std::size_t g = 0; g < m_guides.size(); ++g) {
        const Guide& guide = m_guides[g];
        if (!guide.free() || (g < m_asleep.size() && m_asleep[g] != 0)) {
            continue;
        }
        Substep s(*this, g, at);
        if (at.hung) {
            s.hang();
        }
        if (at.carries) {
            s.carry();
        }
        s.forces();
        s.bend();
        s.integrate();
        s.dampBend();
        s.predict();
        s.follow();
        s.sweepAgain();
        s.squashMargins();
        s.velocities();
    }
}

glm::vec3 Sim::Substep::liftOf(std::size_t n) const {
    const float k = styleK[n];
    if (!(k > 1.0e-3f) || guide.held[n] >= 0.999f) {
        return glm::vec3(0.0f);
    }
    glm::vec3 lift(0.0f, liftG / k, 0.0f);
    if (!kLiftWhole && n > 0) {
        const glm::vec3 seg = guide.rest[n] - guide.rest[n - 1];
        const float     len2 = glm::dot(seg, seg);
        if (len2 > 1.0e-12f && (kLiftAcrossOnly || seg.y <= 0.0f)) {
            lift -= seg * (glm::dot(lift, seg) / len2);
        }
    }
    return lift;
}

void Sim::Substep::styledFor(const glm::mat4& headM, const glm::quat& hq, const glm::quat& heading, glm::vec3* placed, glm::quat* frame,
                             glm::vec3* withLift) const {
    sim.hungPlaces(g, headM, hq, heading, gravityDir, hangShare, Sim::Lean::AsKept, placed, frame);
    if (withLift != nullptr) {
        const float* kept = !kLeanKept && g < sim.m_kept.size() && sim.m_kept[g].size() == count ? sim.m_kept[g].data() : nullptr;
        for (std::size_t n = 0; n < count; ++n) {
            withLift[n] = placed[n] + frame[n] * liftOf(n);
            if (kept == nullptr || !(kept[n] < 1.0f) || n == 0) {
                continue;
            }
            // (A node whose trend has been turned toward plumb: its lift is what gravity sags it by
            // ACROSS THE SEGMENT AS IT NOW HANGS — liftOf's rule, in the world — by the share of its
            // lean it gave up. Turned with the frame, the lift of a segment modelled at a lean
            // stood sideways of the plumb one and held it off plumb by a third of that lean.)
            const float k = styleK[n];
            if (!(k > 1.0e-3f) || guide.held[n] >= 0.999f) {
                continue;
            }
            const glm::vec3 up = -gravityDir;
            glm::vec3       lift = up * (liftG / k);
            const glm::vec3 seg = placed[n] - placed[n - 1];
            const float     len2 = glm::dot(seg, seg);
            if (!kLiftWhole && len2 > 1.0e-12f && (kLiftAcrossOnly || glm::dot(seg, up) <= 0.0f)) {
                lift -= seg * (glm::dot(lift, seg) / len2);
            }
            withLift[n] = placed[n] + glm::mix(frame[n] * liftOf(n), lift, 1.0f - kept[n]);
        }
    }
}

void Sim::Substep::hang() {
    // 1a. THE HANG (kHangLength's note): the styled shape for the head as it stands and as it
    //     stood a substep ago — how each styled place's FRAME moved between the two is what the
    //     carry moves a node by and what the free air's damping is taken against (styledMove:
    //     riding the head rigidly, a lock hanging half a metre below a head that tilts would be
    //     swung up with it like a rod; riding the styled place's travel alone, with no turn, a
    //     lock that lags a quick turn of the head's heading was dragged across its own circle
    //     and lagged half as far again) — and how far the re-hung shape turns at each node,
    //     which is what the bend holds and the fold limit is counted from (held to the turns as
    //     modelled, the bend would fight the turn the hair makes where it leaves a tilted head).
    glm::quat* frameWas = sim.m_styledFrame.data();
    styledFor(headBefore, headBeforeQ, headingBeforeQ, styledWas, frameWas, nullptr);
    styledFor(head, headQ, headingQ, styled, styledTurned, lifted);
    float* turn = sim.m_styledTurn.data();
    for (std::size_t n = 0; n < count; ++n) {
        styledTurned[n] = glm::normalize(styledTurned[n] * glm::conjugate(frameWas[n]));
        turn[n] = 0.0f;
        if (n + 1 < count) {
            const glm::vec3 a0 = styled[n] - (n > 0 ? styled[n - 1] : rootBefore), b0 = styled[n + 1] - styled[n];
            const float     la = glm::length(a0), lb = glm::length(b0);
            if (la > 1.0e-9f && lb > 1.0e-9f) {
                turn[n] = std::acos(std::clamp(glm::dot(a0, b0) / (la * lb), -1.0f, 1.0f));
            }
        }
    }
    styleTurn = turn;
}

void Sim::Substep::carry() {
    // 1b. THE CARRY (a Sway or a Weight below 1: the larger of what each lacks of 1, Sim::step's
    //     carryShare): each free node carried by that share of where riding the head would take it
    //     over this substep — moved, not thrown: its velocity is left as it was, so the head's
    //     motion leaves only the rest of it behind as a swing. (The chain carried whole keeps its
    //     lengths and its bends.)
    for (std::size_t n = 0; n < count; ++n) {
        if (guide.held[n] < 0.999f) {
            x[n] += carryShare * (hung ? styledMove(n, x[n]) : apply(headStep, x[n]) - x[n]);
        }
    }
}

void Sim::Substep::forces() {
    // 2a. Gravity and each free node's spring toward its styled place as the head carries it —
    //     the place lifted by its own sag in the styled pose, by gravity's part ACROSS the segment
    //     into the node alone: what the chain's length takes (a lock that hangs straight down
    //     holds itself up by its length) needs no holding up, and a lift along the lock would, in
    //     a bow, push hanging hair forward over the head. A segment that RISES from the node
    //     before it holds nothing up by its length: gravity along it presses the node back down
    //     the lock, a column the spring alone does not keep upright (an upswept fringe, a crest, a
    //     loop over a bun sagged as soon as the figure was imported): it is lifted along too, so
    //     the styled place is an equilibrium of the spring alone there. (No step where a segment
    //     turns from hanging to rising: the lift's part along a level segment is nothing.)
    if (hung) {
        // (THE HANG: toward the styled place re-hung, 1a. A cap on the spring's pull, 2.5 g, stood
        // here for a day: lying, falling and tilted it moved nothing that showed, and the settle
        // check 3.5 mm.)
        for (std::size_t n = 0; n < count; ++n) {
            a[n] = glm::vec3(0.0f);
            if (guide.held[n] >= 0.999f) {
                continue;
            }
            a[n] = gravity;
            const float k = styleK[n];
            if (k > 1.0e-3f) {
                a[n] += k * (lifted[n] - x[n]);
            }
        }
        return;
    }
    for (std::size_t n = 0; n < count; ++n) {
        a[n] = glm::vec3(0.0f);
        if (guide.held[n] >= 0.999f) {
            continue;
        }
        a[n] = gravity;
        const float k = styleK[n];
        if (k > 1.0e-3f) {
            glm::vec3 lift(0.0f, liftG / k, 0.0f);
            if (!kLiftWhole && n > 0) {
                const glm::vec3 seg = guide.rest[n] - guide.rest[n - 1];
                const float     len2 = glm::dot(seg, seg);
                if (len2 > 1.0e-12f) {
                    if (kLiftAcrossOnly || seg.y <= 0.0f) {
                        lift -= seg * (glm::dot(lift, seg) / len2);
                    }
                }
            }
            a[n] += k * (apply(head, guide.rest[n] + lift) - x[n]);
        }
    }
}

void Sim::Substep::bend() {
    // 2b. THE BEND: at every node with a segment on either side, the angle the chain turns by
    //     there drawn toward the angle it turns by as modelled — the energy 1/2 k (turn - styled
    //     turn)^2 and its exact forces on the three nodes, which add up to no force and no torque
    //     (the root's segment into it is the head's straight continuation of the first, carried
    //     by the head: the root keeps its styled direction off the scalp). Stiffer past
    //     kFoldFrom of the most a segment may turn, so a lock bends round a shoulder but does not
    //     fold back on itself. (As a pull of each node toward its styled direction carried down
    //     the chain as it stands, with the node before it pushed back alone — the first cut — the
    //     bend was no energy: the pair turned the chain, the direction it pulled toward moved with
    //     the chain, and lying on the floor every long lock went round at half a metre a second
    //     for good.)
    if (!(bendK > 0.0f)) {
        return;
    }
    for (std::size_t n = 0; n + 1 < count; ++n) {
        const bool prevFree = n > 0 && guide.held[n - 1] < 0.999f;
        const bool midFree = guide.held[n] < 0.999f;
        const bool nextFree = guide.held[n + 1] < 0.999f;
        if (!prevFree && !midFree && !nextFree) {
            continue;
        }
        const glm::vec3 prev = n > 0 ? x[n - 1] : rootBefore;
        const glm::vec3 segA = x[n] - prev, segB = x[n + 1] - x[n];
        const float     lenA = glm::length(segA), lenB = glm::length(segB);
        if (lenA < 1.0e-9f || lenB < 1.0e-9f) {
            continue;
        }
        const glm::vec3 dirA = segA / lenA, dirB = segB / lenB;
        const float     cosTurn = std::clamp(glm::dot(dirA, dirB), -1.0f, 1.0f);
        const float     sinTurn = std::sqrt(std::max(0.0f, 1.0f - cosTurn * cosTurn));
        const float     dev = std::acos(cosTurn) - styleTurn[n];
        if (sinTurn < 1.0e-4f || std::abs(dev) < 1.0e-6f) {
            continue; // (straight: which way it turns is undefined, and so no force)
        }
        const float len = restLen[n];
        const float most = std::min(kMostBend, kMostBendPerMetre * len);
        const float past = std::max(0.0f, dev - kFoldFrom * most) / std::max(1.0e-4f, most);
        const float k = std::min(bendK * (1.0f + kFoldStiffen * past * past), stableK) * len * len;
        // F = k dev / sin(turn) * d cos(turn) / dx (the three nodes' gradients of the cosine).
        const float     scale = k * dev / sinTurn;
        const glm::vec3 toNext = scale * (dirA - dirB * cosTurn) / lenB;
        const glm::vec3 toPrev = -scale * (dirB - dirA * cosTurn) / lenA;
        if (nextFree) {
            a[n + 1] += toNext;
        }
        if (prevFree) {
            a[n - 1] += toPrev;
        }
        if (midFree) {
            a[n] -= toNext + toPrev;
        }
    }
}

void Sim::Substep::integrate() {
    // 2c. Held nodes to the head; free ones' velocities integrated and damped — a node the body or
    //     the floor held at the substep before (the collision pushed it) lightly, where friction
    //     holds it; one in free air as light hair is, on its speed against the head's motion (the
    //     speed riding the head would give it, less what the carry has moved it by), the harder the
    //     faster it goes against it in a way nothing drives (Settings::airDrag), with a light drag
    //     on its speed as it is (Settings::airDamping's note).
    for (std::size_t n = 0; n < count; ++n) {
        if (guide.held[n] >= 0.999f) {
            p[n] = apply(head, guide.rest[n]);
            continue;
        }
        if (touched[n] != 0 || kAirAbsolute) {
            v[n] = (v[n] + h * a[n]) * (touched[n] != 0 ? decay : decayAir);
        } else {
            const glm::vec3 ride = (1.0f - carryShare) * (hung ? styledMove(n, x[n]) : apply(headStep, x[n]) - x[n]) / h;
            const glm::vec3 against = v[n] + h * a[n] - ride;
            // (What the node's own forces drive — its speed against the head's motion along the
            // way they push it — is spared the drag that grows with speed: Settings::airDrag.)
            if (!(airDrag > 0.0f)) {
                v[n] = (ride + against * decayAir) * decayDrag;
                continue;
            }
            glm::vec3   driven(0.0f);
            const float a2 = glm::dot(a[n], a[n]);
            if (!kAirDragAll && a2 > 1.0e-12f) {
                const float along = glm::dot(against, a[n]);
                if (along > 0.0f) {
                    driven = a[n] * (along / a2);
                }
            }
            const glm::vec3 undriven = against - driven;
            const float     fast = std::exp(-airDrag * glm::length(undriven) * h);
            v[n] = (ride + (driven + undriven * fast) * decayAir) * decayDrag;
        }
    }
}

void Sim::Substep::dampBend() {
    // 2d. THE BEND'S DAMPING: across each segment, the motion of its two ends square to it
    //     relative to each other decays as e^(-bendC t) — exactly, segment by segment from the
    //     root, each a share of the pair's relative motion taken from both alike (no momentum
    //     made, never more than there was). (As an explicit drag it overshot: at a style hold
    //     of 2, h times the drag on a zig-zag was 1.5, which leaves an explicit step stable
    //     only for a bend far softer than the one it damped, and a lock lying beside her
    //     zig-zagged at a metre a second for good.)
    if (!(bendC > 0.0f)) {
        return;
    }
    const float bothShare = 0.5f * (1.0f - std::exp(-2.0f * bendC * h));
    const float oneShare = 1.0f - std::exp(-bendC * h);
    for (std::size_t n = 1; n < count; ++n) {
        if (guide.held[n] >= 0.999f) {
            continue;
        }
        const glm::vec3 seg = x[n] - x[n - 1];
        const float     segLen = glm::length(seg);
        if (segLen < 1.0e-9f) {
            continue;
        }
        const glm::vec3 now = seg / segLen;
        const bool      prevFree = guide.held[n - 1] < 0.999f;
        const glm::vec3 rel = v[n] - (prevFree ? v[n - 1] : glm::vec3(0.0f));
        const glm::vec3 across = rel - now * glm::dot(rel, now);
        if (prevFree) {
            v[n] -= across * bothShare;
            v[n - 1] += across * bothShare;
        } else {
            v[n] -= across * oneShare;
        }
    }
}

void Sim::Substep::predict() {
    // 2e. ... and the free nodes' places predicted.
    for (std::size_t n = 0; n < count; ++n) {
        if (guide.held[n] < 0.999f) {
            p[n] = x[n] + h * v[n];
        }
    }
}

glm::vec3 Sim::Substep::place(std::size_t n) const {
    const float     len = restLen[n - 1];
    const glm::vec3 d = p[n] - p[n - 1];
    const float     l = glm::length(d);
    glm::vec3       dir = l > 1.0e-9f ? d / l : gravityDir;
    if (!kNoFoldLimit) {
        const glm::vec3 before = p[n - 1] - (n >= 2 ? p[n - 2] : rootBefore);
        const float     beforeLen = glm::length(before);
        if (beforeLen > 1.0e-9f) {
            const glm::vec3 was = before / beforeLen;
            const float     most = std::min(kMostBend, (isRope() ? kRopeBendUsed : kMostBendPerMetre) * len);
            const float     limit = std::min(kFoldMost, styleTurn[n - 1] + most);
            const float     c = glm::dot(was, dir);
            if (c < std::cos(limit)) {
                glm::vec3   across = dir - was * c;
                const float acrossLen = glm::length(across);
                if (acrossLen > 1.0e-6f) {
                    across /= acrossLen;
                } else {
                    // (Folded right back: any way across will do; one square to the floor's up.)
                    across = glm::cross(was, gravityDir);
                    const float l2 = glm::length(across);
                    across = l2 > 1.0e-6f ? across / l2 : glm::vec3(1.0f, 0.0f, 0.0f);
                }
                dir = was * std::cos(limit) + across * std::sin(limit);
            }
        }
    }
    return p[n - 1] + dir * len;
}

void Sim::Substep::follow() {
    // 3. Follow the leader from the root (each node back at its segment's length from the one
    //    before it), then out of the body — and off the floor by its cards' reach below it as
    //    the lock lies (the reach this tick: Sim::floorLine).
    //    THE CONTACT ROUNDS (a lever: kContactRounds is 1 by default — a node is collided ONCE
    //    and its segment left as the push left it; the hair check's scenarios come to rest so,
    //    with stage 4 keeping a push out of the velocities). Asked for, a node the collision
    //    moves (or friction holds) is put back at its
    //    segment's length from the node before it — round that node, not back along the segment
    //    — and collided again, kContactRounds times at most. (Left where the push left it, its
    //    segment stood stretched; the next substep's follow-the-leader snapped it back into the
    //    skin, the collision pushed it out again, and the snap went into the velocities: a lock
    //    against the head, or held by the floor's friction, went round at a third of a metre a
    //    second for good.)
    const float pinchCos = std::cos(kPinchTurn);
    for (std::size_t n = 0; n < count; ++n) {
        corr[n] = glm::vec3(0.0f);
        pushed[n] = glm::vec3(0.0f);
        carried[n] = glm::vec3(0.0f);
        normal[n] = glm::vec3(0.0f);
        friction[n] = glm::vec3(0.0f);
        squeezed[n] = 0;
        if (n == 0 || guide.held[n] >= 0.999f) {
            continue;
        }
        const glm::vec3 placed = place(n);
        corr[n] = placed - p[n];
        glm::vec3 q = placed;
        if (collide) {
            const float len = restLen[n - 1];
            const float reachN = n < reach.size() ? reach[n] : 0.0f;
            for (int round = 0; round < kContactRounds; ++round) {
                const glm::vec3 from = q;
                glm::vec3       moved(0.0f);
                const int by = collide(q, marginHead(n), marginBody(n), reachN, phasePrev, phase, moved);
                if (by == 0) {
                    if (round == 0) {
                        skinPush[n] = glm::vec3(0.0f); // (clear of the skin: what pushed it last is forgotten)
                    }
                    break;
                }
                if ((by & kPushedByFloor) != 0) {
                    squeezed[n] = 1;
                }
                const glm::vec3 push = q - from;
                const float     pushLen = glm::length(push);
                if (round == 0) {
                    carried[n] = moved;
                    if (pushLen > 1.0e-7f) {
                        normal[n] = push / pushLen;
                        if (by == kPushedBySkin) {
                            // (THE PINCH: the skin alone pushed it, back on the substep before's push.)
                            if (!kNoPinch && glm::dot(normal[n], skinPush[n]) < pinchCos) {
                                squeezed[n] = 1;
                            }
                            skinPush[n] = normal[n];
                        }
                        if (!kNoCoulomb) {
                            // Coulomb: the node's slip along the surface over the substep (its
                            // motion less the surface's) held to nothing while it is under
                            // kStaticFriction of the push, else cut by kSlidingFriction of it.
                            const glm::vec3 slip = placed - x[n] - carried[n];
                            const glm::vec3 slipAcross = slip - normal[n] * glm::dot(slip, normal[n]);
                            const float     slipLen = glm::length(slipAcross);
                            // (A ROPE slides where loose hair clings: kRopeStaticFriction's note.)
                            if (slipLen <= (isRope() ? kRopeStaticUsed : kStaticFrictionUsed) * pushLen) {
                                friction[n] = -slipAcross;
                            } else {
                                friction[n] = -slipAcross * ((isRope() ? kRopeSlidingUsed : kSlidingFrictionUsed) * pushLen / slipLen);
                            }
                            q += friction[n];
                        }
                    }
                }
                if (round + 1 >= kContactRounds) {
                    break;
                }
                const glm::vec3 d = q - p[n - 1];
                const float     l = glm::length(d);
                if (l < 1.0e-9f || std::abs(l - len) < 1.0e-6f) {
                    break; // (clear, and at its length: done)
                }
                q = p[n - 1] + d * (len / l);
            }
        }
        pushed[n] = q - placed;
        p[n] = q;
    }
}

void Sim::Substep::sweepAgain() {
    // 3b. (A lever: kSweeps is 1 by default and this stage then does nothing.) Asked for: again
    //     from the root, as the collision left the nodes: a node the body pushed
    //     aside stood off its segment's length, and put back at it by the next substep's sweep
    //     it was pushed again — where the head's margin and the floor meet (she lies on her
    //     back), a node went between the two at every substep for good. Swept again in the
    //     same substep, the chain ends it at its length AND clear of the body.
    for (int sweep = 1; sweep < kSweeps; ++sweep) {
        for (std::size_t n = 1; n < count; ++n) {
            if (guide.held[n] >= 0.999f) {
                continue;
            }
            const glm::vec3 placed = place(n);
            corr[n] += placed - p[n];
            glm::vec3 q = placed;
            if (collide) {
                glm::vec3 moved(0.0f);
                const glm::vec3 from = q;
                const int       by = collide(q, marginHead(n), marginBody(n), n < reach.size() ? reach[n] : 0.0f, phasePrev, phase, moved);
                if (by != 0 && glm::dot(normal[n], normal[n]) == 0.0f) {
                    carried[n] = moved;
                    const float pushLen = glm::length(q - from);
                    if (pushLen > 1.0e-7f) {
                        normal[n] = (q - from) / pushLen;
                    }
                }
                if ((by & kPushedByFloor) != 0) {
                    squeezed[n] = 1;
                }
            }
            pushed[n] += q - placed;
            p[n] = q;
        }
    }
}

void Sim::Substep::squashMargins() {
    // 3c. THE SQUASH (kSquashTake's note), as the floor held the nodes this substep or the skin
    //     pinched them (kPinchTurn's).
    for (std::size_t n = 0; n < count && n < squash.size(); ++n) {
        if (squeezed[n] != 0) {
            squash[n] += (1.0f - squash[n]) * kSquashTake;
        } else {
            squash[n] = std::max(0.0f, squash[n] - h / kSquashRelease);
        }
    }
}

void Sim::Substep::velocities() {
    // 4. Velocities from where the nodes went, less the follow-the-leader correction's share
    //    (Mueller et al.'s). A node the COLLISION pushed keeps no velocity into the body and
    //    slides on it with friction: a push is the body moving the hair aside, not a throw. (The
    //    next node's correction, which followed this one's push, handed the push back to it as a
    //    velocity INTO the body — 3 m/s for a centimetre — and the next substep pushed it out
    //    again: a fast head drag shook the locks into folds.) What FRICTION took of its slip
    //    stays taken: friction that holds a node still holds its speed too. (Left in the
    //    velocity, the slip friction cancelled a substep at a time came back as speed at the
    //    next, grew until the node broke away, and stuck again — a lock lying on the skin crept
    //    off it in jerks; under the air's damping one never came to rest.)
    for (std::size_t n = 0; n < count; ++n) {
        glm::vec3 rawV(0.0f), ftlV(0.0f); // (the watch's: the velocity from where it went, and the correction's share)
        if (guide.held[n] >= 0.999f) {
            v[n] = glm::vec3(0.0f);
        } else {
            v[n] = (p[n] - x[n]) / h;
            rawV = v[n];
            if (n + 1 < count) {
                ftlV = -kFtlDamping * corr[n + 1] / h;
                v[n] += ftlV;
            }
            if (glm::dot(normal[n], normal[n]) > 0.5f && !kPushKeepsVelocity) {
                // (The velocity the node had BEFORE the push: a push that takes a node out of
                // a margin it STARTED inside — the floor's line moves with the cards' reach as
                // the lock turns, the head's margin and the floor meet under the head — is no
                // speed the node gains. Turned into velocity, every such push threw the node
                // off the floor or the skin, it fell back in, and was thrown again: lying down,
                // three quarters of the hair went round at metres a second for good.)
                // (Against the surface's own motion: a lock lying on a shoulder goes with it.)
                // (The surface's own normal where it first pushed the node: what the contact
                // rounds moved it by besides runs along the surface, round the node before.)
                const glm::vec3 out = normal[n];
                const glm::vec3 surface = carried[n] / h;
                // (The velocity before the push less what friction took of the slip: pushed is
                // the push out of the body and friction's hold together.)
                const glm::vec3 kept = kFrictionLeavesSpeed ? pushed[n] : pushed[n] - friction[n];
                const glm::vec3 before = (kPushVelocityKept ? v[n] : v[n] - kept / h) - surface;
                const float     into = glm::dot(before, out);
                const glm::vec3 along = before - into * out;
                v[n] = surface + std::max(into, 0.0f) * out + along * slide;
            }
        }
        touched[n] = glm::dot(normal[n], normal[n]) > 0.5f ? 1 : 0; // (the next substep's damping: 2c)
        const float went = glm::dot(p[n] - x[n], p[n] - x[n]);
        if (went > sim.m_travel) {
            sim.m_travel = went;
            sim.m_travelGuide = static_cast<int>(g);
            sim.m_travelNode = static_cast<int>(n);
        }
        if (static_cast<int>(g) == kWatchGuide && g_watchCount < 60000 && guide.held[n] < 0.999f) {
            watch(n, rawV, ftlV);
        }
        x[n] = p[n];
    }
}

void Sim::Substep::watch(std::size_t n, const glm::vec3& rawV, const glm::vec3& ftlV) const {
    ++g_watchCount;
    std::fprintf(stderr, "[hair-watch] node %zu at (%.1f %.1f %.1f) mm: moved (%.2f %.2f %.2f) mm, pushed (%.2f %.2f %.2f), corr (%.2f %.2f %.2f), v %.3f m/s\n", n,
                 static_cast<double>(p[n].x * 1000.0f), static_cast<double>(p[n].y * 1000.0f), static_cast<double>(p[n].z * 1000.0f),
                 static_cast<double>((p[n].x - x[n].x) * 1000.0f), static_cast<double>((p[n].y - x[n].y) * 1000.0f),
                 static_cast<double>((p[n].z - x[n].z) * 1000.0f), static_cast<double>(pushed[n].x * 1000.0f),
                 static_cast<double>(pushed[n].y * 1000.0f), static_cast<double>(pushed[n].z * 1000.0f),
                 static_cast<double>(corr[n].x * 1000.0f), static_cast<double>(corr[n].y * 1000.0f),
                 static_cast<double>(corr[n].z * 1000.0f), static_cast<double>(glm::length(v[n])));
    const glm::vec3 styledOff = (hung ? styled[n] : apply(head, guide.rest[n])) - x[n];
    std::fprintf(stderr, "[hair-watch]   a (%.2f %.2f %.2f) m/s2, v from the move (%.3f %.3f %.3f), less the next's correction (%.3f %.3f %.3f), v (%.3f %.3f %.3f), normal (%.2f %.2f %.2f), styled place off by (%.1f %.1f %.1f) mm, k %.0f\n",
                 static_cast<double>(a[n].x), static_cast<double>(a[n].y), static_cast<double>(a[n].z), static_cast<double>(rawV.x),
                 static_cast<double>(rawV.y), static_cast<double>(rawV.z), static_cast<double>(ftlV.x), static_cast<double>(ftlV.y),
                 static_cast<double>(ftlV.z), static_cast<double>(v[n].x), static_cast<double>(v[n].y), static_cast<double>(v[n].z),
                 static_cast<double>(normal[n].x), static_cast<double>(normal[n].y), static_cast<double>(normal[n].z),
                 static_cast<double>(styledOff.x * 1000.0f), static_cast<double>(styledOff.y * 1000.0f), static_cast<double>(styledOff.z * 1000.0f),
                 static_cast<double>(styleK[n]));
}

} // namespace pose::hair
