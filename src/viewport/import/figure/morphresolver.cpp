// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file morphresolver.cpp
 * @brief Implementation of resolveDialedMorphs. See morphresolver.h.
 *
 * The walk in three steps:
 *   1. SEED    — the dials the scene sets on the figure being loaded (FigureScope).
 *   2. DISCOVER — from the seeds, load each reached channel's modifier and compile its formulas;
 *                 a formula's `?value` output is reached in turn. Reachability does not depend on
 *                 any value, so the graph is fixed before anything is evaluated.
 *   3. EVALUATE — to a fixed point: value = clamp((dial + sum-stage formulas) x mult-stage ones).
 *
 * Channels are keyed by their DECODED id (see figureutils.h): the scene's modifier urls, the
 * formulas' outputs and pushes and the files' own "id" fields then all name one channel the same
 * way, however each spells it.
 */

#include "morphresolver.h"

#include "figuredocument.h"
#include "figurescope.h" // FigureScope: which figure of the file the dials are read for
#include "figureutils.h"
#include "formulaops.h"
#include "knotspline.h" // evalKnotSpline: a formula's spline (util/)
#include "morphnameindex.h"
#include "morphparser.h" // morphVertexCount
#include "uriresolver.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <exception>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace pose {

namespace {

// POSESTUDIO_MORPH_TRACE=1 prints the walk (see evaluate). POSESTUDIO_MORPH_NO_LIMITS=1 is the A/B
// of the channel limits: every value as its dial and formulas give it, however far past its range.
const bool kTrace = std::getenv("POSESTUDIO_MORPH_TRACE") != nullptr;
const bool kNoLimits = std::getenv("POSESTUDIO_MORPH_NO_LIMITS") != nullptr;

// In the walk's double, two knots closer than this in x are one place (the earlier one's value).
constexpr double kCoincidentKnots = 1e-12;

// The spline through @p knots (ascending in x) at @p x: flat outside the knot range; inside it a
// straight line for spline_linear, the earlier knot's value for spline_constant, else a
// Catmull-Rom Hermite clamped to its segment's end values — util/knotspline.h's arithmetic, the
// one the engine's corrective evaluator runs on the same knots (scene/correctiveset.cpp), so a
// control and a corrective written alike come out alike. (No knots: 0, as the gate's and the
// engine's evaluators read it.)
double evalSpline(const std::vector<FormulaKnot>& knots, double x, FormulaOp::Interpolation interpolation) {
    const KnotInterpolation how = interpolation == FormulaOp::Interpolation::Linear ? KnotInterpolation::Linear
                                  : interpolation == FormulaOp::Interpolation::Step ? KnotInterpolation::Step
                                                                                    : KnotInterpolation::Smooth;
    return evalKnotSpline(knots, x, how, kCoincidentKnots);
}

// One pre-compiled formula operation. The evaluation runs several fixed-point rounds over every
// reachable formula, so a formula's operations are translated ONCE at discovery into this form.
struct CompiledOp {
    enum class Kind { PushValue, PushChannel, Mult, Add, Sub, Div, Inv, Neg, Spline };
    Kind                     kind = Kind::PushValue;
    double                   value = 0.0;  ///< PushValue: the constant.
    int                      channel = -1; ///< PushChannel: the channel read (an index into the walk's list).
    FormulaOp::Interpolation interpolation = FormulaOp::Interpolation::Smooth; ///< Spline.
    std::vector<FormulaKnot> knots;        ///< Spline: ascending in x.
};

// Evaluates a compiled formula — a small stack machine — against the current channel values.
// @p stack is the caller's scratch (cleared here): the evaluation runs thousands of formulas for
// up to sixteen rounds, and a vector of its own per formula per round was an allocation each.
//
// ONE LANGUAGE, THREE EVALUATORS — this one (a preset's dials, double precision), the corrective
// translator's evalGate (a gate folded to a constant at import) and the engine's
// CorrectiveSet::evalWeight (a driver, at pose time) — and on a program that is WELL FORMED they
// agree. On one that is not, they follow one convention since 2026-12-01 (this one differed):
// an operation that finds too few operands on the stack does NOTHING (it used to take the
// missing ones as 0: a `mult` with one operand zeroed it), a spline with no knots gives 0 (it
// gave its input back), and an empty program is nothing at all (the caller never compiles one).
// What stays each evaluator's own: the gate looks a spline up as a STEP on purpose (see
// evalGate), and this one alone has the step spline, sub / div / inv / neg at run time — the
// engine's program has push, spline, mult and add, the rest folded at import.
double evalOperations(const std::vector<CompiledOp>& operations, const std::vector<double>& values,
                      std::vector<double>& stack) {
    stack.clear();
    // The top two operands of a binary operation, popped: false — and the stack untouched —
    // where there are not two.
    const auto popTwo = [&stack](double& a, double& b) {
        if (stack.size() < 2) {
            return false;
        }
        b = stack.back();
        stack.pop_back();
        a = stack.back();
        stack.pop_back();
        return true;
    };
    double a = 0.0, b = 0.0;
    for (const CompiledOp& op : operations) {
        switch (op.kind) {
            case CompiledOp::Kind::PushValue:
                stack.push_back(op.value);
                break;
            case CompiledOp::Kind::PushChannel:
                stack.push_back(values[static_cast<std::size_t>(op.channel)]);
                break;
            case CompiledOp::Kind::Mult:
                if (popTwo(a, b)) {
                    stack.push_back(a * b);
                }
                break;
            case CompiledOp::Kind::Add:
                if (popTwo(a, b)) {
                    stack.push_back(b + a);
                }
                break;
            case CompiledOp::Kind::Sub:
                if (popTwo(a, b)) {
                    stack.push_back(a - b);
                }
                break;
            case CompiledOp::Kind::Div:
                if (popTwo(a, b)) {
                    stack.push_back(b != 0.0 ? a / b : 0.0);
                }
                break;
            case CompiledOp::Kind::Inv:
                if (!stack.empty()) {
                    stack.back() = invert(stack.back());
                }
                break;
            case CompiledOp::Kind::Neg:
                if (!stack.empty()) {
                    stack.back() = -stack.back();
                }
                break;
            case CompiledOp::Kind::Spline:
                if (!stack.empty()) {
                    stack.back() = evalSpline(op.knots, stack.back(), op.interpolation);
                } else {
                    stack.push_back(evalSpline(op.knots, 0.0, op.interpolation)); // (as the gate reads it: an input of 0)
                }
                break;
        }
    }
    return stack.empty() ? 0.0 : stack.back();
}

// A channel's limits as its file (and then the scene, where it overrides them) states them.
struct Limits {
    bool   clamped = false;
    bool   hasMin = false, hasMax = false;
    double lo = 0.0, hi = 0.0;

