// Dual-screen companion for Courage Reborn on Linux handhelds with a second screen (AYN Thor on
// ArmadaOS): the dashboard igawa6 built for Dusklight, drawn by the game every frame and shown on
// the bottom screen by courage-bottom (pc/tools/courage-bottom), which also sends the touches back.
//
// Dusklight drew the dashboard into a second Aurora render pass. Rainfall has one render target
// (the EFB), so here the dashboard is drawn into the EFB at the end of the frame, after the HUD:
// the frame's picture is saved, the dashboard drawn over it and copied out with GXCopyTex, and the
// picture put back before it is presented. Rainfall then reads that copy back to the CPU
// (rainfall::render::requestEfbCopyReadback) and it goes to the helper through shared memory.
// The dim the Aurora aux window applied at present time is applied here when the frame is pushed.

#include "cr/dualscreen/dualscreen.h"

#include "cr/core/config/config.hpp"
#include "cr/core/render/ortho.hpp"
#include "cr/dualscreen/bottom_bridge.h"
#include "cr/dualscreen/bottom_link.h"
#include "cr/dualscreen/companion.h"
#include "cr/dualscreen/dusk_compat.h"

#include "JSystem/J2DGraph/J2DOrthoGraph.h"
#include "d/d_com_inf_game.h"
#include "f_pc/f_pc_name.h"
#include "m_Do/m_Do_graphic.h"
#include "m_Do/m_Do_mtx.h"

#include <rainfall/render/rf/render.hpp>
#include <rainfall/render/rf/renderer.h>
#include <rainfall/render/rf/widescreen.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <vector>

namespace dusk::dualscreen {
namespace {

bool s_active = false;
bool s_splash = false;
std::atomic<bool> s_everPresented{false};
bool s_leftGameplay = false;
bool s_lowLifeLatch = false;
std::atomic<bool> s_displayAvailable{true};

bool isEnabled() {
    return getSettings().game.dualScreen.getValue() && s_displayAvailable &&
           (dusk::IsGameLaunched || companion::hudReady());
}

// The dashboard leaves alpha at whatever its blends produced; the bottom screen must be opaque.
void stampOpaqueAlpha() {
    GXClearVtxDesc();
    GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_S16, 0);
    GXSetNumChans(1);
    GXSetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_NONE,
        GX_AF_NONE);
    GXSetChanMatColor(GX_COLOR0A0, {0xFF, 0xFF, 0xFF, 0xFF});
    GXSetNumTexGens(0);
    GXSetNumTevStages(1);
    GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GXSetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
    GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_SET);
    GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_OR, GX_ALWAYS, 0);
    GXSetZMode(GX_DISABLE, GX_ALWAYS, GX_DISABLE);
    GXSetCullMode(GX_CULL_NONE);
    GXSetClipMode(GX_CLIP_DISABLE);
    GXSetColorUpdate(GX_FALSE);
    GXSetAlphaUpdate(GX_TRUE);
    GXLoadPosMtxImm(cMtx_getIdentity(), GX_PNMTX0);
    GXSetCurrentMtx(GX_PNMTX0);
    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    GXPosition3s16(-0x4000, -0x4000, 0);
    GXPosition3s16(0x4000, -0x4000, 0);
    GXPosition3s16(0x4000, 0x4000, 0);
    GXPosition3s16(-0x4000, 0x4000, 0);
    GXEnd();
    GXSetColorUpdate(GX_TRUE);
    GXSetAlphaUpdate(GX_TRUE);
    dComIfGp_getCurrentGrafPort()->setup2D();
}

// --- the bottom-screen helper --------------------------------------------------------------

constexpr u32 kBottomDefaultW = 1240;  // AYN Thor bottom panel
constexpr u32 kBottomDefaultH = 1080;

bool s_bottomHelper = false;  // the helper path is in use this session

void bottomLog(int level, const char* message) {
    if (level > 0) {
        DuskLog.warn("{}", message);
    } else {
        DuskLog.info("{}", message);
    }
}

