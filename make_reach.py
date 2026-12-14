#!/usr/bin/env python3
"""Turns a copy of BedrockTools (hitbox-2670) into Reach Visualization by C2G.
Run once from the repo root. BedrockTools (c) 2026 RadiantByte, MIT."""
from pathlib import Path

HPP = r'''// Reach Visualization by C2G. Based on BedrockTools, (c) 2026 RadiantByte (MIT).
#pragma once
#include "../Module.hpp"
#include <string>

class ReachModule : public Module {
public:
    ReachModule();
    void onInit() override;
    void onEnable() override;
    void loadConfig(const nlohmann::json& j) override;
    void saveConfig(nlohmann::json& j) override;

    float radius = 3.0f;         // blocks
    float lineThickness = 4.0f;  // 1..20
    float opacity = 0.8f;        // 0..1
    std::string circleColor = "#FFFFFFFF";
    std::string inRangeColor = "#FFFF0000";
};
'''

CPP = r'''// Reach Visualization by C2G. Based on BedrockTools, (c) 2026 RadiantByte (MIT).
// Visual only: reads positions and draws lines. It writes nothing to the game.
#include "reach.hpp"
#include "core/RenderState.hpp"
#include "core/WorldRenderPass.hpp"
#include "sdk/world/NearbyActors.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/memory/Signatures.hpp>
#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/sdk/Offsets.hpp>
#include <bedrocktools/sdk/Types.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace off = bedrocktools::sdk::offsets;
using bedrocktools::sdk::Vec3;
using Clock = std::chrono::steady_clock;

namespace {
using TessBegin  = void (*)(void*, void*, int, int, int);
using TessColor  = void (*)(void*, float, float, float, float);
using TessVertex = void (*)(void*, float, float, float);
using RenderMesh = void (*)(void*, void*, void*, char*);
using ActorFlag  = bool (*)(void*);

ReachModule* g_mod = nullptr;
TessBegin s_begin; TessColor s_color; TessVertex s_vertex; RenderMesh s_render;
ActorFlag s_isPlayer, s_isInvisible;
void* g_player = nullptr;
Vec3 g_prev{}, g_curr{};
Clock::time_point g_tickTime;

// Feet position: bottom centre of the actor's bounding box.
bool feetOf(void* actor, Vec3& out) {
    const auto base = reinterpret_cast<std::uintptr_t>(actor) + off::Actor::mStateVectorComponent;
    if (!*reinterpret_cast<std::uintptr_t*>(base)) return false;
    const auto shape = *reinterpret_cast<std::uintptr_t*>(base + off::BuiltInActorComponents::mAABBShapeComponent);
    if (!shape) return false;
    struct Box { Vec3 min, max; };
    const Box b = *reinterpret_cast<Box*>(shape + off::AABBShapeComponent::mAABB);
    if (!std::isfinite(b.min.x) || !std::isfinite(b.min.y) || !std::isfinite(b.min.z) || b.max.y <= b.min.y)
        return false;
    out = {(b.min.x + b.max.x) * 0.5f, b.min.y, (b.min.z + b.max.z) * 0.5f};
    return true;
}

void onTick(void* player) {
    if (!g_mod || !g_mod->enabled) return;
    Vec3 feet{};
    if (!feetOf(player, feet)) return;
    g_prev = player == g_player ? g_curr : feet;
    g_curr = feet;
    g_player = player;
    g_tickTime = Clock::now();
}

// True when a visible player is within range and in front of you.
bool targetInRange(const Vec3& me, float radius) {
    if (!s_isPlayer || !s_isInvisible) return false;
    const auto rot = *reinterpret_cast<std::uintptr_t*>(
        reinterpret_cast<std::uintptr_t>(g_player) + off::Actor::mActorRotationComponent);
    if (!rot) return false;
    const float yaw = reinterpret_cast<bedrocktools::sdk::Vec2*>(rot)->y * 3.14159265f / 180.0f;
    const bedrocktools::sdk::NearbyActors nearby{
        static_cast<bedrocktools::sdk::Actor*>(g_player), {10.0f, 4.0f, 10.0f}, 0x100};
    for (const auto& entry : nearby.entries()) {
        auto* actor = entry.actor;
        if (!actor || static_cast<void*>(actor) == g_player) continue;
        if (!s_isPlayer(actor) || s_isInvisible(actor)) continue;
        Vec3 feet{};
        if (!feetOf(actor, feet)) continue;
        const float dx = feet.x - me.x, dz = feet.z - me.z, dist = std::hypot(dx, dz);
        const float ahead = -dx * std::sin(yaw) + dz * std::cos(yaw);
        if (dist <= radius && std::fabs(feet.y - me.y) <= 2.0f && ahead > dist * 0.6f) return true;
    }
    return false;
}

void draw(void* level, void* screen) {
    if (!g_mod || !g_mod->enabled || !g_player || !screen) return;
    if (!s_begin || !s_color || !s_vertex || !s_render) return;
    // No tick for a while means we left the world: the player pointer is stale.
    const float age = std::chrono::duration<float>(Clock::now() - g_tickTime).count();
    if (age > 0.25f) return;
    void* tess = *reinterpret_cast<void**>(
        reinterpret_cast<std::uintptr_t>(screen) + off::ScreenContext::mTessellator);
    const auto lrp = *reinterpret_cast<std::uintptr_t*>(
        reinterpret_cast<std::uintptr_t>(level) + off::LevelRenderer::mLevelRendererPlayer);
    if (!tess || !lrp) return;
    const float* cam = reinterpret_cast<float*>(lrp + off::LevelRendererPlayer::mCamPos);
    auto* material = bedrocktools::core::selectionBoxMaterial(reinterpret_cast<void*>(lrp));
    if (!material) return;
    bedrocktools::core::ScopedShaderColor shader(screen);
    if (!shader) return;

    // Blend between the last two ticks (20 per second) so the circle moves smoothly.
    const float t = std::min(age / 0.05f, 1.0f);
    const Vec3 me{g_prev.x + (g_curr.x - g_prev.x) * t, g_prev.y + (g_curr.y - g_prev.y) * t,
                  g_prev.z + (g_curr.z - g_prev.z) * t};

    const std::string& hex = targetInRange(me, g_mod->radius) ? g_mod->inRangeColor : g_mod->circleColor;
    const auto rgb = std::strtoul(hex.c_str() + 1, nullptr, 16);

    constexpr int kSegments = 72;
    const int rings = std::clamp(static_cast<int>(g_mod->lineThickness * 1.5f), 1, 30);
    for (int r = 0; r < rings; ++r) {
        const float radius = g_mod->radius + (r - (rings - 1) * 0.5f) * 0.007f;
        s_begin(tess, nullptr, 4, kSegments * 2, 0);
        s_color(tess, ((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f,
                (rgb & 0xFF) / 255.0f, g_mod->opacity);
        for (int i = 0; i < kSegments * 2; ++i) {
            const float a = ((i + 1) / 2) * 6.2831853f / kSegments;
            s_vertex(tess, me.x + radius * std::cos(a) - cam[0], me.y + 0.02f - cam[1],
                     me.z + radius * std::sin(a) - cam[2]);
        }
        alignas(8) char meshData[off::OverlayMesh::RenderMeshDataSize]{};
        s_render(screen, tess, material, meshData);
    }
}

template <class T> T find(bedrocktools::memory::SignatureId id) {
    return reinterpret_cast<T>(bedrocktools::memory::resolve(id));
}
} // namespace

ReachModule::ReachModule() : Module("Reach", "Range circle by C2G. Does not change reach.") {
    showInMenu = true;
    g_mod = this;
}

void ReachModule::onInit() {
    using Id = bedrocktools::memory::SignatureId;
    s_begin = find<TessBegin>(Id::TessellatorBegin);
    s_color = find<TessColor>(Id::TessellatorColor);
    s_vertex = find<TessVertex>(Id::TessellatorVertex);
    s_render = find<RenderMesh>(Id::MeshHelpersRenderMeshImmediately2);
    s_isPlayer = find<ActorFlag>(Id::ActorIsPlayer);
    s_isInvisible = find<ActorFlag>(Id::ActorIsInvisible);
    bedrocktools::sdk::NearbyActors::initialize();
    bedrocktools::events::bus().subscribe<bedrocktools::events::LocalPlayerTickEvent>(
        [](auto& event) { onTick(event.player); });
}

void ReachModule::onEnable() {
    g_player = nullptr;
    bedrocktools::core::worldrender::subscribe(bedrocktools::core::worldrender::Phase::After, draw);
}

void ReachModule::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    radius = std::clamp(j.value("radius", radius), 0.5f, 8.0f);
    lineThickness = std::clamp(j.value("lineThickness", lineThickness), 1.0f, 20.0f);
    opacity = std::clamp(j.value("opacity", opacity), 0.05f, 1.0f);
    circleColor = j.value("circleColor", circleColor);
    inRangeColor = j.value("inRangeColor", inRangeColor);
}

void ReachModule::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    j["radius"] = radius;
    j["lineThickness"] = lineThickness;
    j["opacity"] = opacity;
    j["circleColor"] = circleColor;
    j["inRangeColor"] = inRangeColor;
}
'''

