// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file rigrolesinfer.cpp
 * @brief The rig standard's role INFERENCE (see rigroles.h): every bone's role found from the
 *        bind skeleton's structure (RigRoles::build and its Builder), and the roles a file states
 *        itself taken over that reading (applyGiven). The table's lookups and the report are
 *        rigroles.cpp; the name grammars, rigrolenames.cpp.
 *
 * THE RULES, in the order they run (each reads only what the ones before it settled):
 *  - the HIPS are the solve root; a bone is of the body if it descends from them;
 *  - the LEGS hang from the hips' children that have a foot below them — directly (a thigh each)
 *    or from one child carrying both (the PELVIS bone); down each leg's main chain (the child
 *    with the most mass below it) the twist helpers before the first real joint are THIGH TWISTS,
 *    that joint is the SHIN, the helpers after it SHIN TWISTS, and the first foot-class joint the
 *    FOOT; leaf helpers beside the chain are the segment's twists too;
 *  - under the FOOT: the first bone with two children or more is the BALL the toes fan from
 *    (with no fan: the ankle's main child); the chain from the ankle to it is METATARSAL; each
 *    of the ball's children starts a TOE (its digit by its name's token where it has one, else
 *    by its place across the foot — the big toe nearest the midline); a leaf under the ankle
 *    behind it is the HEEL, any other bone there a metatarsal;
 *  - the SPINE is the chain of the largest foot-free subtrees up from the hips, ending at the
 *    first link with side children of real size on both sides (the collars): the chest top;
 *  - at the top each side's heaviest child is the COLLAR; every other side child of a spine
 *    link is a PECTORAL (a skinless leaf a HELPER); down each arm's main chain: UPPER ARM, its
 *    twists, FOREARM, its twists, HAND — the twist helpers as on the legs;
 *  - under the HAND: a skinless leaf is a helper (a prop anchor); a bone that carries two
 *    chains or more is a CARPAL; a chain's LAST THREE bones are a FINGER (its joints, from the
 *    hand out) and the bones of the chain above them carpals — one for a chain of four, two
 *    for a chain of five; a chain that ENDS IN A BRANCHING BONE is the palm down to where the
 *    fingers fan from, carpals all of it; a finger's digit is its name's token where every finger of the hand
 *    has one (thumb, index, mid, ring, pinky), else its place across the hand (the thumb the
 *    digit that starts nearest the wrist, the rest foremost first);
 *  - from the top's child NEAREST THE MIDLINE (of two that are level, the one with the bigger
 *    subtree; NONE where that child stands off the plane with a twin as far out on the other
 *    side — a chest top that carries only the collars has no neck, and its arms stay arms):
 *    NECK links while a bone has one child, the first with two or more — or one named
 *    the head — the HEAD (a chain that ends in a leaf ends in the head); under the head
 *    the EYES (a direct child named so, by side) and the JAW (the lower one), the rest FACE;
 *  - what is left of the body is a HELPER if it is a skinless leaf, else OTHER, and listed.
 *
 * Verified by construction against the eight reference generations: the roles agree with the
 * bone names those rigs use, and the engine's results are bit-identical to what the name-based
 * lookups gave before the roles (the round that introduced them, 2026-11-02).
 */

#include "rigroles.h"

#include "bodymesh.h"
#include "namerules.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <vector>

namespace pose {

namespace {

/// A centre bone stands within this of the sagittal plane at bind (figure-scaled): the hips,
/// the spine, the neck and the head do to a tenth of a millimetre; a collar stands 3cm out.
constexpr float kSideOffPlane = 0.01f;
/// A leaf under the ankle this far BEHIND it (figure-scaled) is a heel bone; ahead, a mid-foot one.
constexpr float kHeelBehind = 0.02f;
/// A leftover bone with no real child and under this share of the body's skin is a helper, not a
/// joint the standard lacks a role for (a corrective bone beside a knee carries a few vertices).
constexpr double kHelperSkinShare = 0.002;
/// A finger is this many joints: the LAST so many bones of a chain under the hand are the
/// finger, and the bones of the chain above them carpals (a chain of four carries a carpal or a
/// metacarpal above its finger; a thumb's first joint IS its metacarpal, on every rig seen, and
/// the rigs that author a carpal for it name it so).
constexpr std::size_t kFingerJoints = 3;
/// A finger base this share of the way to the next-nearest base's distance from the wrist, or
/// nearer, is the THUMB (its chain begins at the carpus; a finger's at the knuckle, a palm's
/// length out: 0.27 of the index's on the reference generation, 0.44 on a biped rig).
constexpr float kThumbNearShare = 0.8f;

} // namespace

/**
 * @brief The inference's working state and its steps, one per rule of the file comment, run in
 *        that order by run(). A nested type of RigRoles (declared private in the header), so it
 *        writes the table directly; defined here alone. Every step reads only what the steps
 *        before it settled, and what one step hands the next (the spine, the chest top, the
 *        neck, the collars) is a member. Written as one 675-line function until the IK
 *        refactoring round of 2026-11-03; the steps are its blocks verbatim.
 */
struct RigRoles::Builder {
    RigRoles&                            out;   ///< The table being built (m_tags, m_names, m_missing, the chain lengths).
    const Input&                         in;
    const std::vector<int>&              par;   ///< in.parents
    const std::vector<std::vector<int>>& ch;    ///< in.children
    const std::vector<glm::vec3>&        pos;   ///< in.bindPos
    const int                            n;     ///< The bone count.
    const int                            root;  ///< The hips.
    const float                          scale; ///< The figure's size scale (1 when the input gives none).
    float                                rootX = 0.0f; ///< The hips' bind x: the sagittal plane.