bool bottomHelperChosen() {
    static const bool s_chosen = bottom::wanted();
    return s_chosen;
}

void updateBottomHelper(bool enabled) {
    if (!enabled) {
        bottom::stop();
        return;
    }
    bottom::Sinks sinks;
    sinks.touch = &companion::touchEvent;
    sinks.pinch = &companion::pinchZoom;
    sinks.battery = &companion::setBatteryStatus;
    sinks.log = &bottomLog;
    bottom::start(sinks);
    if (bottom::state() == bottom::State::NoScreen) {
        setDisplayAvailable(false);
    }
}

// --- the dashboard's pixels: Rainfall readback -> bottom screen ----------------------------

// The EFB copy the dashboard is read back from. Any stable address works: Rainfall keys EFB copy
// textures by destination pointer and never writes through it on PC.
alignas(32) u8 s_copyDest[64];

std::mutex s_frameMutex;
std::vector<u8> s_newFrame;  // filled by the readback callback (render or game thread)
u32 s_newW = 0;
u32 s_newH = 0;
bool s_haveNew = false;

std::vector<u8> s_lastFrame;  // newest dashboard, undimmed (game thread only)
u32 s_lastW = 0;
u32 s_lastH = 0;
std::vector<u8> s_pushBuffer;
f32 s_pushedDim = -1.0f;
bool s_lastPushed = false;

void onReadback(const unsigned char* rgba, int width, int height, void*) {
    std::lock_guard lock{s_frameMutex};
    s_newFrame.assign(rgba, rgba + (size_t)width * height * 4);
    s_newW = (u32)width;
    s_newH = (u32)height;
    s_haveNew = true;
}

void ensureReadbackCallback() {
    static bool s_set = false;
    if (!s_set) {
        s_set = true;
        rainfall::render::setEfbReadbackCallback(&onReadback, nullptr);
    }
}

// Halve until the frame fits the link's buffers (a very high render scale can exceed them).
void fitToLink(std::vector<u8>& px, u32& w, u32& h) {
    while (w > DBL_MAX_W || h > DBL_MAX_H) {
        const u32 nw = w / 2, nh = h / 2;
        std::vector<u8> out((size_t)nw * nh * 4);
        for (u32 y = 0; y < nh; y++) {
            for (u32 x = 0; x < nw; x++) {
                for (u32 c = 0; c < 4; c++) {
                    const u32 s = px[((size_t)(2 * y) * w + 2 * x) * 4 + c] +
                                  px[((size_t)(2 * y) * w + 2 * x + 1) * 4 + c] +
                                  px[((size_t)(2 * y + 1) * w + 2 * x) * 4 + c] +
                                  px[((size_t)(2 * y + 1) * w + 2 * x + 1) * 4 + c];
                    out[((size_t)y * nw + x) * 4 + c] = (u8)(s / 4);
                }
            }
        }
        px.swap(out);
        w = nw;
        h = nh;
    }
}

// Take a finished readback, and push the newest dashboard to the helper whenever it or the dim
// changed. The dim is the companion's own fade (stage loads, cutscenes); Aurora applied it when
// presenting, so here it is applied to the pixels on the way out.
void pumpBottomFrames(f32 dim) {
    if (!s_bottomHelper) {
        return;
    }
    bool fresh = false;
    {
        std::lock_guard lock{s_frameMutex};
        if (s_haveNew) {
            s_lastFrame.swap(s_newFrame);
            s_lastW = s_newW;
            s_lastH = s_newH;
            s_haveNew = false;
            fresh = true;
        }
    }
    if (fresh) {
        fitToLink(s_lastFrame, s_lastW, s_lastH);
    }
    if (s_lastFrame.empty() || bottom::state() != bottom::State::Showing) {
        return;
    }
    if (!fresh && s_lastPushed && std::fabs(dim - s_pushedDim) < 0.004f) {
        return;
    }
    if (dim <= 0.004f) {
        s_lastPushed = bottom::pushFrame(s_lastFrame.data(), s_lastW, s_lastH);
    } else {
        const u32 keep = (u32)((1.0f - std::min(dim, 1.0f)) * 256.0f + 0.5f);
        s_pushBuffer.resize(s_lastFrame.size());
        for (size_t i = 0; i < s_lastFrame.size(); i += 4) {
            s_pushBuffer[i + 0] = (u8)((s_lastFrame[i + 0] * keep) >> 8);
            s_pushBuffer[i + 1] = (u8)((s_lastFrame[i + 1] * keep) >> 8);
            s_pushBuffer[i + 2] = (u8)((s_lastFrame[i + 2] * keep) >> 8);
            s_pushBuffer[i + 3] = 0xFF;
        }
        s_lastPushed = bottom::pushFrame(s_pushBuffer.data(), s_lastW, s_lastH);
    }
    s_pushedDim = dim;
}

