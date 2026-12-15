#include "pvpdummystats.hpp"
#include "modules/ModuleRegistry.hpp"
#include "core/memory/Hooks.hpp"
#include <bedrocktools/events/EventBus.hpp>
#include <bedrocktools/memory/Signatures.hpp>
#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/sdk/world/Actor.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace ev = bedrocktools::events;

namespace {
using DC = PLModMenu_DrawCommand;
using SwingFn = void* (*)(void*, void*, void*, void*, void*, void*, void*, void*);

PvPDummyStats* g_mod = nullptr;
std::atomic<void*> g_player{nullptr};
std::atomic<std::int64_t> g_lastTickMs{0};
bool (*s_isPlayer)(void*) = nullptr;
SwingFn s_swingOrig = nullptr;

constexpr std::int64_t kMissWindowMs = 250;   // a swing with no attack/action this close is a miss
constexpr std::int64_t kHitDebounceMs = 40;   // ignore duplicate attack callbacks from one click
constexpr std::int64_t kIdleEndMs = 15000;    // session ends after this much combat inactivity
constexpr std::size_t kMaxPoints = 40;

std::int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::uint32_t parseRgb(const std::string& s, std::uint32_t fallback) {
    if (s.size() < 7 || s[0] != '#') return fallback;
    return static_cast<std::uint32_t>(std::strtoul(s.c_str() + 1, nullptr, 16)) & 0xFFFFFF;
}

std::uint32_t argb(std::uint32_t rgb, float alpha) {
    const auto a = static_cast<std::uint32_t>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f);
    return (a << 24) | (rgb & 0xFFFFFF);
}

float textWidth(const std::string& text, float size) {
    float w = 0;
    for (char c : text) {
        if (c == 'i' || c == 'l' || c == '1' || c == ':' || c == '.' || c == ' ' || c == '!') w += size * 0.3f;
        else if (c == 'm' || c == 'w' || c == 'M' || c == 'W') w += size * 0.8f;
        else w += size * 0.58f;
    }
    return w;
}

template <class T> void rd(const nlohmann::json& j, const char* k, T& v) {
    try { if (j.contains(k)) v = j[k].template get<T>(); } catch (...) {}
}

bool nearAny(const std::deque<std::int64_t>& dq, std::int64_t t) {
    for (auto x : dq) if (std::llabs(x - t) <= kMissWindowMs) return true;
    return false;
}

void* swingDetour(void* a0, void* a1, void* a2, void* a3, void* a4, void* a5, void* a6, void* a7) {
    void* r = s_swingOrig ? s_swingOrig(a0, a1, a2, a3, a4, a5, a6, a7) : nullptr;
    if (g_mod && g_mod->enabled && a0 && a0 == g_player.load()) g_mod->onSwing();
    return r;
}
} // namespace

PvPDummyStats::PvPDummyStats()
    : Module("PvP Training Dummy Stats", "Tracks hits, misses, accuracy and combos. Visual only.") {
    g_mod = this;
    refreshColors();
}

PvPDummyStats::~PvPDummyStats() {
    if (g_mod == this) g_mod = nullptr;
}

void PvPDummyStats::refreshColors() {
    m_col[0] = parseRgb(m_s.backgroundColor, 0x0D0B14);
    m_col[1] = parseRgb(m_s.borderColor, 0xB14DFF);
    m_col[2] = parseRgb(m_s.headingColor, 0xC77DFF);
    m_col[3] = parseRgb(m_s.textColor, 0xFFFFFF);
    m_col[4] = parseRgb(m_s.hitColor, 0x38E54D);
    m_col[5] = parseRgb(m_s.missColor, 0xFF4D6D);
    m_col[6] = parseRgb(m_s.accuracyColor, 0xFFD60A);
    m_col[7] = parseRgb(m_s.graphLineColor, 0xB14DFF);
    m_col[8] = parseRgb(m_s.graphPointColor, 0xE0AAFF);
}