    void read(const nlohmann::json& channel) {
        if (const auto c = channel.find("clamped"); c != channel.end() && c->is_boolean()) {
            clamped = c->get<bool>();
        }
        hasMin = numberOf(channel, "min", lo) || hasMin;
        hasMax = numberOf(channel, "max", hi) || hasMax;
    }
    double apply(double v) const {
        if (!clamped || kNoLimits) {
            return v;
        }
        if (hasMin && hasMax && lo > hi) {
            return v; // limits that contradict each other limit nothing
        }
        if (hasMin) {
            v = std::max(v, lo);
        }
        if (hasMax) {
            v = std::min(v, hi);
        }
        return v;
    }
};

// One channel the walk knows of: a dial of the scene, the output of a formula, or merely something
// a formula reads.
struct Channel {
    std::string id;                 ///< Decoded id — the key.
    std::string rawId;              ///< The id as its first reference spelled it (for building a url).
    std::string url;                ///< "/file.dsf#frag" as a reference wrote it ("#frag": in the preset itself); empty if no reference named a file.
    bool        fileGuessed = false; ///< No reference named its file: `url` is the file the reference stood in.
    bool        dialed = false;     ///< The scene sets it on this figure …
    double      dial = 0.0;         ///< … to this.
    const nlohmann::json* sceneChannel = nullptr; ///< The scene's channel block (it may override the limits).
    bool        reached = false;    ///< Dialed, or driven by a compiled formula: its own formulas are part of the graph.
    bool        looked = false;     ///< Its file was looked for.
    const nlohmann::json* modifier = nullptr; ///< Its modifier in that file, when found.
    std::string why;                ///< Why not, when not.
    double      defaultValue = 0.0; ///< The channel's own value where the scene does not dial it.
    Limits      limits;
};

// One reachable formula, compiled: where its result goes plus its operation program.
struct CompiledFormula {
    enum class Target { Channel, JointCenter, FigureScale, NodeVisible };
    Target                  target = Target::Channel;
    int                     channel = -1; ///< Target::Channel.
    std::string             bone;         ///< Target::JointCenter / NodeVisible: the bone's id …
    int                     axis = 0;     ///< … and which of x/y/z.
    bool                    mult = false; ///< The "mult" stage: scales the channel instead of adding to it.
    std::vector<CompiledOp> ops;
};

// True for the property a formula names when it drives whether a NODE IS SHOWN: the node's
// "Visible" channel, which the format keeps among the node's extra channels
// ("extra/studio_node_channels/channels/Visible").
bool isVisibleProperty(const std::string& property) {
    static const std::string kTail = "channels/Visible";
    return property.size() >= kTail.size() &&
           property.compare(property.size() - kTail.size(), kTail.size(), kTail) == 0;
}

// Maps a channel property's trailing axis ("center_point/x" -> 0, ".../y" -> 1, ".../z" -> 2).
int axisIndexOf(const std::string& property) {
    return property.empty() ? -1 : axisIndex(property.back());
}

// What a non-`value` property reads at the bind pose: a scale is 1, everything else (a rotation,
// a translation) 0.
double bindValueOf(const std::string& property) {
    return property.rfind("scale", 0) == 0 ? 1.0 : 0.0;
}

// The whole walk's state.
class Walk {
public:
    Walk(const nlohmann::json& presetRoot, UriResolver& resolver, const std::string& presetDir,
         const FigureScope& scope, std::size_t cageVertexCount, MorphNameIndex& names)
        : m_presetRoot(presetRoot), m_resolver(resolver), m_presetDir(presetDir), m_scope(scope),
          m_cageVertexCount(cageVertexCount), m_names(names) {}

