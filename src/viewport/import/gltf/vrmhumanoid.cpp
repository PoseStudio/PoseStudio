// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vrmhumanoid.cpp
 * @brief The VRM humanoid map and the avatar's spring-bone chains. See vrmhumanoid.h.
 */

#include "vrmhumanoid.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstring>
#include <utility>

namespace pose {
namespace gltf {

std::unordered_map<cgltf_size, std::string> vrmHumanoidMap(const cgltf_data* data, std::string& avatar) {
    std::unordered_map<cgltf_size, std::string> out;
    for (cgltf_size i = 0; i < data->data_extensions_count; ++i) {
        const cgltf_extension& ext = data->data_extensions[i];
        if (ext.name == nullptr || ext.data == nullptr) {
            continue;
        }
        const bool v1 = std::strcmp(ext.name, "VRMC_vrm") == 0;
        const bool v0 = std::strcmp(ext.name, "VRM") == 0;
        if (!v1 && !v0) {
            continue;
        }
        const nlohmann::json j = nlohmann::json::parse(ext.data, nullptr, false);
        if (j.is_discarded() || !j.is_object()) {
            continue;
        }
        avatar = v1 ? "VRM 1.0" : "VRM 0.x";
        if (const auto meta = j.find("meta"); meta != j.end() && meta->is_object()) {
            const auto title = meta->find(v1 ? "name" : "title");
            if (title != meta->end() && title->is_string() && !title->get<std::string>().empty()) {
                avatar += " \"" + title->get<std::string>() + "\"";
            }
        }
        // The map from VRM's bone names to the standard's. The thumb: VRM 1.0 names its joints
        // metacarpal / proximal / distal, VRM 0.x proximal / intermediate / distal — the same
        // three joints from the base.
        static const std::pair<const char*, const char*> kFixed[] = {
            {"hips", "hips"},         {"spine", "spine1"},     {"chest", "spine2"},     {"upperChest", "spine3"},
            {"neck", "neck1"},        {"head", "head"},        {"jaw", "jaw"},          {"leftEye", "eye_l"},
            {"rightEye", "eye_r"},    {"leftShoulder", "collar_l"}, {"rightShoulder", "collar_r"},
            {"leftUpperArm", "upper_arm_l"}, {"rightUpperArm", "upper_arm_r"}, {"leftLowerArm", "forearm_l"},
            {"rightLowerArm", "forearm_r"},  {"leftHand", "hand_l"},   {"rightHand", "hand_r"},
            {"leftUpperLeg", "thigh_l"},     {"rightUpperLeg", "thigh_r"}, {"leftLowerLeg", "shin_l"},
            {"rightLowerLeg", "shin_r"},     {"leftFoot", "foot_l"},   {"rightFoot", "foot_r"},
            {"leftToes", "ball_l"},          {"rightToes", "ball_r"},
        };
        static const std::pair<const char*, const char*> kDigits[] = {
            {"Thumb", "thumb"}, {"Index", "index"}, {"Middle", "middle"}, {"Ring", "ring"}, {"Little", "pinky"},
        };
        const auto standardFor = [&](const std::string& vrm) -> std::string {
            for (const auto& [from, to] : kFixed) {
                if (vrm == from) {
                    return to;
                }
            }
            const bool left = vrm.rfind("left", 0) == 0;
            const bool right = vrm.rfind("right", 0) == 0;
            if (!left && !right) {
                return std::string();
            }
            const std::string rest = vrm.substr(left ? 4 : 5);
            for (const auto& [from, to] : kDigits) {
                const std::string digit(from);
                if (rest.rfind(digit, 0) != 0) {
                    continue;
                }
                const std::string jointName = rest.substr(digit.size());
                int               joint = 0;
                if (digit == "Thumb" && v1) {
                    joint = jointName == "Metacarpal" ? 1 : jointName == "Proximal" ? 2 : jointName == "Distal" ? 3 : 0;
                } else {
                    joint = jointName == "Proximal" ? 1 : jointName == "Intermediate" ? 2 : jointName == "Distal" ? 3 : 0;
                }
                if (joint == 0) {
                    return std::string();
                }
                return std::string(to) + std::to_string(joint) + (left ? "_l" : "_r");
            }
            return std::string();
        };
        const auto humanoid = j.find("humanoid");
        if (humanoid == j.end() || !humanoid->is_object()) {
            continue;
        }
        const auto bones = humanoid->find("humanBones");
        if (bones == humanoid->end()) {
            continue;
        }
        const auto take = [&](const std::string& vrmName, const nlohmann::json& entry) {
            const auto node = entry.find("node");
            if (node == entry.end() || !node->is_number_integer()) {
                return;
            }
            const long long idx = node->get<long long>();
            const std::string standard = standardFor(vrmName);
            if (idx >= 0 && static_cast<cgltf_size>(idx) < data->nodes_count && !standard.empty()) {
                out.emplace(static_cast<cgltf_size>(idx), standard);
            }
        };
        if (bones->is_object()) {
            for (auto it = bones->begin(); it != bones->end(); ++it) {
                if (it.value().is_object()) {
                    take(it.key(), it.value());
                }
            }
        } else if (bones->is_array()) {
            for (const nlohmann::json& entry : *bones) {
                const auto name = entry.is_object() ? entry.find("bone") : entry.end();
                if (name != entry.end() && name->is_string()) {
                    take(name->get<std::string>(), entry);
                }
            }
        }
        break;
    }
    return out;
}

namespace {

/// At most this many chains, and this many nodes down one (a malformed file's loops and fans).
constexpr std::size_t kMostChains = 512;
constexpr int         kMostDepth = 64;

/// A number of @p entry's @p key, or @p fallback.
float numberOr(const nlohmann::json& entry, const char* key, float fallback) {
    const auto it = entry.find(key);
    return it != entry.end() && it->is_number() ? it->get<float>() : fallback;
}

/// The node index @p value names, or the node count when it names none.
cgltf_size nodeOf(const nlohmann::json& value, const cgltf_data* data) {
    if (!value.is_number_integer()) {
        return data->nodes_count;
    }
    const long long idx = value.get<long long>();
    return idx >= 0 && static_cast<cgltf_size>(idx) < data->nodes_count ? static_cast<cgltf_size>(idx) : data->nodes_count;
}

/// Every way down from node @p at to a leaf, each a chain of @p proto's settings, into @p out.
void waysDown(const cgltf_data* data, const cgltf_node* at, std::vector<cgltf_size>& path, const VrmSpringChain& proto,
              std::vector<VrmSpringChain>& out) {
    if (out.size() >= kMostChains) {
        return;
    }
    path.push_back(static_cast<cgltf_size>(at - data->nodes));
    if (at->children_count == 0 || static_cast<int>(path.size()) >= kMostDepth) {
        VrmSpringChain chain = proto;
        chain.nodes = path;
        out.push_back(std::move(chain));
    } else {
        for (cgltf_size c = 0; c < at->children_count; ++c) {
            waysDown(data, at->children[c], path, proto, out);
        }
    }
    path.pop_back();
}

} // namespace

std::vector<VrmSpringChain> vrmSpringChains(const cgltf_data* data) {
    std::vector<VrmSpringChain> out;
    for (cgltf_size i = 0; i < data->data_extensions_count; ++i) {
        const cgltf_extension& ext = data->data_extensions[i];
        if (ext.name == nullptr || ext.data == nullptr) {
            continue;
        }
        const bool v1 = std::strcmp(ext.name, "VRMC_springBone") == 0;
        const bool v0 = std::strcmp(ext.name, "VRM") == 0;
        if (!v1 && !v0) {
            continue;
        }
        const nlohmann::json j = nlohmann::json::parse(ext.data, nullptr, false);
        if (j.is_discarded() || !j.is_object()) {
            continue;
        }
        if (v1) {
            // VRM 1.0: each spring's joints, root first, as listed (the settings are per joint: the
            // root's stand for the chain's).
            const auto springs = j.find("springs");
            if (springs == j.end() || !springs->is_array()) {
                continue;
            }
            for (const nlohmann::json& spring : *springs) {
                const auto joints = spring.is_object() ? spring.find("joints") : spring.end();
                if (joints == spring.end() || !joints->is_array() || joints->empty() || out.size() >= kMostChains) {
                    continue;
                }
                VrmSpringChain chain;
                if (const auto name = spring.find("name"); name != spring.end() && name->is_string()) {
                    chain.name = name->get<std::string>();
                }
                const nlohmann::json& root = joints->front();
                if (root.is_object()) {
                    chain.stiffness = numberOr(root, "stiffness", chain.stiffness);
                    chain.gravity = numberOr(root, "gravityPower", chain.gravity);
                    chain.drag = numberOr(root, "dragForce", chain.drag);
                }
                for (const nlohmann::json& joint : *joints) {
                    const cgltf_size node = joint.is_object() && joint.contains("node") ? nodeOf(joint["node"], data) : data->nodes_count;
                    if (node >= data->nodes_count || static_cast<int>(chain.nodes.size()) >= kMostDepth) {
                        break;
                    }
                    chain.nodes.push_back(node);
                }
                if (!chain.nodes.empty()) {
                    out.push_back(std::move(chain));
                }
            }
        } else {
            // VRM 0.x: the groups' roots, each read down to every leaf. A root under another listed
            // root is that one's already.
            const auto secondary = j.find("secondaryAnimation");
            if (secondary == j.end() || !secondary->is_object()) {
                continue;
            }
            const auto groups = secondary->find("boneGroups");
            if (groups == secondary->end() || !groups->is_array()) {
                continue;
            }
            std::vector<char> listed(data->nodes_count, 0);
            for (const nlohmann::json& group : *groups) {
                const auto roots = group.is_object() ? group.find("bones") : group.end();
                if (roots != group.end() && roots->is_array()) {
                    for (const nlohmann::json& r : *roots) {
                        if (const cgltf_size node = nodeOf(r, data); node < data->nodes_count) {
                            listed[node] = 1;
                        }
                    }
                }
            }
            for (const nlohmann::json& group : *groups) {
                const auto roots = group.is_object() ? group.find("bones") : group.end();
                if (roots == group.end() || !roots->is_array()) {
                    continue;
                }
                VrmSpringChain proto;
                if (const auto comment = group.find("comment"); comment != group.end() && comment->is_string()) {
                    proto.name = comment->get<std::string>();
                }
                proto.stiffness = numberOr(group, "stiffiness", proto.stiffness); // (the format's own spelling)
                proto.gravity = numberOr(group, "gravityPower", proto.gravity);
                proto.drag = numberOr(group, "dragForce", proto.drag);
                for (const nlohmann::json& r : *roots) {
                    const cgltf_size node = nodeOf(r, data);
                    if (node >= data->nodes_count) {
                        continue;
                    }
                    bool under = false;
                    for (const cgltf_node* up = data->nodes[node].parent; up != nullptr && !under; up = up->parent) {
                        under = listed[static_cast<cgltf_size>(up - data->nodes)] != 0;
                    }
                    if (under) {
                        continue;
                    }
                    std::vector<cgltf_size> path;
                    waysDown(data, &data->nodes[node], path, proto, out);
                }
            }
        }
        break;
    }
    return out;
}

} // namespace gltf
} // namespace pose
