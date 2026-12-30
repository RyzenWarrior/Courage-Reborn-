#pragma once

// The dual-screen companion comes from igawa6's Dusklight (CC0), where it was written against
// Dusklight's settings, logging and Aurora renderer. This header supplies the few pieces of that
// environment it uses, on top of Courage Reborn's config and Rainfall, so the companion sources
// stay close to the original and later fixes there are easy to carry over.

#include "dolphin/gx.h"
#include "dolphin/types.h"

#include <spdlog/spdlog.h>

namespace dusk {

// --- settings ---------------------------------------------------------------------------------

constexpr int kFpsCornerCompanion = 4;
constexpr int kDualHudCinematic = 0;
constexpr int kDualHudFunctional = 1;

template <typename T>
struct SettingValue {
    T (*get)() = nullptr;
    void (*set)(T) = nullptr;
    T getValue() const { return get(); }
    void setValue(T value) const {
        if (set != nullptr) {
            set(value);
        }
    }
    operator T() const { return get(); }
};

struct Settings {
    struct Game {
        SettingValue<bool> dualScreen;
        SettingValue<bool> dualScreenSwap;
        SettingValue<int> dualScreenHudMode;
        SettingValue<bool> dualScreenHaptics;
        SettingValue<int> dualScreenDisplay;
        SettingValue<int> dualScreenPosX;
        SettingValue<int> dualScreenPosY;
        SettingValue<bool> enableMirrorMode;
    } game;
    struct Video {
        SettingValue<bool> enableFpsOverlay;
        SettingValue<int> fpsOverlayCorner;
    } video;
};

const Settings& getSettings();

// Dusklight sets this once boot is over; here the companion relies on hudReady() instead, which
// isEnabled() already accepts as the alternative.
constexpr bool IsGameLaunched = false;

// Dusklight's extra "use item slot 3/4" bindings. Courage Reborn has none yet: the companion's
// slots are used by touch.
enum class ActionBinds { USE_SLOT_ITEM_1, USE_SLOT_ITEM_2 };
inline bool getActionBindHold(ActionBinds, int) {
    return false;
}

namespace version {
bool isRegionPal();
}

}  // namespace dusk

namespace cr::dualscreen {
spdlog::logger& log();
void rumble(u16 lowFreq, u16 highFreq, u32 durationMs);
float fps();
}  // namespace cr::dualscreen

#define DuskLog (::cr::dualscreen::log())

namespace aurora::device {
inline void rumble(u16 lowFreq, u16 highFreq, u32 durationMs) {
    ::cr::dualscreen::rumble(lowFreq, highFreq, durationMs);
}
}  // namespace aurora::device

inline float aurora_get_fps() {
    return ::cr::dualscreen::fps();
}

// Aurora's "native pixel" viewport/scissor. The Rainfall port draws the companion in EFB units
// (setNativeCanvas with scale 1; Rainfall upscales on its own), so these are the plain calls.
inline void GXSetViewportRender(f32 left, f32 top, f32 wd, f32 ht, f32 nearz, f32 farz) {
    GXSetViewport(left, top, wd, ht, nearz, farz);
}
inline void GXSetScissorRender(u32 left, u32 top, u32 wd, u32 ht) {
    GXSetScissor(left, top, wd, ht);
}