    // Derived once, in prepare().
    std::vector<char> underRoot; ///< Per bone: descends from the root (the root itself included).
    std::vector<int>  size;      ///< Per bone: its subtree's bone count (the spine rule reads them).
    std::vector<char> hasFoot;   ///< Per bone: a foot-class joint below it, or is one.
    std::vector<int>  skin;      ///< Per bone: the body mesh sample's points it dominates.
    bool              haveMesh = false;

    // What one step hands the next.
    std::vector<int> spine;                ///< The spine links, hips upward (spineChain()).
    int              top = -1;             ///< The chest top: the last spine link, or the root with no spine.
    int              neck = -1;            ///< The neck's first link (chestTop()), -1 if none.
    int              collar[2] = {-1, -1}; ///< The collars, left then right (chestTop()).

    Builder(RigRoles& table, const Input& input)
        : out(table),
          in(input),
          par(*input.parents),
          ch(*input.children),
          pos(*input.bindPos),
          n(static_cast<int>(input.parents->size())),
          root(input.root),
          scale(input.sizeScale > 0.0f ? input.sizeScale : 1.0f) {}

    /// Every rule in order (see the file comment).
    void run() {
        prepare();
        set(root, RigRole::Hips, RigSide::Centre);
        legs();
        spineChain();
        chestTop();
        neckAndHead();
        leftovers();
        required();
    }

    // ---- The readers every step shares.
    static std::size_t idx(int b) { return static_cast<std::size_t>(b); }
    bool  isBody(int b) const { return b >= 0 && b < n && (in.bodyNode == nullptr || (*in.bodyNode)[idx(b)] != 0); }
    bool  isHelper(int b) const { return in.helper != nullptr && b >= 0 && b < n && (*in.helper)[idx(b)] != 0; }
    bool  isFoot(int b) const { return in.footClass != nullptr && b >= 0 && b < n && (*in.footClass)[idx(b)] != 0; }
    float mass(int b) const { return in.subtreeMass != nullptr && b >= 0 && b < n ? (*in.subtreeMass)[idx(b)] : 1.0f; }
    RigRole            roleOf(int b) const { return out.m_tags[idx(b)].role; }
    const std::string& name(int b) const { return out.m_names[idx(b)]; }
    void               set(int b, RigRole role, RigSide side, int index = 0, int joint = 0) {
        RigRoleTag& t = out.m_tags[idx(b)];
        t.role = role;
        t.side = side;
        t.index = static_cast<unsigned char>(std::max(0, std::min(255, index)));
        t.joint = static_cast<unsigned char>(std::max(0, std::min(255, joint)));
    }
    /// A leaf no skin follows (with no mesh sample: the one such bone seen, by its name).
    bool skinlessLeaf(int b) const {
        if (!ch[idx(b)].empty()) {
            return false;
        }
        if (haveMesh) {
            return skin[idx(b)] == 0;
        }
        return namerules::hasToken(namerules::lettersLower(name(b)), "anchor");
    }
    /// The bone's side by its bind x against the hips' (Centre within kSideOffPlane).
    RigSide sideByX(int b) const {
        const float dx = pos[idx(b)].x - rootX;
        if (std::abs(dx) < kSideOffPlane * scale) {
            return RigSide::Centre;
        }
        return dx > 0.0f ? RigSide::Left : RigSide::Right;
    }
    /// How many of the bone's children are of the body and no skinless leaf.
    int realKidCount(int b) const {
        int kids = 0;
        for (const int g : ch[idx(b)]) {
            kids += isBody(g) && !skinlessLeaf(g) ? 1 : 0;
        }
        return kids;
    }
    /// The child with the most mass below it (ties: the bigger subtree, then the lower index) —
    /// a twist helper never, while a real child exists (a helper chain hanging off a thigh can
    /// carry as much name-table mass as the shin, and it is not the leg).
    bool heavier(int c, int best) const {
        return best < 0 || mass(c) > mass(best) + 1.0e-9f || (std::abs(mass(c) - mass(best)) <= 1.0e-9f && size[idx(c)] > size[idx(best)]);
    }
    int mainChild(int b) const {
        int  best = -1;
        bool bestHelper = true;
        for (const int c : ch[idx(b)]) {
            if (!isBody(c)) {
                continue;
            }
            const bool helper = isHelper(c);
            if ((bestHelper && !helper) || (helper == bestHelper && heavier(c, best))) {
                best = c;
                bestHelper = helper;
            }
        }
        return best;
    }
    /// A segment's twist helpers: every helper hanging off it, and the helpers hanging off those.
    void tagHelperChains(int segment, RigRole twistRole, RigSide side, int& count) {
        std::vector<int> queue; // (child order: the first helper listed is twist 1)
        for (const int h : ch[idx(segment)]) {
            if (isBody(h) && roleOf(h) == RigRole::None && isHelper(h)) {
                queue.push_back(h);
            }
        }
        for (std::size_t q = 0; q < queue.size(); ++q) {
            const int h = queue[q];
            set(h, twistRole, side, ++count);
            for (const int g : ch[idx(h)]) {
                if (isBody(g) && roleOf(g) == RigRole::None) {
                    if (isHelper(g)) {
                        queue.push_back(g);
                    } else if (skinlessLeaf(g)) {
                        set(g, RigRole::Helper, side);
                    }
                }
            }
        }
    }

    // ---- The steps.

    /// Descent from the root, subtree sizes, feet below, the skin each bone dominates.
    void prepare() {
        underRoot.assign(idx(n), 0);
        size.assign(idx(n), 1);
        hasFoot.assign(idx(n), 0);
        for (int i = 0; i < n; ++i) {
            for (int cur = i; cur >= 0; cur = par[idx(cur)]) {
                if (cur == root) {
                    underRoot[idx(i)] = 1;
                }
            }
            for (int cur = par[idx(i)]; cur >= 0; cur = par[idx(cur)]) {
                ++size[idx(cur)];
                if (isFoot(i)) {
                    hasFoot[idx(cur)] = 1;
                }
            }
            if (isFoot(i)) {
                hasFoot[idx(i)] = 1;
            }
        }
        // The skin each bone dominates (the body mesh sample): a leaf no skin follows is a helper.
        skin.assign(idx(n), 0);
        haveMesh = in.mesh != nullptr && !in.mesh->empty();
        if (haveMesh) {
            for (const BodyMeshPoint& pt : *in.mesh) {
                if (pt.bone >= 0 && pt.bone < n) {
                    ++skin[idx(pt.bone)];
                }
            }
        }
        rootX = pos[idx(root)].x;
    }