    ResolvedShape run() {
        ResolvedShape out;
        const auto scene = m_presetRoot.find("scene");
        if (scene == m_presetRoot.end() || !scene->contains("modifiers")) {
            return out;
        }
        seed((*scene)["modifiers"]);
        discover();
        evaluate(out);
        emit(out);
        return out;
    }

private:
    // The channel a reference names, created on first mention. @p ownerUrl is the url of the
    // channel whose file the reference was written in: a reference with no file part ("#Other")
    // names a channel of that same file.
    int channelFor(const ChannelRef& ref, const std::string& ownerUrl) {
        const auto found = m_index.find(ref.decodedKey);
        int        index;
        if (found != m_index.end()) {
            index = found->second;
        } else {
            index = static_cast<int>(m_channels.size());
            m_channels.emplace_back();
            m_channels.back().id = ref.decodedKey;
            m_index.emplace(ref.decodedKey, index);
        }
        Channel&   c = m_channels[static_cast<std::size_t>(index)];
        const bool namesFile = !ref.fileUrl.empty() && ref.fileUrl[0] == '/';
        if (c.url.empty()) {
            c.rawId = ref.rawKey;
            if (namesFile) {
                c.url = ref.fileUrl;
            } else if (ref.fileUrl.empty() || ref.fileUrl[0] == '#') {
                // No file: first taken to be a channel of the file the reference stands in.
                const std::size_t hash = ownerUrl.find('#');
                c.url = (hash == std::string::npos ? ownerUrl : ownerUrl.substr(0, hash)) + '#' + ref.rawKey;
                c.fileGuessed = true;
            }
        } else if (namesFile && c.fileGuessed && !c.modifier) {
            // A later reference that NAMES the file settles a guess that found nothing.
            c.url = ref.fileUrl;
            c.fileGuessed = false;
            if (c.looked) {
                c.looked = false;
                c.why.clear();
                if (c.reached) {
                    m_queue.push_back(index); // walk it now that it can be read
                }
            }
        }
        return index;
    }

    void reach(int index) {
        Channel& c = m_channels[static_cast<std::size_t>(index)];
        if (!c.reached) {
            c.reached = true;
            m_queue.push_back(index);
        }
    }

    // 1. The dials the scene sets on this figure. A dial listed twice keeps its last value.
    void seed(const nlohmann::json& modifiers) {
        for (const auto& mod : modifiers) {
            const auto ch = mod.find("channel");
            const std::string url = stringOf(mod, "url");
            if (ch == mod.end() || !ch->is_object() || url.empty()) {
                continue;
            }
            if (!m_scope.owns(stringOf(mod, "parent"))) {
                continue; // another figure's dial: its eyelashes', its hair's, a second character's
            }
            double     value = 0.0;
            const bool hasValue = numberOf(*ch, "current_value", value) ||
                                  numberOf(*ch, "value", value); // the DIALED value: current_value over value
            const int index = channelFor(parseChannelRef(url), std::string());
            Channel&  c = m_channels[static_cast<std::size_t>(index)];
            // A block that carries NO value sets no dial — a scene that only changed a channel's
            // limits writes just those — and the channel keeps its file's default: taken for a
            // dial of 0, it switched a default-on channel off.
            if (hasValue) {
                c.dialed = true;
                c.dial = value;
            }
            c.sceneChannel = &(*ch);
            reach(index);
        }
    }

    // A reference that names a channel by id ALONE ("Figure:#Other?value") means "that channel of
    // this figure", whichever file defines it. The format's own loader knows every morph of the
    // figure; this one looks where the file nearly always is — under the figure's Morphs folder,
    // named after the id (MorphNameIndex: the folder's names are listed once, on first need, for
    // this walk and the corrective scan's gates alike; nothing is opened but the one file).
    const nlohmann::json* findByName(Channel& c) {
        const std::string& named = m_names.fileNamed(c.id);
        if (named.empty()) {
            return nullptr;
        }
        try {
            std::shared_ptr<const FigureDocument> doc = m_resolver.loadDocument(named, m_presetDir);
            const nlohmann::json* modifier = findModifierById(doc->root(), c.id);
            if (modifier) {
                m_documents.push_back(std::move(doc));
                c.url = named + '#' + c.rawId;
                c.fileGuessed = false;
            }
            return modifier;
        } catch (const std::exception&) {
            return nullptr;
        }
    }