void PvPDummyStats::onInit() {
    using Id = bedrocktools::memory::SignatureId;
    s_isPlayer = reinterpret_cast<bool (*)(void*)>(bedrocktools::memory::resolve(Id::ActorIsPlayer));

    // Observer only: we never call event.cancel().
    ev::bus().subscribe<ev::LocalPlayerTickEvent>([](auto& e) {
        if (!e.player) return;
        g_player.store(e.player);
        g_lastTickMs.store(nowMs());
        if (g_mod && g_mod->enabled) {
            static int lastHurt = 0;
            const int ht = e.player->hurtTime();
            if (ht > 0 && lastHurt == 0) g_mod->onHurt();
            lastHurt = ht;
        }
    });
    ev::bus().subscribe<ev::AttackEvent>([](auto& e) {
        if (g_mod && g_mod->enabled) g_mod->onAttack(e.target);
    });
    ev::bus().subscribe<ev::GameModeActionEvent>([](auto& e) {
        if (g_mod && g_mod->enabled) g_mod->onGameAction(e.action);
    });

    // Misses need a swing signal. If the signature doesn't resolve, misses stay "Unavailable".
    const auto swing = bedrocktools::memory::resolve(Id::LocalPlayerSwing);
    if (swing != 0 && bedrocktools::hooks::install(reinterpret_cast<void*>(swing),
            reinterpret_cast<void*>(swingDetour), reinterpret_cast<void**>(&s_swingOrig))) {
        m_swingHooked = true;
    }
}

void PvPDummyStats::onEnable() {}

void PvPDummyStats::onDisable() {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_pending.clear();
    m_destroying = false;
    m_sessionActive = false;
    m_notifs.clear();
}

bool PvPDummyStats::missesAvailableLocked() const {
    if (!m_swingHooked) return false;
    // Swing hook installed but never matched the local player: don't show fake 100% accuracy.
    if (m_hits >= 3 && m_swingsObserved == 0) return false;
    return true;
}

void PvPDummyStats::ensureSessionLocked(std::int64_t now) {
    if (!m_sessionActive) {
        m_sessionActive = true;
        m_sessionStartMs = now;
        notifyLocked("Practice Session Started", m_col[2], now);
    }
    m_lastActivityMs = now;
}

void PvPDummyStats::notifyLocked(const std::string& text, std::uint32_t color, std::int64_t now) {
    m_notifs.push_back({text, color, now});
    while (m_notifs.size() > 6) m_notifs.pop_front();
}

void PvPDummyStats::sampleLocked(std::int64_t now) {
    if (!missesAvailableLocked()) return;
    const auto total = m_hits + m_misses;
    if (total == 0) return;
    const float acc = 100.0f * static_cast<float>(m_hits) / static_cast<float>(total);
    m_prevLast = m_timeline.empty() ? acc : m_timeline.back();
    m_timeline.push_back(acc);
    if (m_timeline.size() > kMaxPoints) m_timeline.erase(m_timeline.begin());
    m_lastSampleMs = now;
}

void PvPDummyStats::onAttack(void* targetPtr) {
    auto* target = static_cast<bedrocktools::sdk::Actor*>(targetPtr);
    if (!target) return;
    std::string name;
    if (s_isPlayer && s_isPlayer(target)) name = static_cast<bedrocktools::sdk::Player*>(target)->name();

    const auto now = nowMs();
    std::lock_guard<std::mutex> lk(m_mutex);
    if (now - m_lastHitMs < kHitDebounceMs) return;
    m_lastHitMs = now;
    m_attackTimes.push_back(now);
    ensureSessionLocked(now);
    if (!name.empty()) m_targetName = name;

    ++m_hits;
    ++m_combo;
    if (m_s.showHitNotifications) notifyLocked("Hit Registered!", m_col[4], now);
    if (m_combo > m_maxCombo) {
        m_maxCombo = m_combo;
        if (m_maxCombo >= 3 && m_s.showHitNotifications)
            notifyLocked("New Combo Record: " + std::to_string(m_maxCombo) + "x", m_col[6], now);
    }
    sampleLocked(now);
}

void PvPDummyStats::onSwing() {
    const auto now = nowMs();
    std::lock_guard<std::mutex> lk(m_mutex);
    ++m_swingsObserved;
    m_pending.push_back({now, m_destroying});
    while (m_pending.size() > 16) m_pending.pop_front();
}