    /// THE LEGS: the hips' children with a foot below them — directly (a thigh each) or one
    /// child carrying both (the PELVIS bone); then each side's heaviest thigh down its chain.
    void legs() {
        std::vector<int> thighs;
        for (const int c : ch[idx(root)]) {
            if (!isBody(c) || !hasFoot[idx(c)]) {
                continue;
            }
            int legCount = 0;
            for (const int g : ch[idx(c)]) {
                legCount += isBody(g) && hasFoot[idx(g)] ? 1 : 0;
            }
            if (legCount >= 2 && roleOf(c) == RigRole::None && out.find(RigRole::Pelvis) < 0) {
                set(c, RigRole::Pelvis, RigSide::Centre);
                for (const int g : ch[idx(c)]) {
                    if (isBody(g) && hasFoot[idx(g)]) {
                        thighs.push_back(g);
                    }
                }
            } else {
                thighs.push_back(c);
            }
        }
        int thigh[2] = {-1, -1};
        for (const int t : thighs) {
            const RigSide s = sideByX(t);
            if (s == RigSide::Centre) {
                continue;
            }
            int& slot = thigh[s == RigSide::Left ? 0 : 1];
            if (slot < 0 || mass(t) > mass(slot)) {
                slot = t;
            }
        }
        for (int k = 0; k < 2; ++k) {
            if (thigh[k] >= 0) {
                leg(thigh[k], k == 0 ? RigSide::Left : RigSide::Right);
            }
        }
    }

    /// One leg down its main chain: the helpers before the first real joint are THIGH TWISTS,
    /// that joint the SHIN, the helpers after it SHIN TWISTS, the first foot-class joint the
    /// FOOT; leaf helpers beside the chain are the segment's twists too.
    void leg(int t, RigSide s) {
        set(t, RigRole::Thigh, s);
        int thighTwists = 0;
        int c = mainChild(t);
        while (c >= 0 && isHelper(c) && !isFoot(c)) {
            set(c, RigRole::ThighTwist, s, ++thighTwists);
            c = mainChild(c);
        }
        int shin = -1;
        int ankle = -1;
        if (c >= 0 && !isFoot(c)) {
            shin = c;
            set(shin, RigRole::Shin, s);
            int shinTwists = 0;
            c = mainChild(shin);
            while (c >= 0 && isHelper(c) && !isFoot(c)) {
                set(c, RigRole::ShinTwist, s, ++shinTwists);
                c = mainChild(c);
            }
            ankle = c;
            tagHelperChains(shin, RigRole::ShinTwist, s, shinTwists);
        } else {
            ankle = c;
        }
        tagHelperChains(t, RigRole::ThighTwist, s, thighTwists);
        if (ankle < 0 || !isFoot(ankle)) {
            return;
        }
        set(ankle, RigRole::Foot, s);
        foot(ankle, s);
    }

    /// THE FOOT under its ankle: its bones by depth; the BALL (the first bone with two real
    /// children or more, else the ankle's main child); the chain to it METATARSAL; the toes;
    /// what is left a helper (skinless), the HEEL (a leaf behind the ankle, or named so at it)
    /// or a metatarsal.
    void foot(int ankle, RigSide s) {
        std::vector<int> order; // the descendants of the ankle, parents before children
        std::vector<int> depth(idx(n), 0);
        for (std::size_t q = 0; q <= order.size(); ++q) {
            const int from = q == 0 ? ankle : order[q - 1];
            for (const int d : ch[idx(from)]) {
                if (isBody(d)) {
                    depth[idx(d)] = depth[idx(from)] + 1;
                    order.push_back(d);
                }
            }
        }
        int ball = -1;
        for (const int d : order) {
            if (realKidCount(d) >= 2 && (ball < 0 || depth[idx(d)] < depth[idx(ball)])) {
                ball = d;
            }
        }
        if (ball < 0) {
            // No fan: a single toe bone, or a chain of them — the ankle's main child is the ball.
            const int c0 = mainChild(ankle);
            if (c0 >= 0 && !skinlessLeaf(c0)) {
                ball = c0;
            }
        }
        int metatarsals = 0;
        if (ball >= 0) {
            set(ball, RigRole::Ball, s);
            std::vector<int> between;
            for (int cur = par[idx(ball)]; cur >= 0 && cur != ankle; cur = par[idx(cur)]) {
                between.push_back(cur);
            }
            for (std::size_t q = between.size(); q-- > 0;) {
                set(between[q], RigRole::Metatarsal, s, ++metatarsals);
            }
            toes(ball, s);
        }
        // What is left under the ankle: a skinless leaf a helper; a leaf behind the ankle (or one
        // named so at it) the heel; anything else mid-foot.
        for (const int d : order) {
            if (roleOf(d) != RigRole::None) {
                continue;
            }
            if (skinlessLeaf(d)) {
                set(d, RigRole::Helper, s);
            } else if (ch[idx(d)].empty() &&
                       (pos[idx(d)].z < pos[idx(ankle)].z - kHeelBehind * scale ||
                        (namerules::hasToken(namerules::lettersLower(name(d)), "heel") && pos[idx(d)].z < pos[idx(ankle)].z + kHeelBehind * scale))) {
                set(d, RigRole::Heel, s);
            } else {
                set(d, RigRole::Metatarsal, s, ++metatarsals);
            }
        }
    }

