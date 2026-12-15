#pragma once

#include "../Module.hpp"
#include <bedrocktools/events/GameModeActionEvent.hpp>
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

// PvP Training Dummy Stats (C2G build). Read-only: observes attacks and swings, draws a HUD.
// It never cancels an event and never writes to the game, so combat is untouched.
class PvPDummyStats : public Module {
public:
    PvPDummyStats();
    ~PvPDummyStats() override;

    void onInit() override;
    void onEnable() override;
    void onDisable() override;
    void onFrame() override;
    bool onMenuConfigChanged(std::string_view key, std::string_view value) override;
    void loadConfig(const nlohmann::json& j) override;
    void saveConfig(nlohmann::json& j) override;

    // Called from game hooks / events.
    void onAttack(void* target);
    void onSwing();
    void onHurt();
    void onGameAction(bedrocktools::events::GameModeAction action);
    void setSwingHooked(bool v) { m_swingHooked = v; }

    void resetStats();
    void resetSettings();

private:
    struct Settings {
        bool showStatsPanel = true;
        bool showAccuracyGraph = true;
        bool showHitNotifications = true;
        float panelScale = 1.0f;
        float backgroundOpacity = 0.78f;
        float graphHeight = 72.0f;
        int notificationTimeMs = 1500;
        bool notificationBelowPanel = false;
        bool notificationSlideFade = true;
        bool notificationPop = false;
        std::string backgroundColor = "#0D0B14";
        std::string borderColor = "#B14DFF";
        std::string headingColor = "#C77DFF";
        std::string textColor = "#FFFFFF";
        std::string hitColor = "#38E54D";
        std::string missColor = "#FF4D6D";
        std::string accuracyColor = "#FFD60A";
        std::string graphLineColor = "#B14DFF";
        std::string graphPointColor = "#E0AAFF";
        float hudPosX = -1.0f;
        float hudPosY = -1.0f;
        bool isHudModule = true;
    };

    struct Notification { std::string text; std::uint32_t color; std::int64_t startMs; };
    struct PendingSwing { std::int64_t t; bool duringDestroy; };

    struct Snap {
        bool sessionActive = false;
        bool hitsOk = true;
        bool missOk = false;
        std::uint64_t hits = 0, misses = 0, maxCombo = 0;
        std::int64_t elapsedSec = 0;
        std::string targetName;
        std::vector<float> timeline;
        std::int64_t lastSampleMs = 0;
        float prevLast = 0.0f;
    };

    void refreshColors();
    void ensureSessionLocked(std::int64_t now);
    void resolveSwingsLocked(std::int64_t now);
    void sampleLocked(std::int64_t now);
    void notifyLocked(const std::string& text, std::uint32_t color, std::int64_t now);
    bool missesAvailableLocked() const;

    Settings m_s;
    std::uint32_t m_col[9] = {};   // bg, border, heading, text, hit, miss, accuracy, graphLine, graphPoint
    bool m_swingHooked = false;

    mutable std::mutex m_mutex;
    std::uint64_t m_hits = 0, m_misses = 0, m_combo = 0, m_maxCombo = 0;
    std::uint64_t m_swingsObserved = 0;
    bool m_sessionActive = false;
    std::int64_t m_sessionStartMs = 0, m_sessionEndMs = 0, m_lastActivityMs = 0, m_lastHitMs = 0;
    bool m_destroying = false;
    std::deque<PendingSwing> m_pending;
    std::deque<std::int64_t> m_attackTimes, m_actionTimes;
    std::vector<float> m_timeline;
    std::int64_t m_lastSampleMs = 0;
    float m_prevLast = 0.0f;
    std::string m_targetName;
    std::deque<Notification> m_notifs;

    // Render-thread only.
    float m_dispAcc = 0.0f;
    std::int64_t m_lastFrameMs = 0;
};
