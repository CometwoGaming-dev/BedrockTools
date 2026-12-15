#include "ModuleRegistry.hpp"
#include "visual/fullbright.hpp"
#include "visual/motionblur.hpp"
#include "visual/fogcolor.hpp"
#include "visual/glintcolor.hpp"
#include "visual/tnttimer.hpp"
#include "visual/nofog.hpp"
#include "hud/pingcounter.hpp"
#include "hud/worldtime.hpp"
#include "hud/totemcounter.hpp"
#include "hud/arrowcounter.hpp"
#include "hud/potcounter.hpp"
#include "player/quickloot.hpp"
#include "hud/reachcounter.hpp"
#include "hud/breakindicator.hpp"
#include "hud/playercoords.hpp"
#include "hud/compass.hpp"
#include "hud/armorhud.hpp"
#include "hud/potionhud.hpp"
#include "player/timechanger.hpp"
#include "player/autosprint.hpp"
#include "player/weatherchanger.hpp"
#include "player/nick.hpp"
#include "misc/nodisconnect.hpp"
#include "misc/chattimestamps.hpp"
#include "misc/notouchborder.hpp"
#include "misc/forceglobalrp.hpp"
#include "misc/cpslimiter.hpp"
#include "hud/speeddisplay.hpp"
#include "hud/debugmenu.hpp"
#include "visual/viewmodel.hpp"
#include "visual/mappreview.hpp"
#include "visual/coloredlights.hpp"
#include "hud/chatheads.hpp"
#include "hud/keystrokes.hpp"
#include "visual/thirdpersonnametag.hpp"
#include "hud/tablist.hpp"
#include "hud/combocounter.hpp"
#include "visual/chunkborder.hpp"
#include "visual/reach.hpp"
#include "visual/zoom.hpp"
#include "visual/freelook.hpp"
#include "visual/cinematiccamera.hpp"
#include "visual/breadcrumbs.hpp"
#include "visual/lightoverlay.hpp"
#include "visual/shulkerpreview.hpp"
#include "visual/connectedglass.hpp"
#include "player/skinstealer.hpp"
#include "player/autogg.hpp"
#include "misc/hiveutils.hpp"
#include "visual/swingmodifier.hpp"
#include "hud/pvpdummystats.hpp"

ModuleRegistry& ModuleRegistry::get() {
    static ModuleRegistry registry;
    return registry;
}

Module* ModuleRegistry::find(std::string_view id) const {
    const auto it = mById.find(id);
    return it == mById.end() ? nullptr : it->second;
}

const std::vector<Module*>& ModuleRegistry::modules() const {
    return mView;
}

void ModuleRegistry::initialize() {
    if (mInitialized) return;
    for (auto* module : mView) module->onInit();
    mInitialized = true;
}

void ModuleRegistry::onFrame() {
    for (auto* module : mView) if (module->enabled) module->onFrame();
}

bool ModuleRegistry::onMouseEvent(int button, bool isDown) {
    bool consumed = false;
    for (auto* module : mView) if (module->onMouseEvent(button, isDown)) consumed = true;
    return consumed;
}

void ModuleRegistry::setKeybindBlocked(bool blocked) {
    mKeybindBlocked = blocked;
}

bool ModuleRegistry::keybindBlocked() const {
    return mKeybindBlocked;
}

void registerAllModules() {
    auto& registry = ModuleRegistry::get();
    if (!registry.modules().empty()) return;
    // Hitbox-only build (C2G): all other BedrockTools modules are intentionally not registered.
    // Original project: Copyright (c) 2026 RadiantByte (MIT).
    registry.emplace<ReachModule>();
    registry.emplace<PvPDummyStats>();
}