    /// The TOES: each real child of the ball starts one; the digit by its name's token, else by
    /// its place across the foot (the big toe nearest the midline).
    void toes(int ball, RigSide s) {
        struct ToeBase {
            int   bone;
            int   digit;
            float across;
        };
        std::vector<ToeBase> bases;
        bool                 anyChain = false;
        for (const int c0 : ch[idx(ball)]) {
            anyChain = anyChain || (isBody(c0) && realKidCount(c0) > 0);
        }
        for (const int c0 : ch[idx(ball)]) {
            if (!isBody(c0)) {
                continue;
            }
            if (skinlessLeaf(c0)) {
                set(c0, RigRole::Helper, s);
                continue;
            }
            const int digit = namerules::digitByToken(namerules::lettersLower(name(c0)), true);
            // A childless, nameless stub in a fan whose other children carry toe chains is
            // no toe (the third generation's `lToe` sits among its five toes under the
            // mid-foot bone they all fan from); where no child has a chain every one is a toe.
            if (anyChain && realKidCount(c0) == 0 && digit == 0) {
                continue;
            }
            bases.push_back({c0, digit, pos[idx(c0)].x - pos[idx(ball)].x});
        }
        bool allTokens = !bases.empty();
        for (const ToeBase& b : bases) {
            allTokens = allTokens && b.digit > 0;
        }
        if (!allTokens) {
            // Inner (the big toe, nearest the body's midline) to outer: on the left foot
            // ascending x, on the right descending.
            std::sort(bases.begin(), bases.end(), [&](const ToeBase& a, const ToeBase& b) {
                return s == RigSide::Left ? a.across < b.across : a.across > b.across;
            });
            for (std::size_t q = 0; q < bases.size(); ++q) {
                bases[q].digit = static_cast<int>(q) + 1;
            }
        }
        for (const ToeBase& b : bases) {
            int joint = 0;
            for (int cur = b.bone; cur >= 0 && roleOf(cur) == RigRole::None && !skinlessLeaf(cur); cur = mainChild(cur)) {
                set(cur, RigRole::Toe, s, b.digit, ++joint);
                if (ch[idx(cur)].empty()) {
                    break;
                }
            }
        }
    }

    /// THE SPINE: the largest foot-free subtree up from the hips, link by link, to the first
    /// link with side children of real size on both sides — the collars' link, the chest top.
    void spineChain() {
        for (int cur = root, guard = 0; guard < 32; ++guard) {
            int next = -1;
            for (const int c : ch[idx(cur)]) {
                if (!isBody(c) || hasFoot[idx(c)] || roleOf(c) != RigRole::None || isHelper(c)) {
                    continue;
                }
                if (next < 0 || size[idx(c)] > size[idx(next)]) {
                    next = c;
                }
            }
            if (next < 0) {
                break;
            }
            spine.push_back(next);
            bool left = false;
            bool right = false;
            for (const int c : ch[idx(next)]) {
                if (!isBody(c) || size[idx(c)] < 2) {
                    continue;
                }
                const RigSide sd = sideByX(c);
                left = left || sd == RigSide::Left;
                right = right || sd == RigSide::Right;
            }
            if (left && right) {
                break;
            }
            cur = next;
        }
        for (std::size_t k = 0; k < spine.size(); ++k) {
            set(spine[k], RigRole::Spine, RigSide::Centre, static_cast<int>(k) + 1);
        }
        out.m_spineLinks = static_cast<int>(spine.size());
        top = spine.empty() ? root : spine.back();
    }

    /// AT THE TOP: the NECK is the real child nearest the midline (none where that is one of a
    /// mirrored pair of side children: see below); of the rest, each side's
    /// heaviest child is the COLLAR; every other side child of a spine link is a PECTORAL, its
    /// subtree with it (a skinless leaf a helper); then each arm from its collar.
    void chestTop() {
        for (const int c : ch[idx(top)]) {
            if (!isBody(c) || roleOf(c) != RigRole::None || skinlessLeaf(c) || isHelper(c) || hasFoot[idx(c)]) {
                continue;
            }
            // The nearest the midline — and of two there, the one with MORE below it (2026-11-03: a
            // biped export hangs a skinned leaf, its last spine link, beside the neck at the top,
            // both on the midline to 1e-8; the neck carries the head).
            const bool nearer = neck < 0 || std::abs(pos[idx(c)].x - rootX) < std::abs(pos[idx(neck)].x - rootX) - kSideOffPlane * scale;
            const bool level = neck >= 0 && std::abs(std::abs(pos[idx(c)].x - rootX) - std::abs(pos[idx(neck)].x - rootX)) <= kSideOffPlane * scale;
            if (nearer || (level && size[idx(c)] > size[idx(neck)])) {
                neck = c;
            }
        }
        // A NECK STANDS ON THE MIDLINE (2026-12-01). "The child nearest the midline" is a neck only
        // where there is one: on a chest top that carries nothing but the two collars — a headless
        // body rig, a garment or a suit of armour whose neck and head carry no skin and were
        // pruned as skinless leaves — the nearest is the first COLLAR (its twin is level with it
        // and no bigger, so it does not replace it), and the arm below it was read as the neck,
        // with the hand (or an upper arm beside a skinned twist leaf) for a HEAD and the fingers
        // for a face: the rig's head volume lay along that arm, and the head's righting turned its
        // joints whenever the trunk tilted. A candidate that stands OFF the plane and has a
        // candidate as far out on the OTHER side is one of a mirrored pair of side children, and
        // the rig has no neck (Neck and Head stay empty; both arms are read as arms).
        if (neck >= 0 && sideByX(neck) != RigSide::Centre) {
            const float off = std::abs(pos[idx(neck)].x - rootX);
            for (const int c : ch[idx(top)]) {
                if (c == neck || !isBody(c) || roleOf(c) != RigRole::None || skinlessLeaf(c) || isHelper(c) || hasFoot[idx(c)]) {
                    continue;
                }
                const RigSide sd = sideByX(c);
                if (sd != RigSide::Centre && sd != sideByX(neck) && std::abs(std::abs(pos[idx(c)].x - rootX) - off) <= kSideOffPlane * scale) {
                    neck = -1;
                    break;
                }
            }
        }
        for (const int c : ch[idx(top)]) {
            if (!isBody(c) || roleOf(c) != RigRole::None || skinlessLeaf(c) || c == neck || isHelper(c)) {
                continue;
            }
            RigSide sd = sideByX(c);
            if (sd == RigSide::Centre) {
                sd = pos[idx(c)].x - rootX >= 0.0f ? RigSide::Left : RigSide::Right; // (a collar at the midline: by its sign)
            }
            int& slot = collar[sd == RigSide::Left ? 0 : 1];
            if (slot < 0 || mass(c) > mass(slot)) {
                slot = c;
            }
        }
        std::vector<int> links = spine;
        if (spine.empty()) {
            links.push_back(root);
        }
        for (const int link : links) {
            for (const int c : ch[idx(link)]) {
                if (!isBody(c) || roleOf(c) != RigRole::None || c == collar[0] || c == collar[1] || c == neck) {
                    continue;
                }
                const RigSide sd = sideByX(c);
                if (sd == RigSide::Centre && (!ch[idx(c)].empty() || skinlessLeaf(c) || isHelper(c))) {
                    continue; // (a centre child with anything below it is no rider: the neck was taken above)
                }
                // (A skinned centre LEAF off a spine link — a biped export's last spine link, hung
                // beside the neck with the upper chest's skin — rides the link as a pectoral does,
                // 2026-11-03: classed "other" it was a selectable joint with no limits.)
                std::vector<int> stack{c};
                while (!stack.empty()) {
                    const int b = stack.back();
                    stack.pop_back();
                    if (!isBody(b) || roleOf(b) != RigRole::None) {
                        continue;
                    }
                    set(b, skinlessLeaf(b) ? RigRole::Helper : RigRole::Pectoral, sd);
                    stack.insert(stack.end(), ch[idx(b)].begin(), ch[idx(b)].end());
                }
            }
        }
        for (int k = 0; k < 2; ++k) {
            if (collar[k] >= 0) {
                arm(collar[k], k == 0 ? RigSide::Left : RigSide::Right);
            }
        }
    }