void PvPDummyStats::onHurt() {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_combo = 0;
}

void PvPDummyStats::onGameAction(bedrocktools::events::GameModeAction action) {
    using A = bedrocktools::events::GameModeAction;
    const auto now = nowMs();
    std::lock_guard<std::mutex> lk(m_mutex);
    if (action == A::StartDestroyBlock) m_destroying = true;
    else if (action == A::StopDestroyBlock) m_destroying = false;
    // Any non-attack action (mining, placing, using items) explains a nearby swing: not a miss.
    m_actionTimes.push_back(now);
    while (m_actionTimes.size() > 64) m_actionTimes.pop_front();
}

void PvPDummyStats::resolveSwingsLocked(std::int64_t now) {
    while (!m_pending.empty() && now - m_pending.front().t >= kMissWindowMs) {
        const auto sw = m_pending.front();
        m_pending.pop_front();
        if (sw.duringDestroy) continue;
        if (nearAny(m_attackTimes, sw.t) || nearAny(m_actionTimes, sw.t)) continue;
        ++m_misses;
        m_combo = 0;
        ensureSessionLocked(now);
        sampleLocked(now);
    }
    while (!m_attackTimes.empty() && now - m_attackTimes.front() > 2000) m_attackTimes.pop_front();
    while (!m_actionTimes.empty() && now - m_actionTimes.front() > 2000) m_actionTimes.pop_front();
    while (m_attackTimes.size() > 64) m_attackTimes.pop_front();
}

void PvPDummyStats::resetStats() {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_hits = m_misses = m_combo = m_maxCombo = m_swingsObserved = 0;
    m_sessionActive = false;
    m_sessionStartMs = m_sessionEndMs = 0;
    m_pending.clear();
    m_attackTimes.clear();
    m_actionTimes.clear();
    m_timeline.clear();
    m_targetName.clear();
    m_notifs.clear();
    m_dispAcc = 0.0f;
}

void PvPDummyStats::resetSettings() {
    m_s = Settings{};
    refreshColors();
}

bool PvPDummyStats::onMenuConfigChanged(std::string_view key, std::string_view value) {
    if (key == "resetStatsButton") {
        if (value != "false") resetStats();
        return true;
    }
    if (key == "resetSettingsButton") {
        if (value != "false") resetSettings();
        return true;
    }
    return false;
}

