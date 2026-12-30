// What the Dusklight companion needs from its host, supplied by Courage Reborn: settings from the
// [dualscreen] config section, logging, rumble, the region, and the game-loop hooks. Also stubs
// for the guide reader, which needs Dusklight's guide importer (not ported).

#include "cr/dualscreen/dualscreen.h"
#include "cr/dualscreen/companion.h"
#include "cr/dualscreen/companion_internal.h"
#include "cr/dualscreen/dusk_compat.h"

#include "cr/core/config/config.hpp"
#include "cr/core/game_version.hpp"

#include "d/actor/d_a_alink.h"
#include "d/d_com_inf_game.h"
#include "d/d_meter2_info.h"
#include "d/d_meter2.h"
#include "d/d_meter2_draw.h"
#include "d/d_item_data.h"
#include "d/actor/d_a_midna.h"
#include "Z2AudioLib/Z2AudioMgr.h"
#include "m_Do/m_Do_audio.h"

#include <rainfall/input/gamepad.h>
#include <rainfall/render/rf/renderer.h>

#include <spdlog/sinks/stdout_color_sinks.h>

namespace dusk {

namespace {
bool getEnabled() { return Config::dualscreen.enabled.value; }
void setEnabled(bool v) { Config::dualscreen.enabled.value = v; }
bool getSwap() { return Config::dualscreen.swap.value; }
int getHudMode() { return Config::dualscreen.hud_mode.value; }
bool getHaptics() { return Config::dualscreen.haptics.value; }
int getMinusOne() { return -1; }
bool getMirror() { return Config::enhancements.mirror_mode.value; }
bool getFalse() { return false; }
int getZero() { return 0; }
}  // namespace

const Settings& getSettings() {
    static const Settings s = [] {
        Settings v;
        v.game.dualScreen = {&getEnabled, &setEnabled};
        v.game.dualScreenSwap = {&getSwap, nullptr};
        v.game.dualScreenHudMode = {&getHudMode, nullptr};
        v.game.dualScreenHaptics = {&getHaptics, nullptr};
        v.game.dualScreenDisplay = {&getMinusOne, nullptr};
        v.game.dualScreenPosX = {&getMinusOne, nullptr};
        v.game.dualScreenPosY = {&getMinusOne, nullptr};
        v.game.enableMirrorMode = {&getMirror, nullptr};
        v.video.enableFpsOverlay = {&getFalse, nullptr};
        v.video.fpsOverlayCorner = {&getZero, nullptr};
        return v;
    }();
    return s;
}

namespace version {
bool isRegionPal() {
    return cr::game::IsRegionPal();
}
}  // namespace version

}  // namespace dusk

namespace cr::dualscreen {

spdlog::logger& log() {
    static std::shared_ptr<spdlog::logger> s_logger = [] {
        if (auto existing = spdlog::get("dualscreen")) {
            return existing;
        }
        return spdlog::stdout_color_mt("dualscreen");
    }();
    return *s_logger;
}

void rumble(u16 lowFreq, u16 highFreq, u32 durationMs) {
    rainfall::input::gamepadRumble(0, lowFreq, highFreq, durationMs);
}

float fps() {
    return 0.0f;
}

// Once per game frame, before the scene graph runs (fapGm_Execute).
void gameFrame() {
    if (!dusk::dualscreen::hudOnCompanion()) {
        return;
    }
    // Latch companion taps that the game's own menus read later this frame.
    dusk::companion::beginFrameCompanionInput();

    // Transform button: the game's own Midna transformation, when it is allowed right now.
    if (dusk::companion::consumeTransformRequest()) {
        if (auto* link = static_cast<daAlink_c*>(dComIfGp_getPlayer(0))) {
            if (link->checkQuickTransformOK()) {
                link->procCoMetamorphoseInit();
            } else {
                Z2GetAudioMgr()->seStart(Z2SE_SYS_ERROR, NULL, 0, 0, 1.0f, 1.0f, -1.0f, -1.0f, 0);
            }
        }
    }

    // Warp button: open the field map already armed in portal-warp mode (map status 3, read by
    // dMenu_Fmap_c's constructor); dMw_c rejects it harmlessly during fades and events.
    if (dusk::companion::consumeWarpRequest()) {
        constexpr u8 MAP_STATUS_FIELD_MAP_WARP = 3;
        dMeter2Info_setMapStatus(MAP_STATUS_FIELD_MAP_WARP);
    }

    // Sounds requested by last frame's touch pass, started outside the painter.
    dusk::companion::flushQueuedSounds();
}

}  // namespace cr::dualscreen