    /// One arm from its collar, down the main chain: UPPER ARM, its twists, FOREARM, its
    /// twists, HAND — the twist helpers as on the legs.
    void arm(int col, RigSide s) {
        set(col, RigRole::Collar, s);
        const int upper = mainChild(col);
        if (upper < 0) {
            return;
        }
        set(upper, RigRole::UpperArm, s);
        int upperTwists = 0;
        int c = mainChild(upper);
        while (c >= 0 && isHelper(c)) {
            set(c, RigRole::UpperArmTwist, s, ++upperTwists);
            c = mainChild(c);
        }
        const int forearm = c;
        int       wrist = -1;
        int       forearmTwists = 0;
        if (forearm >= 0) {
            set(forearm, RigRole::Forearm, s);
            c = mainChild(forearm);
            while (c >= 0 && isHelper(c)) {
                set(c, RigRole::ForearmTwist, s, ++forearmTwists);
                c = mainChild(c);
            }
            wrist = c;
            tagHelperChains(forearm, RigRole::ForearmTwist, s, forearmTwists);
        }
        tagHelperChains(upper, RigRole::UpperArmTwist, s, upperTwists);
        if (wrist < 0) {
            return;
        }
        set(wrist, RigRole::Hand, s);
        hand(wrist, s);
    }

    /// The real children of a hand bone, with its skinless leaves tagged helpers on the way.
    std::vector<int> realHandChildren(int b, RigSide s) {
        std::vector<int> result;
        for (const int g : ch[idx(b)]) {
            if (!isBody(g) || roleOf(g) != RigRole::None) {
                continue;
            }
            if (skinlessLeaf(g)) {
                set(g, RigRole::Helper, s);
            } else {
                result.push_back(g);
            }
        }
        return result;
    }

