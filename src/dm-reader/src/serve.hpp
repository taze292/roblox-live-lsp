#pragma once
#include "instance.hpp"
#include <string>
#include <vector>
#include <unordered_set>
#include <json.hpp>

namespace serve {

// Base64 encode
static std::string base64Encode(const std::vector<uint8_t>& data) {
    static const char kTable[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    result.reserve(((data.size() + 2) / 3) * 4);
    for (size_t i = 0; i < data.size(); i += 3) {
        uint32_t n = (data[i] << 16);
        if (i + 1 < data.size()) n |= (data[i+1] << 8);
        if (i + 2 < data.size()) n |= data[i+2];
        result += kTable[(n >> 18) & 0x3F];
        result += kTable[(n >> 12) & 0x3F];
        result += (i + 1 < data.size()) ? kTable[(n >> 6) & 0x3F] : '=';
        result += (i + 2 < data.size()) ? kTable[n & 0x3F] : '=';
    }
    return result;
}

// Same filter sets as sourcemap.hpp
static const std::unordered_set<std::string> kSkipChildrenServe = {
    "Terrain", "CoreGui", "CorePackages", "PluginDebugService", "RobloxPluginGuiService", "NetworkClient", "PhysicsService", "Selection"
};

static const std::unordered_set<std::string> kSkipEmptyLeafServe = {
    "Part", "MeshPart", "WedgePart", "CornerWedgePart", "TrussPart",
    "Attachment", "Weld", "WeldConstraint", "Motor6D", "Snap", "Rotate", "RotateP", "RotateV", "Motor",
    "Decal", "Texture", "SpecialMesh", "BlockMesh", "CylinderMesh", "FileMesh",
    "ParticleEmitter", "Sparkles", "Smoke", "Fire", "Trail", "Beam",
    "PointLight", "SpotLight", "SurfaceLight",
    "TouchTransmitter", "ClickDetector", "ProximityPrompt",
    "VectorForce", "AlignPosition", "AlignOrientation", "LinearVelocity", "Torque", "AngularVelocity",
    "PlaneConstraint", "PrismaticConstraint", "RopeConstraint", "RodConstraint", "SpringConstraint", "UniversalConstraint", "HingeConstraint", "BallSocketConstraint", "CylindricalConstraint",
    "Highlight", "HumanoidDescription", "WrapTarget", "WrapLayer", "SurfaceAppearance",
    "BloomEffect", "BlurEffect", "ColorCorrectionEffect", "DepthOfFieldEffect", "SunRaysEffect", "Atmosphere", "Sky"
};

// Forward declare
static nlohmann::json build_serve_node(const RBXInstance& inst, const std::string& nameOverride = "");

static void add_children(nlohmann::json& childrenArr, const RBXInstance& inst) {
    auto children = inst.GetChildren();
    std::unordered_set<std::string> seenNames;
    for (const auto& child : children) {
        std::string childName = child.Name();
        std::string childClass = child.ClassName();
        // Skip empty leaf classes (same as sourcemap.hpp)
        if (child.GetChildren().empty() && kSkipEmptyLeafServe.count(childClass)) continue;
        // Skip duplicate sibling names for leaf nodes
        if (child.GetChildren().empty() && seenNames.count(childName)) continue;
        seenNames.insert(childName);
        childrenArr.push_back(build_serve_node(child));
    }
}

static nlohmann::json build_serve_node(const RBXInstance& inst, const std::string& nameOverride) {
    std::string name = nameOverride.empty() ? inst.Name() : nameOverride;
    std::string className = inst.ClassName();
    
    nlohmann::json node;
    node["Name"] = name;
    node["ClassName"] = className;
    
    // Include base64 bytecode for ModuleScripts
    if (className == "ModuleScript" && !inst.is_under_core_gui_or_packages()) {
        try {
            auto raw = inst.RawBytecode();
            if (!raw.empty()) {
                node["Bytecode"] = base64Encode(raw);
            }
        } catch (...) {}
    }
    
    // Children
    node["Children"] = nlohmann::json::array();
    
    if (className == "Players") {
        // Add real children
        add_children(node["Children"], inst);
        // Add LocalPlayer alias
        try {
            std::uintptr_t lpAddr = inst.proc->read_ptr(inst.addr + offset("Player", "LocalPlayer"));
            if (lpAddr) {
                RBXInstance lp{lpAddr, inst.proc};
                node["Children"].push_back(build_serve_node(lp, "LocalPlayer"));
            }
        } catch (...) {}
    } else if (className == "Player") {
        // Add real children
        add_children(node["Children"], inst);
        // Add Character alias
        try {
            std::uintptr_t charAddr = inst.proc->read_ptr(inst.addr + offset("Player", "ModelInstance"));
            if (charAddr) {
                RBXInstance character{charAddr, inst.proc};
                node["Children"].push_back(build_serve_node(character, "Character"));
            }
        } catch (...) {}
    } else if (!kSkipChildrenServe.count(className)) {
        add_children(node["Children"], inst);
    }
    
    return node;
}

// Public entry point
inline nlohmann::json build_serve_tree(const RBXInstance& datamodel) {
    return build_serve_node(datamodel, "game");
}

} // namespace serve
