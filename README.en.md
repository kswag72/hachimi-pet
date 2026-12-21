# hachimi-pet

[中文](./README.md) | **English**

A lightweight Hachimi pixel cat desktop pet for Windows, written in pure Win32 C. Supports Windows local, WSL2, and SSH remote Linux environments.

<p align="center">
  <img src="./assets/01_idle.gif" alt="Idle" width="110" />
  <img src="./assets/02_thinking.gif" alt="Thinking" width="110" />
  <img src="./assets/03_typing.gif" alt="Typing" width="110" />
  <img src="./assets/04_happy.gif" alt="Happy" width="110" />
  <img src="./assets/05_sleeping.gif" alt="Sleeping" width="110" />
  <img src="./assets/06_picked.gif" alt="Picked up" width="110" />
  <img src="./assets/07_falling.gif" alt="Falling & landing" width="110" />
</p>

> [!TIP]
> ~~While scrolling [tick-tocks](https://en.wikipedia.org/wiki/TikTok), I spotted a [gem-in-eye](<https://en.wikipedia.org/wiki/Gemini_(language_model)>), [captivating](https://en.wiktionary.org/wiki/captivating) [pet](https://en.wikipedia.org/wiki/Pet) [plugin](https://github.com/Miaoshroom/hachimi-deskpet), only to discover it didn't support [windowpanes](https://en.wikipedia.org/wiki/Microsoft_Windows). Driven [furious](https://en.wikipedia.org/wiki/Anger), I angrily whipped out some [Large Lemon Muffins](https://en.wikipedia.org/wiki/Large_language_model) and, within a single [Planck time](https://en.wikipedia.org/wiki/Planck_time), conjured up a bizarre [extra-large serving](https://en.wikipedia.org/wiki/Feces) by [making a wish](https://en.wikipedia.org/wiki/Vibe_coding) right before my [family jewels](https://en.wikipedia.org/wiki/Testicle) exploded.~~

## States

Driven by Antigravity lifecycle hooks:

| State | Trigger |
| :--- | :--- |
| Idle | Default standby state, or on `SessionStart` |
| Thinking | On `PreInvocation` |
| Typing | On `PreToolUse` |
| Happy | On `Stop` with `terminationReason` = `NO_TOOL_CALL` (lasts 6 seconds) |
| Sleeping | After 5 minutes of inactivity |

When multiple sessions are active at the same time, priority is `typing > thinking > happy > idle / sleeping`. A minimum `650 ms` dwell time (`MinStateHoldMs`) holds automatic transitions so brief tool calls don't flash for a single frame. Sessions with no updates for 3 minutes are automatically pruned so a dropped SSH connection won't leave the pet stuck.

## Usage

- **Left-click**: plays a 0.26s squash-and-stretch bounce animation; while sleeping, clicking a random number of consecutive times (3–7 clicks, `≤ 1.5s` apart) wakes the cat up with a little hop.
- **Left-drag (pick up, toss & drop)**: smoothly glides the cat so its scruff aligns to the cursor (triangular outward cat ears, dangling swinging legs, downward-looking eyes, drooping tail) with an adaptive landing-spot indicator (soft dark shadow on light backgrounds, soft pale-lavender glow on dark backgrounds). By default, lifting vertically within `30 px` horizontally snaps back to its exact original spot; dragging beyond `30 px` unlocks the latch so slow releases land in place with zero downward drift, while flicking adds inertia sliding with soft screen-edge bounce. Enable **Gravity Drop to Bottom** in the context menu (`GravityDrop=1`) for parabolic drops to the taskbar edge.
- **Petting & procedural pixel particles**: rubbing the cursor back and forth over the cat's head/upper body briefly triggers Happy with pixel hearts. Sleeping drifts `z / Z` particles upward, Happy spawns hearts, and waking from sleep or finishing a long Antigravity task (`≥ 60s` by default, tunable via `LongTaskSec`) hops with pixel stars.
- **Hover**: shows a custom rounded status pill (status dot + state and active source, e.g. `打字中 · wsl:Ubuntu`), defaulting to a cool light blue-gray palette with Light / Dark / Follow System modes.
- **Tray icon left-click**: toggles show/hide (animation timer stops completely when hidden).
- **Context menu** (right-click the pet or tray icon; custom Win11 rounded card with 2-level grouping):
  - Header showing current state and active cat count
  - Show / Hide, Multi-Cat Mode (spawns one cat per active session, up to 8, auto-despawns when finished)
  - **Appearance & Physics** submenu: Always on Top, Click-Through, Gravity Drop to Bottom, Flip Horizontally, Scale (`0.75×`–`2.0×`), Light / Dark / Follow System theme
  - **State Preview** submenu: preview all 7 states / return to auto
  - Start with Windows (`HKCU\Software\Microsoft\Windows\CurrentVersion\Run`), Exit

## Agent-Assisted Deployment

In Antigravity or another terminal-capable coding agent, send:

```text
Please follow DEPLOY.md in https://github.com/kswag72/hachimi-pet to deploy and verify hachimi-pet for me.
```

## Deployment

### Option 1: Prebuilt Release (recommended, no build tools required)

Both executables are compiled with zero CRT dependencies — no MSVC, Windows SDK, Python, or VC++ redistributable needed:

1. Download and extract `hachimi-deskpet-win-x64.zip` from GitHub Releases.
2. Run `.\scripts\install-local.ps1` in the extracted folder to install the Windows (and WSL2) hook plugin.
3. Run `hachimi-deskpet.exe`.

> Because the executables are not code-signed, Windows SmartScreen may show a warning on first launch ("More info → Run anyway"). You can also build from source below.

### Option 2: Offline Build from Source

Requirements:
- MSVC 2022 (BuildTools or Visual Studio) + Windows SDK `10.0.22621.0`
- Python 3 + Pillow (build time only, used to bake `assets/*.gif` into `src/pet_assets.h`)

The repository includes all 7 animated GIF sprites, so you can build offline, install the local plugins, and launch in one command:

```powershell
.\build.ps1 -Install -Run
```

Or step by step:

```powershell
# 1. Build (add -SkipBake when only editing C source)
.\build.ps1

# 2. Install local Antigravity plugins (Windows + WSL2 Ubuntu)
#    Optional flags: -WslDistro <name> / -SkipWsl
.\scripts\install-local.ps1

# 3. Launch the pet
.\hachimi-deskpet.exe
```

Plugin install paths:
- Windows: `%USERPROFILE%\.gemini\config\plugins\hachimi-deskpet\`
- WSL2: `~/.gemini/config/plugins/hachimi-deskpet/` (direct connection to host `127.0.0.1:47832` requires `networkingMode=mirrored` in `.wslconfig`)

### SSH Remote Linux Setup

```powershell
.\scripts\deploy-remote.ps1 <ssh-host>
```

Then add reverse port forwarding under the matching `Host` entry in `~/.ssh/config` (or pass `-ConfigureSshConfig` to let the script add it):

```sshconfig
Host <ssh-host>
    RemoteForward 127.0.0.1:47832 127.0.0.1:47832
    ExitOnForwardFailure no
```

Reconnect SSH for it to take effect. All hook clients enforce a 150 ms connect/send timeout and always output `{}` with exit code `0`, so Antigravity is never blocked even if the deskpet is closed or unreachable.

## Configuration

Settings are stored in `hachimi-deskpet.ini` next to `hachimi-deskpet.exe`:

```ini
[Settings]
X=2388
Y=1220
Scale=1.00
AlwaysOnTop=1
ClickThrough=0
GravityDrop=0
FlipX=0
MultiCat=0
Theme=0
Port=47832
IdleToSleepTimeout=300
StaleSessionTimeout=180
MinStateHoldMs=650
LongTaskSec=60
```

- Set `HACHIMI_PORT` to override the listener port. Hook clients also accept `HACHIMI_HOST`, `HACHIMI_PORT`, and `HACHIMI_SRC`.
- `GET http://127.0.0.1:47832/status` returns the current state as JSON for quick debugging.

## Implementation Notes

- Pure Win32 C linked with `/NODEFAULTLIB`: `hachimi-deskpet.exe` (~62.0 KB) depends only on 6 Windows system DLLs (`COMCTL32.dll` removed), and `hachimi-hook.exe` (~5.5 KB) depends only on `KERNEL32.dll` and `WS2_32.dll`.
- Uses a single 32-bit premultiplied BGRA `CreateDIBSection`, nearest-neighbor scaling, `UpdateLayeredWindow`, and `PER_MONITOR_AWARE_V2` DPI awareness; both the context menu and hover status pill are custom-drawn with dynamic `dwmapi.dll` Win11 rounded corners and theme adaptation.
- At build time, the 7 GIFs are losslessly packed on their exact 2×2 pixel grid as palette-indexed frames together with palettes and frame tables into a single Windows native LZMS blob (~12.5 KB). At startup, `cabinet.dll` is loaded to decompress it once and unloaded immediately.

## Project Structure

```text
.
├── .github/workflows/release.yml
├── build.ps1
├── DEPLOY.md
├── LICENSE
├── README.md
├── README.en.md
├── assets/
│   ├── 01_idle.gif
│   ├── 02_thinking.gif
│   ├── 03_typing.gif
│   ├── 04_happy.gif
│   ├── 05_sleeping.gif
│   ├── 06_picked.gif
│   └── 07_falling.gif
├── src/
│   ├── hachimi-deskpet.c
│   ├── hachimi-hook.c
│   └── hachimi-deskpet.rc
├── tools/
│   ├── bake_assets.py
│   └── gen_pickup_gifs.py
├── plugin/
│   ├── plugin.json
│   ├── hooks.win.json
│   ├── hooks.linux.json
│   ├── hachimi-hook.sh
│   └── assets/logo.png
└── scripts/
    ├── install-local.ps1
    └── deploy-remote.ps1
```

## Credits & License

- **License**: Source code is licensed under the [GNU General Public License v3.0](./LICENSE), matching the reference repository.
- **Reference**: State machine, interaction design, and foot-anchor alignment rules are based on [Miaoshroom/hachimi-deskpet](https://github.com/Miaoshroom/hachimi-deskpet) (GPL-3.0).
- **Asset Notice**: `assets/01_idle.gif`–`05_sleeping.gif` are converted from the WebP sprites in [Miaoshroom/hachimi-cats](https://github.com/Miaoshroom/hachimi-cats) (earliest found source: [@ShuhengWen on X](https://x.com/ShuhengWen/status/2134706890810782071)), and `06_picked.gif` / `07_falling.gif` are style-matched companion animations for pick-up and landing. Copyright of the base cat sprites remains with the original creators; these assets are **excluded from the GPL-3.0 license** and included for personal, non-commercial use only. Contact to remove if there are any copyright concerns.