    /// THE HAND: skinless leaves are helpers; a bone carrying two chains or more is a CARPAL, and
    /// so is every bone of a chain that ends in one; a chain's LAST three real bones are a FINGER
    /// (the joints from the hand), the ones above it carpals; a finger's digit by its token, else
    /// by its place across the hand — the thumb
    /// the digit whose first joint sits nearest the wrist, then the rest foremost first.
    void hand(int wrist, RigSide s) {
        struct FingerBase {
            int   bone;
            int   digit;
            float across;
            float wristDistance; ///< The base's distance from the wrist (the thumb's is the least). (Not `near`: a Windows SDK macro.)
        };
        std::vector<FingerBase> bases;
        int                     carpals = 0;
        std::vector<int>        work = realHandChildren(wrist, s);
        std::size_t             next = 0;
        while (next < work.size()) {
            const int b = work[next++];
            if (roleOf(b) != RigRole::None) {
                continue;
            }
            std::vector<int> kids = realHandChildren(b, s);
            if (kids.size() >= 2) {
                set(b, RigRole::Carpal, s, ++carpals);
                work.insert(work.end(), kids.begin(), kids.end());
                continue;
            }
            if (kids.empty() && b != work[0] && roleOf(par[idx(b)]) == RigRole::Carpal) {
                set(b, RigRole::Carpal, s, ++carpals); // (a lone metacarpal beside the fingers under a carpal)
                continue;
            }
            // The chain from b down through single real children.
            std::vector<int> chain{b};
            while (kids.size() == 1) {
                chain.push_back(kids[0]);
                kids = realHandChildren(kids[0], s);
                if (kids.size() >= 2) {
                    break; // (a carpal deeper down: its chains join the work)
                }
            }
            if (kids.size() >= 2) {
                // THE CHAIN ENDS IN A BRANCHING BONE (2026-12-01): it is the PALM down to the bone
                // the fingers fan from — hand -> palm -> palm -> {four fingers} — and every bone of
                // it is a carpal; no finger begins here. Until then the chain's last three bones
                // were tagged a finger first and only the branching one re-tagged a carpal: the
                // palm bones above it stayed "finger joints" of a digit with no phalanges, and
                // that phantom digit took a place in the numbering — nearest the wrist, it could
                // be the thumb by the nearness rule, and it pushed the little finger to a sixth
                // digit with no name. (A rig whose carpals branch directly, or whose chains end
                // in a leaf — every rig seen — reads as before.)
                for (const int link : chain) {
                    set(link, RigRole::Carpal, s, ++carpals);
                }
                work.insert(work.end(), kids.begin(), kids.end());
                continue;
            }
            const std::size_t fingerBones = std::min(kFingerJoints, chain.size());
            const std::size_t fingerFrom = chain.size() - fingerBones;
            for (std::size_t q = 0; q < fingerFrom; ++q) {
                set(chain[q], RigRole::Carpal, s, ++carpals);
            }
            bases.push_back({chain[fingerFrom], namerules::digitByToken(namerules::lettersLower(name(chain[fingerFrom])), false),
                             pos[idx(chain[fingerFrom])].z - pos[idx(wrist)].z, glm::length(pos[idx(chain[fingerFrom])] - pos[idx(wrist)])});
            for (std::size_t q = fingerFrom; q < chain.size(); ++q) {
                set(chain[q], RigRole::Finger, s, 0, static_cast<int>(q - fingerFrom) + 1); // (the digit is filled below)
            }
        }
        bool allTokens = !bases.empty();
        for (const FingerBase& b : bases) {
            allTokens = allTokens && b.digit > 0;
        }
        if (!allTokens) {
            // The thumb foremost (the palm faces the body at bind, the thumb points forward), the
            // little finger hindmost — EXCEPT THAT THE THUMB IS THE DIGIT WHOSE FIRST JOINT SITS
            // NEAREST THE WRIST where one does by kThumbNearShare (2026-11-03): a thumb's chain
            // begins at the carpus (its first bone is a metacarpal), a finger's at the knuckle, a
            // palm's length out. A biped rig names its digits Finger0..Finger4, no digit words,
            // and by the place alone the index's knuckle, further forward than the thumb's base
            // at the wrist, was the thumb: the thumb got a finger's frame and limits, the index
            // the thumb's, and the first relaxed hand curled its index sideways and folded its
            // thumb like a finger. The other four keep their order by place.
            std::sort(bases.begin(), bases.end(), [](const FingerBase& a, const FingerBase& b) { return a.across > b.across; });
            if (bases.size() >= 2) {
                std::size_t nearest = 0;
                for (std::size_t q = 1; q < bases.size(); ++q) {
                    if (bases[q].wristDistance < bases[nearest].wristDistance) {
                        nearest = q;
                    }
                }
                float second = std::numeric_limits<float>::max();
                for (std::size_t q = 0; q < bases.size(); ++q) {
                    if (q != nearest) {
                        second = std::min(second, bases[q].wristDistance);
                    }
                }
                if (bases[nearest].wristDistance < kThumbNearShare * second) {
                    std::rotate(bases.begin(), bases.begin() + static_cast<std::ptrdiff_t>(nearest),
                                bases.begin() + static_cast<std::ptrdiff_t>(nearest) + 1); // (the thumb first, the rest as they were)
                }
            }
            for (std::size_t q = 0; q < bases.size(); ++q) {
                bases[q].digit = static_cast<int>(q) + 1;
            }
        }
        for (const FingerBase& b : bases) {
            for (int cur = b.bone; cur >= 0 && roleOf(cur) == RigRole::Finger; cur = mainChild(cur)) {
                out.m_tags[idx(cur)].index = static_cast<unsigned char>(std::max(0, std::min(255, b.digit)));
                if (ch[idx(cur)].empty()) {
                    break;
                }
            }
        }
    }

    /// THE NECK AND THE HEAD from the neck found at the top: NECK links while a bone has one
    /// real child, the first with two or more (or named so) the HEAD — a chain that ends in a
    /// leaf ends in the head.
    void neckAndHead() {
        int head = -1;
        int links = 0;
        for (int cur = neck; cur >= 0;) {
            const int         kids = realKidCount(cur);
            const std::string nm = namerules::lettersLower(name(cur));
            if (kids >= 2 || (namerules::hasToken(nm, "head") && !namerules::hasToken(nm, "top") && !namerules::hasToken(nm, "end"))) {
                head = cur; // (two real children — the face rig — or a bone that says it is the head)
                break;
            }
            if (kids == 0) {
                // The chain ends in a leaf: that leaf is the head (a rig with no face rig).
                head = cur;
                break;
            }
            set(cur, RigRole::Neck, RigSide::Centre, ++links);
            cur = mainChild(cur);
        }
        if (head >= 0) {
            set(head, RigRole::Head, RigSide::Centre);
            face(head);
        }
        out.m_neckLinks = links;
    }