// The dashboard's canvas in EFB units: the full EFB height, as wide as the bottom panel's shape
// needs (the EFB is 608x448; a 1240x1080 panel gives 514x448). The copy is upscaled by Rainfall's
// render scale and the helper scales it to the panel, so the panel's shape is all that matters.
void computeCanvas(u32& canvasW, u32& canvasH) {
    u32 pw = kBottomDefaultW, ph = kBottomDefaultH;
    uint32_t w = 0, h = 0;
    if (bottom::panelSize(w, h) && w >= 64 && h >= 64) {
        pw = w;
        ph = h;
    }
    canvasH = FB_HEIGHT;
    canvasW = (u32)((f32)canvasH * (f32)pw / (f32)ph + 0.5f);
    canvasW = std::clamp<u32>(canvasW, 320, FB_WIDTH);
    canvasW &= ~1u;  // GX copies want even sizes
}

}  // namespace

void beginHudCapture() {
    // The helper is used only on systems with a bottom screen to put it on (ArmadaOS, or
    // CR_BOTTOM=helper); it is started and stopped with the setting.
    s_bottomHelper = bottomHelperChosen();
    const bool wanted =
        s_bottomHelper && getSettings().game.dualScreen.getValue() && s_displayAvailable;
    const bool enabled = wanted && isEnabled();
    if (s_bottomHelper) {
        updateBottomHelper(wanted);
    }
    s_active = enabled;
    // Boot/loading: keep the second screen on the splash until the dashboard has real content;
    // leaving gameplay (quit to title, game over) re-arms it.
    s_splash = wanted && (!s_everPresented || s_leftGameplay);

    {
        const bool ready = companion::hudReady();
        const int state = (wanted ? 1 : 0) | (enabled ? 2 : 0) | (ready ? 4 : 0) |
                          (s_splash ? 8 : 0) | (s_displayAvailable ? 16 : 0) |
                          (s_everPresented ? 32 : 0) | (s_leftGameplay ? 64 : 0);
        static int s_lastState = -1;
        if (state != s_lastState) {
            s_lastState = state;
            DuskLog.info("dualscreen: helper={} displayAvailable={} wanted={} enabled={} hudReady={} "
                         "splash={} everPresented={} leftGameplay={}",
                s_bottomHelper, (bool)s_displayAvailable, wanted, enabled, ready, s_splash,
                (bool)s_everPresented, s_leftGameplay);
        }
    }

    // Low-health hearts pop-in (Cinematic only): 4 units per heart; threshold scales with max
    // hearts, clamped to 1..2, released one heart higher so it cannot flicker.
    if (!enabled || mainHudRestored() || !companion::hudReady()) {
        s_lowLifeLatch = false;
    } else {
        int showHearts = (dComIfGs_getMaxLife() / 5) / 4;
        showHearts = std::clamp(showHearts, 1, 2);
        const u16 life = dComIfGs_getLife();
        if (life <= (u16)(showHearts * 4)) {
            s_lowLifeLatch = true;
        } else if (life > (u16)((showHearts + 1) * 4)) {
            s_lowLifeLatch = false;
        }
    }

    if (enabled) {
        companion::update();
    }
}

