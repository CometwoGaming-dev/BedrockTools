// Reach Visualization by C2G. Based on BedrockTools, (c) 2026 RadiantByte (MIT).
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