    /// THE FACE RIG: everything under the head; the EYES (a direct child named so, by side) and
    /// the JAW (the lower one) named for the tests, the rest FACE.
    void face(int head) {
        std::vector<int> stack(ch[idx(head)].begin(), ch[idx(head)].end());
        while (!stack.empty()) {
            const int f = stack.back();
            stack.pop_back();
            if (!isBody(f) || roleOf(f) != RigRole::None) {
                continue;
            }
            const std::string nm = namerules::lettersLower(name(f));
            if (par[idx(f)] == head && namerules::hasToken(nm, "eye") && !namerules::hasToken(nm, "lid") && !namerules::hasToken(nm, "brow") && sideByX(f) != RigSide::Centre) {
                set(f, RigRole::Eye, sideByX(f));
            } else if (par[idx(f)] == head && namerules::hasToken(nm, "jaw") && namerules::hasToken(nm, "lower")) {
                set(f, RigRole::Jaw, RigSide::Centre);
            } else {
                set(f, RigRole::Face, sideByX(f));
            }
            stack.insert(stack.end(), ch[idx(f)].begin(), ch[idx(f)].end());
        }
        // The eyes and the jaw hang under a facial root bone on some rigs (not off the head
        // itself, as the reference generations' do): where a side has no eye, or there is no
        // jaw, the first face bone in bone order that carries the token takes the role.
        for (int k = 0; k < 2; ++k) {
            const RigSide side = k == 0 ? RigSide::Left : RigSide::Right;
            if (out.find(RigRole::Eye, side) >= 0) {
                continue;
            }
            for (int f = 0; f < n; ++f) {
                const std::string nm = namerules::lettersLower(name(f));
                if (roleOf(f) == RigRole::Face && sideByX(f) == side && namerules::hasToken(nm, "eye") && !namerules::hasToken(nm, "lid") &&
                    !namerules::hasToken(nm, "brow") && !namerules::hasToken(nm, "socket")) {
                    set(f, RigRole::Eye, side);
                    break;
                }
            }
        }
        if (out.find(RigRole::Jaw) < 0) {
            for (int f = 0; f < n; ++f) {
                const std::string nm = namerules::lettersLower(name(f));
                if (roleOf(f) == RigRole::Face && namerules::hasToken(nm, "jaw") && !namerules::hasToken(nm, "upper")) {
                    set(f, RigRole::Jaw, RigSide::Centre);
                    break;
                }
            }
        }
    }

    /// WHAT IS LEFT of the body: a skinless leaf is a HELPER; so is a bone with next to no skin
    /// (under kHelperSkinShare of the body's) and no real child — a game rig's corrective bones
    /// beside a knee or an elbow; a skinned leaf AT the hips' joint on a rig with no pelvis bone
    /// is the PELVIS; anything else is OTHER, and listed.
    void leftovers() {
        std::size_t totalSkin = 0;
        for (int i = 0; i < n; ++i) {
            if (underRoot[idx(i)] && isBody(i)) {
                totalSkin += static_cast<std::size_t>(skin[idx(i)]);
            }
        }
        for (int i = 0; i < n; ++i) {
            if (!underRoot[idx(i)] || !isBody(i) || roleOf(i) != RigRole::None) {
                continue;
            }
            const int  realKids = realKidCount(i);
            const bool scrap = haveMesh && realKids == 0 && totalSkin > 0 &&
                               static_cast<double>(skin[idx(i)]) < kHelperSkinShare * static_cast<double>(totalSkin);
            // ... and a SKINNED leaf lying AT the hips' joint, where no bone carries both legs, is the
            // PELVIS's flesh without its joint: a game-engine export re-parents the thighs to the hips
            // and leaves the pelvis bone as such a leaf. It keeps the pelvis's role — the seat a floor
            // sit rests on, the girdle a click on the hips finds — where a helper (no contact) left
            // the sitter with no seat, and Other left it listed.
            const bool atHips = realKids == 0 && par[idx(i)] == root && !skinlessLeaf(i) && !scrap &&
                                out.find(RigRole::Pelvis) < 0 &&
                                glm::length(pos[idx(i)] - pos[idx(par[idx(i)])]) < kSideOffPlane * scale;
            set(i, atHips ? RigRole::Pelvis : skinlessLeaf(i) || scrap ? RigRole::Helper : RigRole::Other, atHips ? RigSide::Centre : sideByX(i));
        }
    }