    // Finds a channel's modifier in its file and reads its default and limits. Once per channel.
    void look(Channel& c) {
        if (c.looked) {
            return;
        }
        c.looked = true;
        const nlohmann::json* root = nullptr;
        if (c.url.empty()) {
            c.why = "no reference names its file";
        } else if (c.url[0] == '#') {
            root = &m_presetRoot; // defined in the preset itself
        } else {
            try {
                std::shared_ptr<const FigureDocument> doc = m_resolver.loadDocument(c.url, m_presetDir);
                root = &doc->root();
                m_documents.push_back(std::move(doc)); // the modifier pointers below point into it
            } catch (const std::exception&) {
                c.why = "file not found under the content folders (" +
                        urlDecode(c.url.substr(0, c.url.find('#'))) + ")";
            }
        }
        if (root) {
            c.modifier = findModifierById(*root, c.id);
            if (!c.modifier) {
                c.why = "its file does not define it";
            }
        }
        if (!c.modifier && c.fileGuessed) {
            c.modifier = findByName(c);
            if (c.modifier) {
                c.why.clear();
            } else {
                c.why = "named by id alone, and no file of the figure's Morphs folder is named after it";
            }
        }
        // A MORPH MADE FOR ANOTHER GEOMETRY is another figure's modifier, all of it. The bake
        // refuses its deltas (indexed by that other cage's vertices); until 2026-12-01 the walk
        // had by then compiled and run its FORMULAS — the joint centres, the height and the
        // morphs it drives — so the mesh stayed the base figure's while the skeleton and the
        // scale became the other shape's. Refused here, before anything of it is read: it is
        // reported with the bake's own words and treated as a channel no file defines. (The
        // bake's rule exactly: a morph that MOVES VERTICES and says another count. A control
        // whose morph block is there and empty is a control, whatever count it states.)
        if (c.modifier && m_cageVertexCount != 0) {
            if (const auto morph = c.modifier->find("morph"); morph != c.modifier->end() && morph->is_object()) {
                const std::size_t madeFor = morphVertexCount(*morph);
                const auto        deltas = morph->find("deltas");
                const bool        movesVertices = deltas != morph->end() && valuesArray(*deltas).is_array() &&
                                                  !valuesArray(*deltas).empty();
                if (madeFor != 0 && madeFor != m_cageVertexCount && movesVertices) {
                    c.why = "made for another geometry (" + std::to_string(madeFor) +
                            " vertices, this one has " + std::to_string(m_cageVertexCount) + ")";
                    c.modifier = nullptr;
                    c.fileGuessed = false; // (its `url` names the file it was found in)
                }
            }
        }
        if (c.modifier) {
            if (const auto ch = c.modifier->find("channel"); ch != c.modifier->end() && ch->is_object()) {
                channelDefault(*ch, c.defaultValue);
                c.limits.read(*ch);
            }
        }
        if (c.sceneChannel) {
            c.limits.read(*c.sceneChannel); // a scene that changed a dial's limits says so here
        }
    }

    // Translates a formula's operations (read by formulaops) into the walk's program: a pushed
    // channel VALUE becomes a read of that channel of the walk. Sets @p poseDriven when a push
    // reads anything else — a joint's rotation: the mark of a pose corrective — and @p unknownOp
    // to the first operation outside the vocabulary (the program is then not one to run).
    std::vector<CompiledOp> compile(const nlohmann::json& operations, const std::string& ownerUrl,
                                    bool& poseDriven, std::string& unknownOp) {
        FormulaProgram          program = readFormulaOps(operations);
        unknownOp = program.unknownOp;
        std::vector<CompiledOp> out;
        out.reserve(program.ops.size());
        for (FormulaOp& op : program.ops) {
            CompiledOp c;
            switch (op.kind) {
                case FormulaOp::Kind::PushUrl:
                    if (op.ref.property == "value") {
                        c.kind = CompiledOp::Kind::PushChannel;
                        c.channel = channelFor(op.ref, ownerUrl);
                    } else {
                        poseDriven = true;
                        c.kind = CompiledOp::Kind::PushValue;
                        c.value = bindValueOf(op.ref.property);
                    }
                    break;
                case FormulaOp::Kind::PushConst:
                    c.kind = CompiledOp::Kind::PushValue;
                    c.value = op.value;
                    break;
                case FormulaOp::Kind::Spline:
                    c.kind = CompiledOp::Kind::Spline;
                    c.interpolation = op.interpolation;
                    c.knots = std::move(op.knots);
                    break;
                case FormulaOp::Kind::Mult:
                    c.kind = CompiledOp::Kind::Mult;
                    break;
                case FormulaOp::Kind::Add:
                    c.kind = CompiledOp::Kind::Add;
                    break;
                case FormulaOp::Kind::Sub:
                    c.kind = CompiledOp::Kind::Sub;
                    break;
                case FormulaOp::Kind::Div:
                    c.kind = CompiledOp::Kind::Div;
                    break;
                case FormulaOp::Kind::Inv:
                    c.kind = CompiledOp::Kind::Inv;
                    break;
                case FormulaOp::Kind::Neg:
                    c.kind = CompiledOp::Kind::Neg;
                    break;
                case FormulaOp::Kind::Unknown:
                    continue; // named in unknownOp: the caller does not run this program
            }
            out.push_back(std::move(c));
        }
        return out;
    }