void PvPDummyStats::onFrame() {
    if (!enabled) return;
    const auto now = nowMs();
    if (now - g_lastTickMs.load() > 500) return;   // not in a world

    Snap sn;
    std::vector<Notification> notifs;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        resolveSwingsLocked(now);
        if (m_sessionActive && now - m_lastActivityMs >= kIdleEndMs) {
            m_sessionActive = false;
            m_sessionEndMs = m_lastActivityMs;
            if (m_s.showHitNotifications) notifyLocked("Practice Session Ended", m_col[2], now);
        }
        while (!m_notifs.empty() && now - m_notifs.front().startMs > m_s.notificationTimeMs) m_notifs.pop_front();
        sn.sessionActive = m_sessionActive;
        sn.missOk = missesAvailableLocked();
        sn.hits = m_hits;
        sn.misses = m_misses;
        sn.maxCombo = m_maxCombo;
        sn.targetName = m_targetName;
        sn.timeline = m_timeline;
        sn.lastSampleMs = m_lastSampleMs;
        sn.prevLast = m_prevLast;
        const auto end = m_sessionActive ? now : m_sessionEndMs;
        sn.elapsedSec = m_sessionStartMs > 0 && end >= m_sessionStartMs ? (end - m_sessionStartMs) / 1000 : 0;
        notifs.assign(m_notifs.begin(), m_notifs.end());
    }

    const Settings& st = m_s;
    const float s = st.panelScale;
    if (m_s.hudPosX < 0.f) m_s.hudPosX = 20.f;
    if (m_s.hudPosY < 0.f) m_s.hudPosY = 120.f;
    const float px = st.hudPosX, py = st.hudPosY;

    std::vector<DC> cmds;
    cmds.reserve(96);
    std::deque<std::string> texts;   // stable storage for text pointers

    auto rect = [&](float x, float y, float w, float h, std::uint32_t c) {
        DC d = {};
        d.type = PL_DRAW_RECT_FILLED;
        d.x = x; d.y = y; d.w = w; d.h = h; d.color = c;
        cmds.push_back(d);
    };
    auto text = [&](float x, float y, float size, std::uint32_t c, const std::string& t) {
        texts.push_back(t);
        DC d = {};
        d.type = PL_DRAW_TEXT;
        d.x = x; d.y = y; d.w = textWidth(t, size); d.h = size + 4.0f;
        d.color = c; d.size = size; d.text = texts.back().c_str();
        cmds.push_back(d);
    };
    auto line = [&](float x1, float y1, float x2, float y2, float th, std::uint32_t c) {
        DC d = {};
        d.type = PL_DRAW_LINE;
        d.x = x1; d.y = y1; d.w = x2 - x1; d.h = y2 - y1; d.size = th; d.color = c;
        cmds.push_back(d);
    };
    auto dot = [&](float x, float y, float r, std::uint32_t c) {
        DC d = {};
        d.type = PL_DRAW_CIRCLE_FILLED;
        d.x = x; d.y = y; d.size = r; d.color = c;
        cmds.push_back(d);
    };
    auto border = [&](float x, float y, float w, float h, float th, std::uint32_t c) {
        rect(x, y, w, th, c);
        rect(x, y + h - th, w, th, c);
        rect(x, y, th, h, c);
        rect(x + w - th, y, th, h, c);
    };

    // Smooth accuracy value.
    float acc = -1.0f;
    const auto total = sn.hits + sn.misses;
    if (sn.missOk && total > 0) acc = 100.0f * static_cast<float>(sn.hits) / static_cast<float>(total);
    const float dt = m_lastFrameMs ? std::clamp((now - m_lastFrameMs) / 1000.0f, 0.0f, 0.1f) : 0.0f;
    m_lastFrameMs = now;
    if (acc >= 0.0f) m_dispAcc += (acc - m_dispAcc) * std::min(1.0f, dt * 8.0f);

    // ---- Stats panel ----
    float panelH = 0.0f;
    if (st.showStatsPanel) {
        const float pad = 8.0f * s, rowH = 20.0f * s, font = 14.0f * s, titleH = 26.0f * s;
        const bool graph = st.showAccuracyGraph;
        const float graphH = st.graphHeight * s;
        const float w = 230.0f * s;
        panelH = pad + titleH + 5 * rowH + 18.0f * s + (graph ? (20.0f * s + graphH + 14.0f * s) : 0.0f) + pad;

        rect(px, py, w, panelH, argb(m_col[0], st.backgroundOpacity));
        border(px - 1.5f * s, py - 1.5f * s, w + 3.0f * s, panelH + 3.0f * s, 3.0f * s, argb(m_col[1], 0.25f));
        border(px, py, w, panelH, 1.5f * s, argb(m_col[1], 1.0f));

        text(px + pad, py + pad, 16.0f * s, argb(m_col[2], 1.0f), "Training Dummy Stats");
        rect(px + pad, py + pad + titleH - 4.0f * s, w - 2 * pad, 1.0f * s, argb(m_col[1], 0.6f));

        const float vx = px + pad + 112.0f * s;
        float ry = py + pad + titleH;
        const auto textCol = argb(m_col[3], 1.0f);
        const auto dim = argb(0x9A9AA6, 1.0f);
        auto row = [&](const char* label, const std::string& value, std::uint32_t vcol) {
            text(px + pad, ry, font, textCol, label);
            text(vx, ry, font, vcol, value);
            ry += rowH;
        };

        row("Hits:", std::to_string(sn.hits), argb(m_col[4], 1.0f));
        row("Misses:", sn.missOk ? std::to_string(sn.misses) : "Unavailable", sn.missOk ? argb(m_col[5], 1.0f) : dim);
        char buf[32];
        std::string accText = "--";
        if (!sn.missOk) accText = "Unavailable";
        else if (acc >= 0.0f) { std::snprintf(buf, sizeof(buf), "%.1f%%", m_dispAcc); accText = buf; }
        row("Accuracy:", accText, sn.missOk ? argb(m_col[6], 1.0f) : dim);
        row("Max Combo:", std::to_string(sn.maxCombo), textCol);
        std::snprintf(buf, sizeof(buf), "%02lld:%02lld", static_cast<long long>(sn.elapsedSec / 60), static_cast<long long>(sn.elapsedSec % 60));
        row("Session Time:", buf, textCol);

        const std::string target = sn.targetName.empty() ? "Target: Unavailable" : "Target: " + sn.targetName;
        text(px + pad, ry, font * 0.85f, dim, target);
        ry += 18.0f * s;

        if (graph) {
            text(px + pad, ry, font * 0.9f, textCol, "Accuracy Graph");
            ry += 20.0f * s;
            const float gx = px + pad + 30.0f * s, gy = ry, gw = w - 2 * pad - 30.0f * s, gh = graphH;
            const auto grid = argb(m_col[3], 0.15f);
            for (int i = 0; i < 3; ++i) {
                const float yy = gy + gh * (i / 2.0f);
                rect(gx, yy, gw, 1.0f * s, grid);
                static const char* lbl[3] = {"100%", "50%", "0%"};
                text(px + pad, yy - 5.0f * s, 10.0f * s, dim, lbl[i]);
            }
            if (!sn.missOk) {
                text(gx + 4.0f * s, gy + gh * 0.4f, 11.0f * s, dim, "Unavailable");
            } else if (sn.timeline.empty()) {
                text(gx + 4.0f * s, gy + gh * 0.4f, 11.0f * s, dim, "Collecting data...");
            } else {
                auto v = sn.timeline;
                const float t = std::clamp((now - sn.lastSampleMs) / 250.0f, 0.0f, 1.0f);
                v.back() = sn.prevLast + (v.back() - sn.prevLast) * t;   // ease the newest point
                const std::size_t n = v.size();
                auto X = [&](std::size_t i) { return gx + (n > 1 ? gw * i / (n - 1) : 0.0f); };
                auto Y = [&](float val) { return gy + gh * (1.0f - std::clamp(val, 0.0f, 100.0f) / 100.0f); };
                for (std::size_t i = 1; i < n; ++i)
                    line(X(i - 1), Y(v[i - 1]), X(i), Y(v[i]), 2.0f * s, argb(m_col[7], 1.0f));
                for (std::size_t i = 0; i < n; ++i) dot(X(i), Y(v[i]), 2.5f * s, argb(m_col[8], 1.0f));
            }
        }
    }

    // ---- Live notifications (stacked above or below the panel) ----
    if (st.showHitNotifications) {
        const float nh = 24.0f * s, gap = 4.0f * s;
        const std::size_t shown = std::min<std::size_t>(notifs.size(), 4);
        for (std::size_t k = 0; k < shown; ++k) {
            const auto& nt = notifs[notifs.size() - 1 - k];
            const float age = static_cast<float>(now - nt.startMs);
            const float life = static_cast<float>(st.notificationTimeMs);
            float alpha = 1.0f, xoff = 0.0f, sc = 1.0f;
            if (st.notificationSlideFade) {
                const float in = std::clamp(age / 150.0f, 0.0f, 1.0f);
                alpha = std::min(in, std::clamp((life - age) / 200.0f, 0.0f, 1.0f));
                xoff = (1.0f - in) * -24.0f * s;
            } else if (st.notificationPop) {
                sc = 0.85f + 0.15f * std::clamp(age / 120.0f, 0.0f, 1.0f);
                alpha = std::clamp((life - age) / 150.0f, 0.0f, 1.0f);
            }
            const float fs = 14.0f * s * sc;
            const float w = (textWidth(nt.text, 14.0f * s) + 24.0f * s) * sc, h = nh * sc;
            const float y = st.notificationBelowPanel
                ? py + panelH + gap + k * (nh + gap)
                : py - (k + 1) * (nh + gap);
            const float x = px + xoff + (1.0f - sc) * 10.0f * s;
            rect(x, y, w, h, argb(m_col[0], st.backgroundOpacity * alpha));
            rect(x, y, 4.0f * s * sc, h, argb(nt.color, alpha));
            text(x + 12.0f * s * sc, y + 4.0f * s * sc, fs, argb(nt.color, alpha), nt.text);
        }
    }

    // Must equal kIdPrefix in launcher/ModuleMenu.cpp: the menu registers "<prefix><moduleId>".
    if (!cmds.empty()) ::submitDrawCommands(std::string("pvpstats.") + moduleId, cmds);
}