    /// THE REQUIRED ROLES: what missing() names.
    void require(RigRole role, RigSide side, const char* what) {
        if (out.find(role, side) < 0) {
            out.m_missing.push_back(std::string(what) + (side == RigSide::Centre ? "" : side == RigSide::Left ? " L" : " R"));
        }
    }
    void required() {
        require(RigRole::Spine, RigSide::Centre, "spine");
        require(RigRole::Head, RigSide::Centre, "head");
        for (const RigSide s : {RigSide::Left, RigSide::Right}) {
            require(RigRole::UpperArm, s, "upper arm");
            require(RigRole::Forearm, s, "forearm");
            require(RigRole::Hand, s, "hand");
            require(RigRole::Thigh, s, "thigh");
            require(RigRole::Shin, s, "shin");
            require(RigRole::Foot, s, "foot");
        }
    }
};

void RigRoles::build(const Input& in) {
    m_tags.clear();
    m_names.clear();
    m_missing.clear();
    m_overridden.clear(); // (with the rest: a build that returns early below must not keep an earlier build's list)
    m_spineLinks = 0;
    m_neckLinks = 0;
    if (in.parents == nullptr || in.children == nullptr || in.bindPos == nullptr) {
        return;
    }
    const int n = static_cast<int>(in.parents->size());
    if (n == 0 || static_cast<int>(in.children->size()) != n || static_cast<int>(in.bindPos->size()) != n) {
        return;
    }
    m_tags.assign(static_cast<std::size_t>(n), RigRoleTag{});
    m_names.assign(static_cast<std::size_t>(n), std::string());
    if (in.names != nullptr && static_cast<int>(in.names->size()) == n) {
        m_names = *in.names;
    }
    if (in.root < 0 || in.root >= n) {
        m_missing.push_back("hips");
        return;
    }
    Builder builder(*this, in);
    builder.run();
    // THE FILE'S OWN WORD (a VRM avatar's humanoid map): given over the structural reading, and
    // the required roles asked again under it.
    applyGiven(in);
    if (!m_overridden.empty()) {
        m_missing.clear();
        builder.required();
    }
}

void RigRoles::applyGiven(const Input& in) {
    m_overridden.clear();
    const int n = static_cast<int>(m_tags.size());
    if (in.givenNames == nullptr || static_cast<int>(in.givenNames->size()) != n) {
        return;
    }
    const auto same = [](const RigRoleTag& a, const RigRoleTag& b) {
        return a.role == b.role && a.side == b.side && a.index == b.index && a.joint == b.joint;
    };
    // A role one bone holds per side, index and joint: a second bone the inference gave the
    // given tag is unplaced (a skirt's chain read as the shin where the map names the real one).
    const auto unique = [](RigRole r) {
        switch (r) {
        case RigRole::Hips: case RigRole::Pelvis: case RigRole::Spine: case RigRole::Neck: case RigRole::Head: case RigRole::Jaw:
        case RigRole::Eye: case RigRole::Collar: case RigRole::UpperArm: case RigRole::Forearm: case RigRole::Hand:
        case RigRole::Finger: case RigRole::Thigh: case RigRole::Shin: case RigRole::Foot: case RigRole::Heel:
        case RigRole::Metatarsal: case RigRole::Ball: case RigRole::Toe:
            return true;
        default:
            return false;
        }
    };
    std::vector<RigRoleTag> given(static_cast<std::size_t>(n));
    std::vector<char>       has(static_cast<std::size_t>(n), 0);
    for (int i = 0; i < n; ++i) {
        const std::string& name = (*in.givenNames)[static_cast<std::size_t>(i)];
        if (name.empty()) {
            continue;
        }
        const RigRoleTag tag = canonicalTag(name);
        if (tag.role == RigRole::None) {
            continue;
        }
        given[static_cast<std::size_t>(i)] = tag;
        has[static_cast<std::size_t>(i)] = 1;
    }
    for (int i = 0; i < n; ++i) {
        if (!has[static_cast<std::size_t>(i)] || !unique(given[static_cast<std::size_t>(i)].role)) {
            continue;
        }
        for (int j = 0; j < n; ++j) {
            if (j != i && !has[static_cast<std::size_t>(j)] && same(m_tags[static_cast<std::size_t>(j)], given[static_cast<std::size_t>(i)])) {
                RigRoleTag other;
                other.role = RigRole::Other;
                other.side = m_tags[static_cast<std::size_t>(j)].side;
                m_tags[static_cast<std::size_t>(j)] = other;
            }
        }
    }
    for (int i = 0; i < n; ++i) {
        if (!has[static_cast<std::size_t>(i)]) {
            continue;
        }
        const RigRoleTag& was = m_tags[static_cast<std::size_t>(i)];
        const RigRoleTag& now = given[static_cast<std::size_t>(i)];
        if (!same(was, now)) {
            const std::string before = was.role == RigRole::None || was.role == RigRole::Other ? std::string("(none)") : standardName(was);
            m_overridden.push_back(m_names[static_cast<std::size_t>(i)] + ": the file says " + standardName(now) + ", the structure read " + before);
            m_tags[static_cast<std::size_t>(i)] = now;
        }
    }
    // THE GIVEN HAND'S AND FOOT'S OWN BONES ARE THE ONES BELOW IT (2026-12-01). Where the file names
    // the hand (or the foot) of a side and the structure had read ANOTHER limb as that side's — a
    // second arm: a mechanical arm on a backpack, on the one avatar seen — the inference had also
    // tagged that other limb's end: its palm bones the side's carpals, its fingers the side's
    // digits. The loop above unplaces the ones whose tag a given bone holds (four of that arm's
    // five fingers); the carpals, which no humanoid map names, and a digit whose number the map
    // does not use stayed — bones of a backpack limited like a palm, named carpal1_l, and one
    // finger of five with a finger's limits. A carpal or a finger (a heel, a mid-foot bone, a
    // ball, a toe) of a side whose hand (foot) the file names, that the file does not name itself
    // and that does not hang below that hand (foot), is no part of it: unplaced.
    if (in.parents != nullptr && static_cast<int>(in.parents->size()) == n) {
        const auto below = [&](int node, int ancestor) {
            for (int cur = (*in.parents)[static_cast<std::size_t>(node)], guard = 0; cur >= 0 && guard < n;
                 cur = (*in.parents)[static_cast<std::size_t>(cur)], ++guard) {
                if (cur == ancestor) {
                    return true;
                }
            }
            return false;
        };
        for (int i = 0; i < n; ++i) {
            if (!has[static_cast<std::size_t>(i)]) {
                continue;
            }
            const RigRoleTag& end = given[static_cast<std::size_t>(i)];
            if (end.role != RigRole::Hand && end.role != RigRole::Foot) {
                continue;
            }
            for (int j = 0; j < n; ++j) {
                const RigRoleTag& t = m_tags[static_cast<std::size_t>(j)];
                const bool        ofTheEnd = end.role == RigRole::Hand
                                                 ? t.role == RigRole::Carpal || t.role == RigRole::Finger
                                                 : t.role == RigRole::Heel || t.role == RigRole::Metatarsal || t.role == RigRole::Ball || t.role == RigRole::Toe;
                if (j == i || has[static_cast<std::size_t>(j)] || !ofTheEnd || t.side != end.side || below(j, i)) {
                    continue;
                }
                RigRoleTag other;
                other.role = RigRole::Other;
                other.side = t.side;
                m_tags[static_cast<std::size_t>(j)] = other;
            }
        }
    }
    // The chain lengths follow the tags.
    int spine = 0, neck = 0;
    for (const RigRoleTag& t : m_tags) {
        if (t.role == RigRole::Spine) {
            spine = std::max(spine, static_cast<int>(t.index));
        } else if (t.role == RigRole::Neck) {
            neck = std::max(neck, static_cast<int>(t.index));
        }
    }
    if (spine > 0) {
        m_spineLinks = spine;
    }
    if (neck > 0) {
        m_neckLinks = neck;
    }
}

} // namespace pose