    // Loads the files of the channels @p indices names that have not been looked for yet, across
    // cores, into the resolver's cache — where look() then finds them. Reading, inflating and
    // parsing a morph file is the walk's whole cost, and a scene of a hundred dials reaches a
    // hundred files; one at a time on this thread they were a large slice of such an import.
    // Changes nothing but the time: the same files are read, and looked at in the same order.
    template <typename Indices>
    void prefetch(const Indices& indices) {
        std::vector<std::string> urls;
        for (const int index : indices) {
            const Channel& c = m_channels[static_cast<std::size_t>(index)];
            if (!c.looked && !c.url.empty() && c.url[0] != '#') {
                urls.push_back(c.url);
            }
        }
        if (urls.size() > 1) {
            m_resolver.prefetchDocuments(urls, m_presetDir);
        }
    }

    // 2. Walk the driver graph from the dials: each reached channel's formulas are compiled, and
    // each `?value` they drive is reached in turn. Breadth first, a WAVE at a time — everything
    // queued when a pass begins — so that each wave's files can be loaded together (prefetch).
    void discover() {
        std::size_t wave = 0; // channels left of the wave being walked
        while (!m_queue.empty()) {
            if (wave == 0) {
                prefetch(m_queue);
                wave = m_queue.size();
            }
            --wave;
            const int index = m_queue.front();
            m_queue.pop_front();
            look(m_channels[static_cast<std::size_t>(index)]);
            // (channelFor below may grow m_channels: no reference into it is held across a call.)
            const nlohmann::json* modifier = m_channels[static_cast<std::size_t>(index)].modifier;
            const std::string     ownerUrl = m_channels[static_cast<std::size_t>(index)].url;
            if (!modifier) {
                continue;
            }
            const auto formulas = modifier->find("formulas");
            if (formulas == modifier->end() || !formulas->is_array()) {
                continue;
            }
            for (const auto& formula : *formulas) {
                const ChannelRef output = parseChannelRef(stringOf(formula, "output"));
                if (output.decodedKey.empty()) {
                    continue;
                }
                if (m_scope.namesAnotherFigure(urlDecode(output.scope))) {
                    continue; // a control on this figure driving a morph of her clothes: their shape
                }
                CompiledFormula cf;
                if (output.property == "value") {
                    cf.target = CompiledFormula::Target::Channel;
                    cf.channel = channelFor(output, ownerUrl);
                    reach(cf.channel); // reached whether or not the formula evaluates to anything
                } else if (output.property.rfind("center_point/", 0) == 0) {
                    // A shape morph also drives each bone's center_point (the joint's rest origin)
                    // so the skeleton follows the character's proportions.
                    cf.target = CompiledFormula::Target::JointCenter;
                    cf.bone = output.decodedKey;
                    cf.axis = axisIndexOf(output.property);
                    if (cf.axis < 0) {
                        continue;
                    }
                } else if (output.property.find("scale/general") != std::string::npos ||
                           output.property.find("general_scale") != std::string::npos) {
                    // Only the FIGURE node's scale/general sets a character's height. A bone's is a
                    // propagating-scale rig (a head-scale control drives ~80 of them): summed into
                    // the figure scale, one teen character imported at three times her size. Per-bone
                    // scale is not modelled (the bind is translation-only), so those are dropped.
                    if (output.decodedKey != m_scope.assetId && output.decodedKey != m_scope.nodeId) {
                        continue;
                    }
                    cf.target = CompiledFormula::Target::FigureScale;
                } else if (isVisibleProperty(output.property)) {
                    // A switch that SHOWS OR HIDES A PART: the formula drives a node's Visible
                    // channel (a hairstyle's "hide the back hair", a garment's "hide the hood").
                    // What the node's part is and what hiding it means is the importer's
                    // (ResolvedShape::nodeVisibility).
                    cf.target = CompiledFormula::Target::NodeVisible;
                    cf.bone = output.decodedKey;
                } else {
                    // end_point / orientation do not touch a translation-only bind (the orientation
                    // is read off the node); a bone's translation or rotation is a pose.
                    continue;
                }
                const auto operations = formula.find("operations");
                if (operations == formula.end() || !operations->is_array()) {
                    continue;
                }
                bool        poseDriven = false;
                std::string unknownOp;
                cf.ops = compile(*operations, ownerUrl, poseDriven, unknownOp);
                cf.mult = stringOf(formula, "stage", "sum") == "mult";
                if (poseDriven && cf.target == CompiledFormula::Target::Channel && !cf.mult) {
                    // A morph a JOINT drives is a pose corrective: correctivescan finds it and the
                    // engine blends it live. Baked here as well, it would be applied twice.
                    continue;
                }
                if (!unknownOp.empty()) {
                    // Run without the operation, the formula gives another number altogether (a
                    // "divide by" dropped is a "multiply by"): what it drives goes without it, and
                    // the report names it.
                    const std::string driven =
                        cf.target == CompiledFormula::Target::Channel
                            ? m_channels[static_cast<std::size_t>(cf.channel)].id
                            : cf.target == CompiledFormula::Target::JointCenter ? cf.bone + " (its joint centre)"
                            : cf.target == CompiledFormula::Target::NodeVisible ? cf.bone + " (whether it is shown)"
                                                                               : std::string("the figure's scale");
                    const std::string line = driven + ": a formula that drives it uses an operation this "
                                                      "importer does not know (" + unknownOp + ")";
                    if (std::find(m_unreadable.begin(), m_unreadable.end(), line) == m_unreadable.end()) {
                        m_unreadable.push_back(line);
                    }
                    continue;
                }
                if (cf.ops.empty()) {
                    // A program that pushes nothing says nothing: `"operations": []`, or knots
                    // with no spline to consume them. Evaluated, it came to 0 — nothing for a sum,
                    // but in the MULT stage it zeroed its channel, and the morph that channel
                    // gates silently went (the corrective translator reads the same program as
                    // "no gate", 1).
                    continue;
                }
                m_formulas.push_back(std::move(cf));
            }
        }
        // What the formulas merely READ: its own value where nothing dials or drives it.
        std::vector<int> read;
        for (const CompiledFormula& f : m_formulas) {
            for (const CompiledOp& op : f.ops) {
                if (op.kind == CompiledOp::Kind::PushChannel) {
                    read.push_back(op.channel);
                }
            }
        }
        prefetch(read);
        for (const int index : read) {
            look(m_channels[static_cast<std::size_t>(index)]);
        }
    }