void PvPDummyStats::loadConfig(const nlohmann::json& j) {
    Module::loadConfig(j);
    rd(j, "showStatsPanel", m_s.showStatsPanel);
    rd(j, "showAccuracyGraph", m_s.showAccuracyGraph);
    rd(j, "showHitNotifications", m_s.showHitNotifications);
    rd(j, "panelScale", m_s.panelScale);
    rd(j, "backgroundOpacity", m_s.backgroundOpacity);
    rd(j, "graphHeight", m_s.graphHeight);
    rd(j, "notificationTimeMs", m_s.notificationTimeMs);
    rd(j, "notificationBelowPanel", m_s.notificationBelowPanel);
    rd(j, "notificationSlideFade", m_s.notificationSlideFade);
    rd(j, "notificationPop", m_s.notificationPop);
    rd(j, "backgroundColor", m_s.backgroundColor);
    rd(j, "borderColor", m_s.borderColor);
    rd(j, "headingColor", m_s.headingColor);
    rd(j, "textColor", m_s.textColor);
    rd(j, "hitColor", m_s.hitColor);
    rd(j, "missColor", m_s.missColor);
    rd(j, "accuracyColor", m_s.accuracyColor);
    rd(j, "graphLineColor", m_s.graphLineColor);
    rd(j, "graphPointColor", m_s.graphPointColor);
    rd(j, "hudPosX", m_s.hudPosX);
    rd(j, "hudPosY", m_s.hudPosY);
    rd(j, "isHudModule", m_s.isHudModule);

    m_s.panelScale = std::clamp(m_s.panelScale, 0.75f, 1.5f);
    m_s.backgroundOpacity = std::clamp(m_s.backgroundOpacity, 0.2f, 1.0f);
    m_s.graphHeight = std::clamp(m_s.graphHeight, 30.0f, 100.0f);
    m_s.notificationTimeMs = std::clamp(m_s.notificationTimeMs, 300, 10000);
    refreshColors();
}

