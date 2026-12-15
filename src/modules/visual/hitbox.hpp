// Original work: Copyright (c) 2026 RadiantByte (MIT). Thickness setting added by C2G.
#pragma once

#include "../Module.hpp"
#include <bedrocktools/sdk/Types.hpp>
#include <string>

class HitboxModule : public Module {
public:
    HitboxModule();
    ~HitboxModule() override;

    void onInit() override;
    void onEnable() override;
    void onDisable() override;
    void loadConfig(const nlohmann::json& j) override;
    void saveConfig(nlohmann::json& j) override;

    
    bool showEntities = true;
    bool showPlayers = true;
    bool showSelf = true;
    bool showEyeLine = true;
    bool showLookLine = true;
    float lookLineLength = 2.0f;
    float lineThickness = 1.0f;   // 1..8, drawn as parallel offset lines (C2G)

    
    uint32_t hitboxColor = 0xFFFFFFFF;   
    uint32_t eyeLineColor = 0xFFFF0000;  
    uint32_t lookLineColor = 0xFF0000FF;

    // Hitbox turns inRangeColor while the target is within inRangeDistance of you (C2G).
    // Key names share the "inRange" prefix so the menu groups them under the toggle.
    bool inRange = true;
    uint32_t inRangeColor = 0xFFFF0000;  // red
    float inRangeDistance = 3.0f;        // blocks, eye -> nearest point of the target's box
};
