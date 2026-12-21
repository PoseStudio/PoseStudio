// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file hairsim.h
 * @brief THE HAIR, WHAT MOVES (hair.h has the map and the model in words): the free guide chains
 *        as they move — the Sim — and what its caller hands it each tick: the settings (the Soft
 *        Body Physics tab's Hair group, the floor) and the COLLISION, which is the caller's (the
 *        Armature keeps the hair out of the figure's own skin and the floor: armaturehair.cpp).
 *        Qt-free (std + GLM).
 *
 * The Sim's member functions are defined in three files, as the class's private section groups
 * them: hairsim.cpp (its life: setup, stiffness, a tick, rest), hairsubstep.cpp (one substep, in
 * its stages), hairframes.cpp (the chain's frames, the cards' reach, the joints).
 */

#ifndef HAIRSIM_H
#define HAIRSIM_H

#include "hairbuild.h" // Guide

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <cstddef>
#include <functional>
#include <vector>

namespace pose::hair {

/// The simulation's settings (the Soft Body Physics tab's Hair group).
struct Settings {
    float hold = 1.0f;    ///< The style hold, a share (0..2: 0 limp, 1 the default).
    /// THE WEIGHT, a share (0..2): how hard gravity pulls the hair. At 1 the hair stands as
    /// styled on a figure standing as imported (the style hold's lift answers gravity exactly);
    /// lighter, it keeps more of its style in a pose that turns it (0: weightless, the styled shape
    /// in every pose) and the head's motion CARRIES the free hair by what the weight lacks of 1 (as
    /// the sway below 1 does: the larger of the two), so weightless hair goes with the head as if
    /// part of it; heavier, it droops below its style even standing (the lift answers only the
    /// weight it was styled for). (Not carried, as first built: a figure dropped 45 cm at weight 0
    /// left her weightless hair up to 50 mm behind as she fell, and a lock her falling head swept
    /// into stayed jammed against her skin, pushed out at every substep.)
    /// And THE HANG goes with the weight: at 1 and more the free hair's styled shape re-hangs
    /// under the world's down whatever way the head is tilted (kHangLength's note); lighter, it
    /// keeps that much more of the head's tilt (0: the styled shape rides the head whole).
    float weight = 1.0f;
    /// THE SWAY, a share (0..2): how freely the hair swings when the head moves. At 1 the
    /// calibrated swing; less, the free hair is CARRIED by that share of the head's motion as it
    /// moves (0: it goes with the head as if part of it, and only gravity moves it after — into its
    /// new hang if the head turned it), so the head's motion leaves the less swing behind; more,
    /// the dampings are divided by it (2: half the damping, longer swings). (The air's damping is
    /// taken AGAINST the head's motion, airDamping's note — a node in free air's alone: a damping
    /// toward the head's motion of every node, the first cut of the sway, pumped a lock lying over
    /// a shoulder into a slide that never stopped, follow-the-leader's velocity correction coming
    /// after the damping.)
    float sway = 1.0f;
    /// THE DAMPING (per second) of a node the body or the floor holds — the collision pushed it at
    /// the substep before — and the DRAG on a node in free air (on its speed as it is, beside
    /// airDamping's on its speed against the head's motion). Friction holds a held node
    /// (kStaticFriction's note), and the damping is light: damped heavily there, follow-the-leader's
    /// velocity correction (which comes after the damping) is what is left of the node's speed, and
    /// a long lock draped over a shoulder or over the edge of the floor slid off it like a rope over
    /// a pulley, for four to seven seconds.
    float damping = 3.0f;
    /// ... and of a node in FREE AIR, on its speed AGAINST THE HEAD'S MOTION (the speed riding the
    /// head over the substep would give it: what the head takes along is not the air's to slow).
    /// Hair is light for the air it moves through: what the head flings swings out a little, comes
    /// back into its new hang slowly and barely passes it, and what the head carries goes with it
    /// at its pace. At 20 the hair's swing (two to two and a half a second) is damped to some seven
    /// tenths of critical: after a quick turn of the head the tips stand 20 mm from where they come
    /// to rest as it stops, and swing back past it 1 mm, once. (Damped as a held node is, as first
    /// built, the hair swung back past its rest five times, by up to 54 mm, its tips still at 1.1
    /// metres a second once the head had stopped: the bounce of a heavy rope, not of hair.
    /// Damped at 20 on its speed as it is, the second cut, POSESTUDIO_HAIR_AIR_ABSOLUTE, hair fell
    /// through the air at half a metre a second: the tips trailed that turn by 87 mm, a figure
    /// dropped 45 cm left her hair up to 163 mm behind, and a lock of a figure dropped onto her side
    /// thrashed for the soft tail's five seconds.) 30 since the air's drag was made to grow with
    /// speed (airDrag's note; 20 until then).
    float airDamping = 30.0f;
    /// ... WHICH GROWS WITH THE SPEED, as air's drag does — for the motion NOTHING DRIVES (per
    /// metre: that part of a node's speed against the head's motion is damped at airDamping +
    /// airDrag x its size, in metres a second). A node's speed against the head's motion is split
    /// in two: the part along the way its forces push it this substep (gravity, the style's spring
    /// and the bend: a lock falling into a new hang, hair pulled back toward its style) and the
    /// rest — what the head's motion flung it into and what carries it on PAST its rest once the
    /// head has stopped. The first is damped at airDamping alone; the rest the harder the faster it
    /// is. So a quick move of the head leaves light hair little behind, and when the head stops the
    /// hair does not coast on past its rest and come back, while what falls still falls at its own
    /// pace. Measured on a figure with short curly hair carried 25 cm sideways in ten ticks and
    /// stopped (the free hair's mean distance from riding the head rigidly): it trails 12 mm where
    /// it trailed 23 and passes its rest by 3.4 mm where it passed it by 13.5 — a swing back of six
    /// tenths of the trail, which is what read as bounce; after a quick drag of the head 8 and 1.7
    /// where 14 and 6.7. (Tried for the same end, each measured on that carry: the damping alone at
    /// 40, 18 and 6.4; the hair carried by half the head's motion, 13 and 6.7 — both shorten the
    /// trail and leave the swing back at a third to a half of it. And the growing drag on ALL of
    /// the speed, POSESTUDIO_HAIR_AIR_DRAG_ALL: 12 and 0.4 — and hair laid on her back takes 127
    /// ticks to come to rest where it takes 105 so and took 78: what falls, falls at a fifth of a
    /// metre a second, in slow motion. POSESTUDIO_HAIR_AIR_LINEAR is the air as it was: a damping
    /// of 20 at every speed.)
    float airDrag = 100.0f;
    /// The floor as a plane (model space): a point's height over it is dot(xyz, p) + w (xyz a unit
    /// normal pointing up) — and how far over it the caller's collision keeps a node besides its
    /// cards' reach. What LIES FLAT reads (Sim::steerFrames: a lock's cards roll flat on the floor).
    glm::vec4 floor{0.0f, 1.0f, 0.0f, 0.0f};
    float     floorMargin = 0.005f;
};

/// The angles a segment's cross-section is read at (Sim's Section: every 7.5 degrees).
constexpr int kSectionSteps = 48;

/// What the caller's collision does to one node: push @p p out of the body's skin to keep
/// @p marginHead from the head's and @p marginBody from the rest of the body's, and out of the
/// floor by @p floorReach more than its own margin (how far the node's cards reach below it as
/// they lie: Sim::cardReach), the body as it stands @p phase of the way through the tick (0 where
/// the last tick left it, 1 as the pose stands now: the substeps' place in the tick) — and say in
/// @p carried how far the surface that pushed it moved at its place since @p phasePrev (the
/// substep before: what friction holds the node to; the floor moves nothing). Returns what moved
/// the point: kPushedBySkin, kPushedByFloor, both, or nothing (0).
using Collide = std::function<int(glm::vec3& p, float marginHead, float marginBody, float floorReach, float phasePrev, float phase,
                                  glm::vec3& carried)>;
constexpr int kPushedBySkin = 1;
constexpr int kPushedByFloor = 2;

/// How far the figure's skin is from @p p (m, model space; below nothing inside it), read no
/// further than @p most — the caller's, like the collision.
using Nearest = std::function<float(const glm::vec3& p, float most)>;

/// HER SKIN, TWO WAYS, by one reading: as the pose has her @p now, and as she was MODELLED — the
/// figure standing as imported, which is what the hair was styled on. What HAIR FALLS STRAIGHT
/// DOWN compares (hairsim_detail.h's kLeanKeptWithin). Not given, every lean is kept as modelled.
struct Skin {
    Nearest now;
    Nearest modelled;
    explicit operator bool() const { return static_cast<bool>(now) && static_cast<bool>(modelled); }
};

/**
 * @class Sim
 * @brief The free chains as they move (hair.h's WHAT MOVES).
 */
class Sim {
public:
    /// Takes the guides (copied) and the margins each node keeps from the head's skin and the
    /// body's (per guide, per node), and puts every node at rest rigidly with an unposed head.
    void setup(const std::vector<Guide>& guides, int jointCount, std::vector<std::vector<float>> marginHead,
               std::vector<std::vector<float>> marginBody);

    bool empty() const { return m_jointCount == 0; }
    int  jointCount() const { return m_jointCount; }
    /// Whether hair joint @p joint (0-based) rides the head rigidly: its segment lies on the part
    /// of its guide held to the head at both ends.
    bool jointRigid(int joint) const {
        return joint >= 0 && static_cast<std::size_t>(joint) < m_jointRigid.size() && m_jointRigid[static_cast<std::size_t>(joint)] != 0;
    }

    /// One tick of @p dt seconds with the head's skin transform @p head (model space) and the
    /// world's down @p gravityDir (model space, unit). True while anything still moves.
    /// @p skin: her skin's distance in the pose as it stands and as modelled (none: every lean kept).
    bool step(const glm::mat4& head, const glm::vec3& gravityDir, float dt, const Collide& collide, const Settings& settings,
              const Skin& skin = Skin());
    /// Puts the chains at rest under the head @p head: rigid with it, then steps until every free
    /// lock sleeps where it lies (kSettleMostTicks at most) — where the hair comes to rest by
    /// itself. For a pose that jumped (a pose file, undo, a reset). Returns how many ticks it took.
    int settle(const glm::mat4& head, const glm::vec3& gravityDir, const Collide& collide, const Settings& settings,
               const Skin& skin = Skin());
    /// Every node rigid with the head @p head, nothing moving (the hair switched off).
    void rigid(const glm::mat4& head);
    /// The chains stop where they are: every velocity nothing (a tick sequence that ends at rest).
    void stop();
    /// Carries the whole hair rigidly from where the head stood at the last step to @p headNow
    /// (velocities turned with it): the hair as it was DRAWN since — riding the head — becomes
    /// where the next step starts from (the Armature's noteHairDrawn).
    void transport(const glm::mat4& headNow);
    /// The head as the last step (or transport, settle, rigid) left it.
    const glm::mat4& headPrev() const { return m_headPrev; }
    /// What each node keeps from the head's skin and from the body's (m; per guide, per node), as
    /// setup took them: negative where the node stands inside the skin as modelled.
    const std::vector<std::vector<float>>& marginHead() const { return m_marginHead; }
    const std::vector<std::vector<float>>& marginBody() const { return m_marginBody; }
    /// Wakes every guide that has gone to sleep (SLEEP, hairsim_detail.h): what the hair lies on
    /// moved. (The head's own motion, gravity's, a transport and a change of the style hold wake it
    /// by themselves.)
    void wake();
    /// How many free guides sleep now.
    int asleep() const;
    /// Whether every free guide sleeps: the hair lies at rest where it is (true with none free).
    bool allAsleep() const;
    bool moving() const { return m_moving; }
    /// The most any node travelled over the whole last step, as a speed (m/s), and which (what
    /// moving() reads: a node flicking between two places on alternate substeps goes nowhere).
    float tickTravel(int& guide, int& node) const {
        guide = m_tickGuide;
        node = m_tickNode;
        return m_tickTravel;
    }
    /// The most any node travelled in one substep of the last step, as a speed (m/s), and which.
    float fastestTravel(int& guide, int& node) const {
        guide = m_travelGuide;
        node = m_travelNode;
        return m_travelSubstep > 0.0f ? std::sqrt(m_travel) / m_travelSubstep : 0.0f;
    }

    /// The hair joints' skin transforms as of the last step, relative to the head then (so that
    /// between steps the hair rides the head): one per joint.
    const std::vector<glm::mat4>& headRelative() const { return m_headRelative; }
    /// The nodes as they stand (model space), per guide: for the scripts' metrics and traces.
    const std::vector<std::vector<glm::vec3>>& nodes() const { return m_x; }
    /// THE FLOAT: how far the free hair stands from HANGING where nothing holds it — over the
    /// segments well past the held part (kFloatPast) that neither the body nor the floor pushed
    /// at the last substep, the angle between the segment as it stands and the direction it was
    /// modelled in against the world's down @p gravityDir, turned with the heading of @p head
    /// alone — and to plumb by what of its lean the node no longer keeps (kLeanKeptWithin's note)
    /// — degrees: @p mean and @p most over @p count segments. Hair that has fallen into its hang
    /// reads a few degrees; hair that keeps a tilted head's tilt reads the tilt.
    void floating(const glm::mat4& head, const glm::vec3& gravityDir, float& mean, float& most, int& count) const;
    /// THE LEAN: how far the free hair that nothing holds stands from PLUMB — per lock, the way
    /// its segments well past the held part (kFloatPast) that neither the body nor the floor
    /// pushed run on the whole (at least kLeanLeast of them), against the world's down
    /// @p gravityDir: degrees, @p mean and @p most over @p count locks. Hair hanging free reads a
    /// few degrees (its waves); hair held at the angle it was modelled at over a body that is no
    /// longer under it reads that angle (kLeanKeptWithin's note).
    void leaning(const glm::vec3& gravityDir, float& mean, float& most, int& count) const;
    /// How much of its modelled lean each node keeps (1 whole .. 0 turned to plumb), per guide,
    /// per node, as of the last step: the traces'.
    const std::vector<std::vector<float>>& leanKept() const { return m_kept; }
    /// How far the free nodes stand from their STYLED PLACES RE-HUNG (THE HANG: hairsubstep.cpp's
    /// 1a) for @p head as it stands, at the Weight @p weight (m: @p mean and @p most over @p count
    /// nodes): what the hair still has to travel to be in its hang, or what the body keeps it
    /// from. (The scripts' `hairoff`: the hair's lag behind a quick move is read off it — from
    /// its place riding the head, `hairswing`, hung hair stands far at rest.)
    void fromHang(const glm::mat4& head, const glm::vec3& gravityDir, float weight, float& mean, float& most, int& count) const;
    /// ... and their velocities (m/s).
    const std::vector<std::vector<glm::vec3>>& velocities() const { return m_v; }
    const std::vector<Guide>& guides() const { return m_guides; }

private:
    /// THE HANG: guide @p g's styled places re-hung for the head @p headM (its rotation @p hq, its
    /// heading alone @p heading) under the world's down @p gravityDir by @p hangShare of each
    /// node's share, and the frame each stands in (the head's turned over to the hung one, and
    /// its trend to plumb by what of its lean the node no longer keeps): the step's, and the
    /// measures'. @p lean says how much lean: as each node keeps it (m_kept), every lean kept (the
    /// shape as modelled re-hung), or none (every falling trend plumb) — the two places support()
    /// asks for her skin at.
    enum class Lean { AsKept, Whole, None };
    void hungPlaces(std::size_t g, const glm::mat4& headM, const glm::quat& hq, const glm::quat& heading, const glm::vec3& gravityDir,
                    float hangShare, Lean lean, glm::vec3* placed, glm::quat* frame) const;
    /// The frame @p q of guide @p g's node @p n with its TREND turned toward the world's down
    /// @p gravityDir by @p share of the angle between them (kTrendLength's note).
    glm::quat plumbed(std::size_t g, std::size_t n, const glm::quat& q, const glm::vec3& gravityDir, float share) const;
    /// HAIR FALLS STRAIGHT DOWN (kLeanKeptWithin's note): how much of its modelled lean each free
    /// node of the awake guides keeps this tick (m_kept), from her skin's distance at the two
    /// places it may hang at for @p head — leaning as modelled, and plumb — against those
    /// distances as she was modelled (m_restNear, m_restNearPlumb).
    void support(const glm::mat4& head, const glm::vec3& gravityDir, const Settings& settings, const Skin& skin);
    /// A segment's CROSS-SECTION seen along it as modelled: how far its cards stand from the
    /// centreline in each direction square to it (the support function, at kSectionSteps angles
    /// from u toward v) — what the floor's roll reads (steerFrames).
    struct Section {
        glm::vec3 u{1.0f, 0.0f, 0.0f}, v{0.0f, 0.0f, 1.0f};
        float     h[kSectionSteps] = {};
        float     hMin = 0.0f, hMax = 0.0f;
    };
    /// One guide's substep: the substep's numbers, the guide's state, and the stages in the order
    /// they run (hairsubstep.cpp).
    struct Substep;

    // --- hairsim.cpp: the setup, the style hold, a tick's parts --------------------------------
    /// Guide @p guide's segment @p s's cross-section (Section), from its two nodes' spreads.
    static Section crossSection(const Guide& guide, std::size_t s);
    /// Each node's stiffness toward its styled place for the style hold of @p settings (only when
    /// it changed: it wakes the hair).
    void stiffness(const Settings& settings);
    /// The floor of @p settings as a unit plane (m_floor, m_floorMargin).
    void takeFloor(const Settings& settings);
    /// THE FLOOR'S LINE under each node of the awake guides this tick (m_reachUsed): its cards'
    /// reach as the lock lies when the tick begins, risen to at once as far as the node stands
    /// clear, then at kReachRise, and let down only past kReachBand.
    void floorLine(float dt, const glm::vec3& gravityDir);
    /// After a tick of @p dt: how far the nodes travelled over it (m_tickTravel, m_moving), and the
    /// guides that have lain quiet or still for long enough put to SLEEP.
    void measureTick(float dt);

    // --- hairframes.cpp: the chain's frames, the cards' reach, the joints ------------------------
    /// Guide @p g's segment frames as the hair is drawn, from the nodes @p x and the head's
    /// rotation @p headQ, into m_frames: each segment's rest direction turned to where it points
    /// now, carried from the head down the chain — and, near the floor, rolled about the segment
    /// so its cards LIE FLAT (kFlatBand's note). @p remember: the side each segment's cards came to
    /// lie on is kept for the next time (the drawn frames' pass; the reach's reads it).
    void steerFrames(std::size_t g, const glm::vec3* x, const glm::quat& headQ, const glm::vec3& gravityDir, bool steer, bool remember);
    /// Guide @p g's frames (steerFrames) from the nodes @p x and the head's rotation @p headQ; then,
    /// per node, how far below it its cards reach along the world's down @p gravityDir (its spread
    /// in the frames of the segments either side), into m_reach.
    void cardReach(std::size_t g, const glm::vec3* x, const glm::quat& headQ, const glm::vec3& gravityDir);
    /// The hair joints from the nodes as they stand and the head @p head; @p steer: near the floor
    /// the cards lie flat (off when the hair is put rigid with the head).
    void writeJoints(const glm::mat4& head, bool steer);

    // --- hairsubstep.cpp: one substep ------------------------------------------------------------
    /// One substep of length @p h with the head @p head as it stands @p phase of the way through
    /// the tick, and @p headBefore as it stood at the substep before (@p phasePrev) — what a node
    /// riding it would have moved by, the share @p carry of which THE SWAY below 1 carries the
    /// free nodes by (0, the default sway and weight and more, reads nothing of it). @p damping,
    /// @p airDamping (with @p airDrag, its growth per metre a second of that speed) and @p drag: a
    /// node's damping where the body or the floor holds it, a free node's against the head's
    /// motion, and a free node's on its speed as it is (Settings).
    /// @p weight scales gravity, and the lift that answers it (Settings::weight).
    /// (Substep's stages, guide by guide.)
    void substep(const glm::mat4& headBefore, const glm::mat4& head, const glm::vec3& gravityDir, float h, float damping,
                 float airDamping, float airDrag, float drag, float hold, float weight, float carry, float phasePrev, float phase,
                 const Collide& collide);

    // --- A. The guides, and what is fixed by them (setup) ----------------------------------------
    std::vector<Guide>                  m_guides;
    int                                 m_jointCount = 0;
    std::vector<std::vector<float>>     m_len;      ///< Per guide, per segment: its rest length.
    std::vector<std::vector<float>>     m_restTurn; ///< Per guide, per node: how far the chain turns there as modelled (rad; the root's from the head's straight continuation: 0).
    std::vector<std::vector<float>>     m_marginHead, m_marginBody; ///< Per guide, per node: what it keeps from the head's skin, the body's (m).
    std::vector<std::vector<Section>>   m_section;  ///< Per guide, per segment: its cards' cross-section.
    std::vector<char>                   m_jointRigid; ///< Per hair joint: its segment held to the head at both ends (jointRigid).

    // --- B. The style hold (stiffness), the weight and the sway --------------------------------------
    std::vector<std::vector<float>>     m_k;          ///< Per guide, per node: its stiffness toward the styled shape (1/s^2).
    std::vector<std::vector<float>>     m_hang;       ///< Per guide, per node: how far its styled direction has gone over from the head's to the hung one at this hold (0 on the held part .. 1: THE HANG, kHangLength).
    float                               m_kHold = -1.0f; ///< The hold the stiffnesses were made for.
    /// HAIR FALLS STRAIGHT DOWN (kLeanKeptWithin's note). Per guide, per node: the TREND of the
    /// segment into it as modelled (unit; kTrendLength), how far that trend counts as falling
    /// (0 a rising lock's .. 1: kFallsNone), her skin's distance AS MODELLED at its place and at
    /// the place it would hang at plumb (read on first need; the plumb one again when the hold or
    /// the hang's share changes, which move that place), and how much of its lean it keeps as of
    /// the last step (1 whole .. 0 its trend turned to plumb).
    std::vector<std::vector<glm::vec3>> m_trend;
    std::vector<std::vector<float>>     m_falls;
    std::vector<std::vector<float>>     m_restNear, m_restNearPlumb;
    float                               m_restNearHold = -1.0f, m_restNearShare = -1.0f;
    std::vector<std::vector<float>>     m_kept;
    float                               m_weightUsed = 1.0f; ///< The weight and the sway the last step ran at (a change wakes the hair).
    float                               m_swayUsed = 1.0f;

    // --- C. The chains as they move ----------------------------------------------------------------
    std::vector<std::vector<glm::vec3>> m_x;      ///< Per guide, per node: where it is (model space).
    std::vector<std::vector<glm::vec3>> m_xStart; ///< ... where it was when the step in hand began.
    std::vector<std::vector<glm::vec3>> m_v;      ///< ... and how fast it moves (m/s).
    std::vector<std::vector<glm::vec3>> m_corr;   ///< ... the last follow-the-leader correction (the velocity's share).
    glm::mat4                           m_headPrev{1.0f}; ///< The head at the last step's end.
    glm::vec3                           m_gravityPrev{0.0f, -1.0f, 0.0f}; ///< The world's down at the last step.
    /// The head and the world's down as they were when the hair last WOKE for them (kWakeMove's
    /// note): what a step measures the head's travel from.
    glm::mat4                           m_headWake{1.0f};
    glm::vec3                           m_gravityWake{0.0f, -1.0f, 0.0f};

    // --- D. Contact: the floor and its line, lying flat, the squash and the pinch -----------------
    glm::vec4                           m_floor{0.0f, 1.0f, 0.0f, 0.0f}; ///< The floor (Settings::floor) at the last step, as a unit plane.
    float                               m_floorMargin = 0.005f;
    /// Per guide, per node: the reach the floor keeps it up by, this tick — the cards' reach as the
    /// tick began, risen to at once and let down only past kReachBand (floorLine).
    std::vector<std::vector<float>>     m_reachUsed;
    /// Per guide, per segment: the side of its cross-section the floor last laid down (a step of
    /// the section's table), or -1 — kept so that a lock lying flat does not flip over.
    std::vector<std::vector<int>>       m_flatSide;
    /// Per guide, per node: how far its margins from the skin are given up to the floor (0 none, 1
    /// all) — taken up as the floor holds the node, or THE PINCH (the skin's push turned back on the
    /// one before: m_skinPush), let go of over kSquashRelease once neither does.
    std::vector<std::vector<float>>     m_squash;
    /// Per guide, per node: which way the skin alone last pushed it (a unit vector), or nothing.
    std::vector<std::vector<glm::vec3>> m_skinPush;
    /// Per guide, per node: whether the collision pushed it at the last substep — the body or the
    /// floor holds it: the next substep damps it as a held node, not as one in free air
    /// (Settings::airDamping).
    std::vector<std::vector<char>>      m_touched;

    // --- E. Rest: sleep, the still ball, how long nothing has woken the hair ---------------------
    /// Per guide: whether it SLEEPS (still where it lies until something it lies on moves), and
    /// for how many ticks in a row it has travelled less than the sleep's speed.
    std::vector<char>                   m_asleep;
    std::vector<int>                    m_quiet;
    /// ... and for how many ticks its every node has stayed within kStillBall of m_ball (0: not counting).
    std::vector<int>                    m_held;
    std::vector<std::vector<glm::vec3>> m_ball;
    /// How long nothing has woken the hair (s; kRestFrom's note in hairsim_detail.h).
    float                               m_still = 0.0f;

    // --- F. The joints (writeJoints) ---------------------------------------------------------------
    std::vector<glm::mat4>              m_headRelative; ///< Per hair joint.

    // --- G. The last step's report -------------------------------------------------------------------
    float m_travel = 0.0f;                     ///< The most any node went in one substep of the last step, squared (m^2).
    int   m_travelGuide = -1, m_travelNode = -1; ///< ... which node that was.
    float m_travelSubstep = 0.0f;              ///< ... and the substep's length (s).
    bool  m_moving = false;
    float m_tickTravel = 0.0f;                 ///< The most any node went over the last step (m/s).
    int   m_tickGuide = -1, m_tickNode = -1;   ///< ... which node that was.

    // --- H. Working buffers, one guide at a time (reused) ----------------------------------------
    std::vector<glm::vec3>              m_scratch;  ///< A guide's predicted places, a substep.
    std::vector<glm::vec3>              m_pushed;   ///< ... what the collision moved each node by.
    std::vector<glm::vec3>              m_carried;  ///< ... how far the surface that pushed it moved.
    std::vector<glm::vec3>              m_normal;   ///< ... the surface's outward normal where it first pushed it, else nothing.
    std::vector<char>                   m_squeezed; ///< ... whether the floor held it or the skin pinched it this substep.
    std::vector<glm::vec3>              m_friction; ///< ... what friction moved it by, along the surface (kept in its velocity).
    std::vector<glm::vec3>              m_accel;    ///< ... each node's acceleration.
    std::vector<glm::vec3>              m_styled;   ///< ... each node's styled place RE-HUNG for the head as it stands (THE HANG) ...
    std::vector<glm::vec3>              m_styledLifted; ///< ... that place with its lift: what the style's spring pulls toward ...
    std::vector<glm::vec3>              m_styledWas; ///< ... where the styled place stood a substep ago, and how its frame has turned since (the carry's and the free air's: Substep::styledMove) ...
    std::vector<glm::quat>              m_styledTurned, m_styledFrame;
    std::vector<float>                  m_styledTurn; ///< ... and how far the re-hung shape turns at each node (the bend's, the fold limit's).
    std::vector<glm::vec3>              m_supportPlaced; ///< ... support()'s: a guide's styled places with every lean kept (and with none: m_supportPlumb), their frames, and what each node keeps before it is smoothed along the lock.
    std::vector<glm::vec3>              m_supportPlumb;
    std::vector<glm::quat>              m_supportFrame;
    std::vector<float>                  m_supportRaw;
    std::vector<glm::quat>              m_frames;   ///< ... each segment's frame as drawn (steerFrames).
    std::vector<float>                  m_reach;    ///< ... how far each node's cards reach below it (cardReach).
};

} // namespace pose::hair

#endif // HAIRSIM_H