    // 3. To a fixed point. Discovery order is breadth-first, not topological: a channel can be
    // reached before everything that drives its own drivers, so each round re-derives every value
    // from the dials plus the previous round's values. A control → head/body controls → component
    // morphs graph is three or four deep, and settles in as many rounds plus one: sixteen rounds
    // are several times what content needs.
    //
    // WHAT DOES NOT SETTLE IN SIXTEEN is given time (kPatientRounds: a chain deeper than the cap
    // only needs more rounds, and a loop that converges, converges), and what then still moves is
    // A LOOP THAT RUNS AWAY — two channels that drive each other, a channel its own formula reads,
    // with a gain of one or more and no limits. Its values used to stand at whatever the sixteenth
    // round had made of them (gain^16 times the dial, baked into the cage; or infinity, which the
    // "has it moved" test read as settled). The channels of the loop are HELD at their own dials
    // instead — what the preset says of them without the loop — what they drive is evaluated from
    // there, and the report names them.
    void evaluate(ResolvedShape& out) {
        const std::size_t n = m_channels.size();
        std::vector<double> base(n), values(n), sum(n), product(n);
        std::vector<char>   held(n, 0); // a channel taken out of the iteration (see above)
        for (std::size_t i = 0; i < n; ++i) {
            const Channel& c = m_channels[i];
            base[i] = c.dialed ? c.dial : c.defaultValue;
            values[i] = c.limits.apply(base[i]);
        }
        double              scale = 0.0;
        std::vector<double> stack; // evalOperations' scratch
        // Iterates until no value moves: false when @p rounds ended it first, or a value left the
        // numbers (nothing comes back from infinity: more rounds say nothing). @p moved (optional)
        // then receives which channels still moved in the pass's LAST ROUNDS — kNotedRounds of
        // them: two channels that drive each other move on ALTERNATE rounds, so the last round
        // alone shows half a loop, and none of it to a search for the loop.
        constexpr int    kNotedRounds = 16;
        std::vector<int> lastMoved; // per channel, the round it last moved in (a pass that notes)
        const auto       settle = [&](int rounds, std::vector<char>* moved) {
            if (moved != nullptr) {
                lastMoved.assign(n, -1 - kNotedRounds);
            }
            const auto unsettled = [&](int endedIn) {
                if (moved != nullptr) {
                    for (std::size_t i = 0; i < n; ++i) {
                        (*moved)[i] = lastMoved[i] > endedIn - kNotedRounds ? char(1) : char(0);
                    }
                }
                return false;
            };
            for (int round = 0; round < rounds; ++round) {
                std::fill(sum.begin(), sum.end(), 0.0);
                std::fill(product.begin(), product.end(), 1.0);
                double             roundScale = 0.0;
                JointCenterOffsets roundOffsets;
                std::unordered_map<std::string, NodeVisibility> roundVisible;
                for (const CompiledFormula& f : m_formulas) {
                    const double r = evalOperations(f.ops, values, stack);
                    switch (f.target) {
                        case CompiledFormula::Target::Channel:
                            if (f.mult) {
                                product[static_cast<std::size_t>(f.channel)] *= r;
                            } else {
                                sum[static_cast<std::size_t>(f.channel)] += r;
                            }
                            break;
                        case CompiledFormula::Target::JointCenter:
                            roundOffsets[f.bone][f.axis] += static_cast<float>(r);
                            break;
                        case CompiledFormula::Target::FigureScale:
                            roundScale += r;
                            break;
                        case CompiledFormula::Target::NodeVisible:
                            if (f.mult) {
                                roundVisible[f.bone].times *= static_cast<float>(r);
                            } else {
                                roundVisible[f.bone].plus += static_cast<float>(r);
                            }
                            break;
                    }
                }
                bool stable = true;
                bool finite = true;
                for (std::size_t i = 0; i < n; ++i) {
                    if (held[i]) {
                        continue;
                    }
                    const double v = m_channels[i].limits.apply((base[i] + sum[i]) * product[i]);
                    // (Not finite is not settled: infinity less infinity is no number, and no
                    // number compares as "has not moved".)
                    const bool still = std::isfinite(v) && std::abs(v - values[i]) <= 1e-9;
                    if (!still) {
                        stable = false;
                        finite = finite && std::isfinite(v);
                        if (moved != nullptr) {
                            lastMoved[i] = round;
                        }
                    }
                    values[i] = v;
                }
                scale = roundScale;
                out.jointCenterOffsets = std::move(roundOffsets);
                out.nodeVisibility = std::move(roundVisible);
                if (stable) {
                    return true;
                }
                if (!finite) {
                    return unsettled(round);
                }
            }
            return unsettled(rounds - 1);
        };
        constexpr int     kRounds = 16;
        constexpr int     kPatientRounds = 256;
        std::vector<char> moved(n, 0);
        if (!settle(kRounds, nullptr) && !settle(kPatientRounds, &moved)) {
            holdRunawayLoops(moved, held);
            // Once more FROM THE DIALS, the loops held at theirs: what hangs below a loop has
            // run away with it, and is found again from where the loop is held.
            for (std::size_t i = 0; i < n; ++i) {
                values[i] = m_channels[i].limits.apply(base[i]);
            }
            settle(kPatientRounds, nullptr);
        }
        // The figure's scale is 1 plus what the formulas add to it. A sum that leaves no size —
        // at zero the figure is a point, below it inside out — is no height: the figure keeps its
        // own, and the report says so. A size no figure has is held to the nearest one has.
        constexpr double kLeastScale = 0.05, kMostScale = 20.0;
        const double     figureScale = 1.0 + scale;
        if (!std::isfinite(figureScale) || figureScale <= 0.0) {
            m_unreadable.push_back("the figure's scale: the dials come to " + std::to_string(figureScale) +
                                   ", which is no size: left at 1");
            out.figureScale = 1.0f;
        } else if (figureScale < kLeastScale || figureScale > kMostScale) {
            const double kept = figureScale < kLeastScale ? kLeastScale : kMostScale;
            m_unreadable.push_back("the figure's scale: the dials come to " + std::to_string(figureScale) +
                                   ": held to " + std::to_string(kept));
            out.figureScale = static_cast<float>(kept);
        } else {
            out.figureScale = static_cast<float>(figureScale);
        }
        if (kTrace) {
            // POSESTUDIO_MORPH_TRACE=1: every channel of the walk and what it came to — which dial
            // drives what, where a limit bit (raw != value), what could not be found.
            for (std::size_t i = 0; i < n; ++i) {
                const Channel& c = m_channels[i];
                const double   raw = (base[i] + sum[i]) * product[i];
                std::fprintf(stderr,
                             "[morph] %-44s %s%s dial %.4f default %.4f sum %.4f x %.4f = %.4f%s%s%s\n",
                             c.id.c_str(), c.dialed ? "DIALED " : (c.reached ? "driven " : "read   "),
                             c.modifier ? "" : "(not found) ", c.dial, c.defaultValue, sum[i], product[i],
                             values[i], std::abs(raw - values[i]) > 1e-9 ? "  LIMITED from " : "",
                             std::abs(raw - values[i]) > 1e-9 ? std::to_string(raw).c_str() : "",
                             c.modifier && c.modifier->contains("morph") ? "  [shape]" : "");
            }
        }
        m_values = std::move(values);
    }

