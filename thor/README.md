# Courage Reborn for the AYN Thor (Linux ARM64, ArmadaOS)

This branch (`thor-arm64`) builds Courage Reborn for 64-bit ARM Linux and adds a bottom-screen
companion for dual-screen handhelds. It is a personal fork, not part of the Courage Reborn project:
please don't report problems with it upstream.

## Install

1. Download the `CourageReborn-aarch64` artifact from the latest green run of the
   **Courage Reborn Linux ARM64 (Thor)** workflow (Actions tab) and unzip it. Inside is
   `CourageReborn-aarch64.tar.gz`.
2. Extract it somewhere in your home folder, e.g. `~/Games/CourageReborn-aarch64/`.
3. Start `CourageReborn` in that folder. To play it from Game Mode, add it to Steam as a
   non-Steam game (Desktop Mode → Steam → Add a Non-Steam Game → browse to `CourageReborn`).

Everything the game needs is in the folder; nothing is installed system-wide. If the default
(Vulkan) renderer misbehaves, start it with `--backend opengl`.

## Bottom screen

On ArmadaOS the game opens the companion dashboard on the Thor's bottom screen by itself: map,
items, hearts and buttons, with touch. It is the dashboard igawa6 made for Dusklight
(`pc/src/dualscreen`), ported to Rainfall.

How it works: at the end of each frame the game draws the dashboard into its picture buffer,
copies it out and puts the frame back, and Rainfall reads the copy back to the CPU
(`requestEfbCopyReadback`, in the `thor-arm64` branch of the Rainfall fork). The pixels go through
shared memory to `courage-bottom`, a small window started through `armada-run-bottom` so it lands
on the bottom screen in Game Mode; it sends touches back the same way.

Settings, in the `[dualscreen]` section of Courage Reborn's config file:

| key | default | meaning |
| --- | --- | --- |
| `enabled` | `true` | show the dashboard on the bottom screen |
| `hud_mode` | `1` | `1` Functional: HUD stays on the top screen too. `0` Cinematic: not finished yet (the top-screen HUD is not hidden) |
| `haptics` | `true` | rumble on bottom-screen taps |

Environment variables for troubleshooting: `CR_BOTTOM=helper` forces the bottom-screen helper on
other Linux systems (`CR_BOTTOM=window` turns it off), `CR_BOTTOM_LOG` sets the helper's log file
(default `/tmp/courage-bottom-<uid>.log`), `CR_BOTTOM_DIRECT=1` starts it without
`armada-run-bottom`.

Not ported yet: Cinematic mode (moving the HUD off the top screen), the guide reader, and the
extra item slots I/II (Dusklight-only gameplay).

## Building

`.github/workflows/thor-arm64.yml` builds on GitHub's ARM64 runners in Debian 13, the same way as
the project's own `linux-x64` Docker build. `thor/prepare.sh` fixes vendored code for Linux ARM64,
`thor/make-bundle.sh` makes the self-contained folder (instead of an AppImage), and
`thor/test-in-container.sh` checks it on Fedora. Microsoft ships no ARM64 Linux DXC, so the first
build compiles it from source (hours); ccache keeps later builds short.