// --- menu sounds -----------------------------------------------------------------------------
void mDoAud_seStartMenu(u32 i_sfxID) {
    if (!mDoAud_zelAudio_c::isInitFlag()) {
        return;
    }
    mDoAud_seStart(i_sfxID, nullptr, 0, 0);
}

// --- Link: quick transform (from Dusklight's d_a_alink_dusk.cpp) -------------------------------
bool daAlink_c::checkQuickTransformOK() {
    // Check to see if Link has the ability to transform.
    if (!dComIfGs_isEventBit(dSv_event_flag_c::M_077)) {
        return false;
    }

    // Ensure there is a proper pointer to the mMeterClass and mpMeterDraw structs in g_meter2_info.
    const auto meterClassPtr = g_meter2_info.getMeterClass();
    if (!meterClassPtr) {
        return false;
    }

    const auto meterDrawPtr = meterClassPtr->getMeterDrawPtr();
    if (!meterDrawPtr) {
        return false;
    }

    // Ensure that link is not in a cutscene.
    if (checkEventRun()) {
        return false;
    }

    // Don't allow quick transform while in the STAR tent.
    if (checkStageName("R_SP161")) {
        return false;
    }

    // Ensure that the Z Button is not dimmed. 3DS Style is exempt: it hides
    // the main screen's Z button outright, and without the Cinematic
    // companion-composite alpha pin (which holds this at 1) the game's own
    // dim animation makes the proxy read false at random — the conditions
    // the dim stood for (events, Midna availability, menus) are all checked
    // explicitly around this.
    if (!dusk::dualscreen::mainHudRestored() && meterDrawPtr->getButtonZAlpha() != 1.f) {
        return false;
    }

    // The game will crash if trying to quick transform while holding the Ball and Chain
    if (mEquipItem == dItemNo_IRONBALL_e) {
        return false;
    }

    // Ensure Link is not underwater. No error beep here: the companion polls
    // this every frame to light its transform button, so a beep would repeat
    // for as long as Link is diving. tryQuickTransform() beeps on a real press.
    if (!checkNoResetFlg0(FLG0_SWIM_UP)) {
        return false;
    }

    // Use the game's default checks for if the player can currently transform
    if (m_midnaActor == NULL || !m_midnaActor->checkMetamorphoseEnableBase()) {
        return false;
    }

    if (mLinkAcch.ChkGroundHit() && !checkModeFlg(MODE_PLAYER_FLY) && !checkMagneBootsOn()) {
        if (checkMidnaRide()) {
            if ((checkWolf() &&
                 (checkModeFlg(MODE_UNK_1000) || dComIfGp_checkPlayerStatus0(0, 0x10))) ||
                (!checkWolf() &&
                 (checkEventRun() || getMidnaActor()->checkMetamorphoseEnable()) &&
                 (checkModeFlg(4) || dComIfGp_checkPlayerStatus0(0, 0x10))))
            {
                return true;
            }
        }
    }

    return false;
}

// --- guide reader: not ported (it needs Dusklight's web-page guide importer) -------------------
namespace dusk::companion {
f32 s_scrollGuide = 0.0f;
void drawGuideOverlay(f32, f32, f32, f32) {}
bool handleGuideTouch(f32, f32) { return false; }
bool guideIsOpen() { return false; }
void guideOpen() {}
void guideClose() {}
void guideBack() {}
void guideRowTap(int) {}
bool guideAvailable() { return false; }
void drawLeftGuideBox(f32, f32, f32) {}
}  // namespace dusk::companion