    // Of the channels that would not settle (@p moved), marks those that are IN A LOOP — that
    // read their own value, through any number of other channels that would not settle either —
    // to be held at their own dials (@p held), and says which in the report. A channel that only
    // hangs BELOW a loop keeps moving because the loop does: it is left to the next evaluation,
    // which finds it from the held values.
    void holdRunawayLoops(const std::vector<char>& moved, std::vector<char>& held) {
        const std::size_t n = m_channels.size();
        // Which channel's value goes into which: from every channel a formula reads to the one
        // it drives.
        std::vector<std::vector<int>> drives(n);
        for (const CompiledFormula& f : m_formulas) {
            if (f.target != CompiledFormula::Target::Channel) {
                continue;
            }
            for (const CompiledOp& op : f.ops) {
                if (op.kind == CompiledOp::Kind::PushChannel) {
                    drives[static_cast<std::size_t>(op.channel)].push_back(f.channel);
                }
            }
        }
        std::string names;
        int         listed = 0, more = 0;
        for (std::size_t start = 0; start < n; ++start) {
            if (!moved[start]) {
                continue;
            }
            bool              loops = false;
            std::vector<char> seen(n, 0);
            std::vector<int>  todo(drives[start].begin(), drives[start].end());
            while (!todo.empty() && !loops) {
                const auto c = static_cast<std::size_t>(todo.back());
                todo.pop_back();
                if (c == start) {
                    loops = true;
                } else if (!seen[c] && moved[c]) {
                    seen[c] = 1;
                    todo.insert(todo.end(), drives[c].begin(), drives[c].end());
                }
            }
            if (!loops) {
                continue;
            }
            held[start] = 1;
            if (listed < 6) {
                names += (listed++ ? ", " : "") + m_channels[start].id;
            } else {
                ++more;
            }
        }
        if (listed == 0) {
            m_unreadable.push_back("the preset's dials did not settle: their values are left as they stand");
            return;
        }
        if (more > 0) {
            names += " and " + std::to_string(more) + " more";
        }
        m_unreadable.push_back("the preset's dials did not settle (a channel drives itself): " + names +
                               ": held at their own dials");
    }