void PvPDummyStats::saveConfig(nlohmann::json& j) {
    Module::saveConfig(j);
    j["showStatsPanel"] = m_s.showStatsPanel;
    j["showAccuracyGraph"] = m_s.showAccuracyGraph;
    j["showHitNotifications"] = m_s.showHitNotifications;
    j["panelScale"] = m_s.panelScale;
    j["backgroundOpacity"] = m_s.backgroundOpacity;
    j["graphHeight"] = m_s.graphHeight;
    j["notificationTimeMs"] = m_s.notificationTimeMs;
    j["notificationBelowPanel"] = m_s.notificationBelowPanel;
    j["notificationSlideFade"] = m_s.notificationSlideFade;
    j["notificationPop"] = m_s.notificationPop;
    j["backgroundColor"] = m_s.backgroundColor;
    j["borderColor"] = m_s.borderColor;
    j["headingColor"] = m_s.headingColor;
    j["textColor"] = m_s.textColor;
    j["hitColor"] = m_s.hitColor;
    j["missColor"] = m_s.missColor;
    j["accuracyColor"] = m_s.accuracyColor;
    j["graphLineColor"] = m_s.graphLineColor;
    j["graphPointColor"] = m_s.graphPointColor;
    j["hudPosX"] = m_s.hudPosX;
    j["hudPosY"] = m_s.hudPosY;
    j["isHudModule"] = m_s.isHudModule;
    // Menu buttons: always saved as false so a stored "press" never replays on load.
    j["resetStatsButton"] = false;
    j["resetSettingsButton"] = false;
}