void endHudCapture() {
    const bool splash = s_splash && (!s_active || !companion::hudReady());
    s_splash = false;
    if (!s_active && !splash) {
        pumpBottomFrames(0.0f);
        return;
    }
    s_active = false;

    f32 dim = 0.0f;
    if (splash) {
        companion::resetDim();
    } else {
        dim = companion::currentDim();
    }
    pumpBottomFrames(dim);

    // During stage transitions the HUD meter is torn down and rebuilt: keep the last frame rather
    // than show a half-empty dashboard (the splash covers first boot).
    if (!splash && !companion::hudReady()) {
        return;
    }
    if (bottom::state() != bottom::State::Showing) {
        return;  // nothing to show it on yet: skip the work
    }

    J2DGrafContext* prevPort = dComIfGp_getCurrentGrafPort();
    if (prevPort == NULL) {
        return;
    }
    ensureReadbackCallback();

    u32 canvasW, canvasH;
    computeCanvas(canvasW, canvasH);

    // The dashboard is laid out in its own canvas units: no widescreen pillarboxing (Rainfall's
    // or Courage Reborn's J2D one) and no mirror mode.
    const int prevOrthoMode = rainfall::widescreen::getOrthoMode();
    const bool prevFullWidth = cr::render::ortho::isFullWidthOrtho();
    const bool prevMirror = rainfall::renderer::isMirrorModeEnabled();
    rainfall::widescreen::setOrthoMode(rainfall::widescreen::kOrthoFullWidth);
    cr::render::ortho::fullWidthOrtho(nullptr);
    if (prevMirror) {
        rainfall::renderer::setMirrorMode(false);
    }

    rainfall::render::saveEfbColorAlways();

    J2DOrthoGraph ortho(0.0f, 0.0f, (f32)canvasW, (f32)canvasH, -1.0f, 1.0f);
    companion::setNativeCanvas(canvasW, canvasH, 1.0f);
    dComIfGp_setCurrentGrafPort(&ortho);
    ortho.setPort();
    companion::applyNativeViewport();

    if (splash) {
        companion::drawSplash((f32)canvasW, (f32)canvasH);
    } else {
        companion::drawDashboard((f32)canvasW, (f32)canvasH);
        s_everPresented = true;
    }
    stampOpaqueAlpha();

    GXSetTexCopySrc(0, 0, (u16)canvasW, (u16)canvasH);
    GXSetTexCopyDst((u16)canvasW, (u16)canvasH, GX_TF_RGBA8, GX_FALSE);
    GXCopyTex(s_copyDest, GX_FALSE);
    rainfall::render::requestEfbCopyReadback(s_copyDest, (u16)canvasW, (u16)canvasH);

    rainfall::render::restoreEfbColorAlways();

    dComIfGp_setCurrentGrafPort((J2DOrthoGraph*)prevPort);
    rainfall::widescreen::setOrthoMode(prevOrthoMode);
    if (!prevFullWidth) {
        cr::render::ortho::unsetOrtho();
    }
    if (prevMirror) {
        rainfall::renderer::setMirrorMode(true);
    }
    prevPort->setPort();
}

void publishSwapPreference(bool) {}

bool hudOnCompanion() {
    return getSettings().game.dualScreen.getValue() && bottomHelperChosen() && s_displayAvailable;
}

bool mainHudRestored() {
    return hudOnCompanion() &&
           getSettings().game.dualScreenHudMode.getValue() == kDualHudFunctional;
}

bool mainHudActive() {
    return !hudOnCompanion() || mainHudRestored();
}

bool lowLifePopIn() {
    return s_lowLifeLatch;
}

void onSceneChangeReq(short procName) {
    s_leftGameplay = procName != fpcNm_PLAY_SCENE_e;
}

bool leftGameplay() {
    return s_leftGameplay;
}

void setDisplayAvailable(bool available) {
    s_displayAvailable = available;
    if (!available) {
        s_everPresented = false;
    }
}

}  // namespace dusk::dualscreen