    // Every reached channel with a meaningful value that was FOUND in a file: the caller loads each
    // and applies its deltas (a control has none); one that was not found is reported, and that is
    // all. In the walk's order — the dials first, as the scene lists
    // them — so the bake adds the same deltas in the same order from one run to the next.
    void emit(ResolvedShape& out) const {
        for (std::size_t i = 0; i < m_channels.size(); ++i) {
            const Channel& c = m_channels[i];
            const bool     negligible = std::abs(m_values[i]) < 1e-4;
            // What the walk KNOWS a channel to be — for the corrective scan's gates, ZERO
            // included: a switch the preset turns off must read 0 there, not its file's default.
            // A channel no file was found for is known only as far as the preset dials it or
            // something drives it away from zero (its own default is anybody's guess).
            if (c.modifier || c.dialed || (c.reached && !negligible)) {
                out.channelValues.emplace(c.id, static_cast<float>(m_values[i]));
            }
            if (!c.reached || negligible) {
                continue;
            }
            if (!c.modifier) {
                // Nothing was found to bake — and where no reference named a file, `url` is only a
                // guess: the file the reference STOOD in, whose own morph must not be taken for
                // this one's.
                out.missing.push_back(c.id + ": " + c.why);
                continue;
            }
            out.morphs.push_back({c.url, static_cast<float>(m_values[i]), c.id});
        }
        out.missing.insert(out.missing.end(), m_unreadable.begin(), m_unreadable.end());
    }

    const nlohmann::json& m_presetRoot;
    UriResolver&          m_resolver;
    const std::string&    m_presetDir;
    const FigureScope&    m_scope;
    std::size_t           m_cageVertexCount; ///< The figure's cage size; 0 = not known (no test).
    MorphNameIndex&       m_names;           ///< The figure's morph files by name (findByName).

    std::vector<Channel>                               m_channels;
    std::unordered_map<std::string, int>               m_index; ///< decoded id -> m_channels index
    std::deque<int>                                    m_queue; ///< reached, not yet walked
    std::vector<CompiledFormula>                       m_formulas;
    std::vector<std::string>                           m_unreadable; ///< formulas left out, for the report
    std::vector<std::shared_ptr<const FigureDocument>> m_documents; ///< keeps the walked files alive
    std::vector<double>                                m_values;
};

} // namespace

ResolvedShape resolveDialedMorphs(const nlohmann::json& presetRoot, UriResolver& resolver,
                                  const std::string& presetDir, const FigureScope& scope,
                                  std::size_t cageVertexCount, MorphNameIndex* names) {
    try {
        MorphNameIndex own(resolver, scope.assetFile); // (lists nothing unless it is asked)
        return Walk(presetRoot, resolver, presetDir, scope, cageVertexCount, names ? *names : own).run();
    } catch (const std::exception& e) {
        // Every read of the walk is a tolerant one (figureutils' stringOf / numberOf, formulaops),
        // so no file of any shape is known to get here. Should one: the base figure, and why —
        // never no figure at all for the sake of an optional shape.
        ResolvedShape none;
        none.missing.push_back(std::string("the preset's dials could not be evaluated (") + e.what() + ")");
        return none;
    }
}

} // namespace pose