def sub(path, old, new):
    p = Path(path)
    text = p.read_text(encoding="utf-8")
    if old not in text:
        raise SystemExit(f"{path}: expected text not found: {old}")
    p.write_text(text.replace(old, new), encoding="utf-8")

visual = Path("src/modules/visual")
(visual / "reach.hpp").write_text(HPP, encoding="utf-8")
(visual / "reach.cpp").write_text(CPP, encoding="utf-8")
for name in ("hitbox.hpp", "hitbox.cpp"):
    (visual / name).unlink()

reg = "src/modules/ModuleRegistry.cpp"
sub(reg, '"visual/hitbox.hpp"', '"visual/reach.hpp"')
sub(reg, "emplace<HitboxModule>", "emplace<ReachModule>")
menu = "src/launcher/ModuleMenu.cpp"
sub(menu, '"hitboxviz."', '"reachvis."')
sub(menu, '"Hitbox Visualization"', '"Reach Visualization"')
sub(menu, '"HitboxViz"', '"ReachVisualization"')
sub(menu, '} else if (kLower.find("range") != std::string::npos) {',
    '} else if (kLower == "radius") {\n                    minVal = 0.5f;\n'
    '                    maxVal = 8.0f;\n'
    '                } else if (kLower.find("range") != std::string::npos) {')
ver = "include/bedrocktools/Version.hpp"
sub(ver, '"HitboxVisualization"', '"ReachVisualization"')
sub(ver, "Hitbox visualization", "Reach visualization")
for path in (ver, "xmake.lua", "scripts/package_mcmod.py"):
    sub(path, "HitboxViz", "ReachVisualization")
print("Converted to Reach Visualization")
