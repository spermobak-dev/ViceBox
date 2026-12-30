<div align="center">

# 🎮 VICEBOX — GTA VI 3D TV Console & Smartphone Apps

**Play real PC games — including *GTA: Vice City*, Unity DX11, and Vulkan/OpenGL/DX9-12 titles — directly on Jason's in-world 3D television, AND watch TikTok & YouTube / YouTube Shorts right on Jason's 3D phone in GTA VI (VODKA, Vodka Continued, TEQUILA, LARP/LMB, Anachronic + VISE).**

[![Platform](https://img.shields.io/badge/Platform-Windows%20x64-0078D6?style=for-the-badge)](https://github.com/)
[![Runtime](https://img.shields.io/badge/GTA%20VI-VODKA%20%7C%20Continued%20%7C%20TEQUILA%20%7C%20LARP%20%2B%20VISE-FF2A85?style=for-the-badge)](https://github.com/)
[![Graphics](https://img.shields.io/badge/Engines-DirectX%208%20%26%20DirectX%2011-16C8E8?style=for-the-badge)](https://github.com/)
[![License](https://img.shields.io/badge/License-MIT-22C55E?style=for-the-badge)](LICENSE)

**English** | **[Русский (docs/README_RU.md)](docs/README_RU.md)**

</div>

---

## 🎬 Gameplay Demos

<div align="center">

### 📱 New in v1.3.0 — TikTok & YouTube / Shorts on Jason's 3D Phone (`VicePhone`)

[![ViceBox v1.3.0 — YouTube Shorts & TikTok on Jason's 3D Phone in GTA VI](docs/demo_phone.webp)](docs/demo_phone.mp4)

*Real-time YouTube Shorts & TikTok rendered directly onto Jason's 3D smartphone screen in GTA VI — click preview or download full video with sound.*  
▶ **[In-Repo Video (`docs/demo_phone.mp4`)](docs/demo_phone.mp4)** | **[GitHub Release (`ViceBox-v1.3.0-phone-demo.mp4`)](https://github.com/spermobak-dev/ViceBox/releases/download/v1.3.0/ViceBox-v1.3.0-phone-demo.mp4)** | **[Mirror — GTA HUB](https://git.gtahub.st/spermobak/ViceBox/releases/download/v1.3.0/ViceBox-v1.3.0-phone-demo.mp4)**

---

### 📺 3D TV Console — GTA: Vice City on Jason's Television

[![ViceBox — GTA: Vice City on Jason's 3D TV in GTA VI](docs/demo.webp)](https://github.com/spermobak-dev/ViceBox/releases/download/v1.2.0/ViceBox-v1.2.0-demo.mp4)

*Real-time GTA: Vice City running directly on Jason's in-world 3D TV inside GTA VI — click preview for full 1080p60 video with sound.*  
▶ **[Full Video 1080p60 — GitHub (`ViceBox-v1.2.0-demo.mp4`)](https://github.com/spermobak-dev/ViceBox/releases/download/v1.2.0/ViceBox-v1.2.0-demo.mp4)** | **[Mirror — GTA HUB](https://git.gtahub.st/spermobak/ViceBox/releases/download/v1.2.0/ViceBox-v1.2.0-demo.mp4)**

</div>

---

## ✨ Features

- **📱 TikTok & YouTube / YouTube Shorts on Jason's 3D Phone (`vice_phone.asi` + `VicePhoneWeb.exe`)** — Registers native TikTok and YouTube app icons directly on Jason's smartphone home screen, binds a live RAGE9 script RenderTarget straight onto the 3D handset in Jason's hand (complete with 3D perspective, glass reflections, and hand occlusion), and streams smooth WebView2 video via Shared Memory + WGC with keyboard, mouse cursor (`F7`/`MMB`), zoom (`Z`), proxy/VPN support, and XInput gamepad controls.
- **True 3D In-World TV Display Replacement** — Hooks GTA VI's `Bink2Scarlett.dll` IAT (12/12 hooks including `BinkGoto`) and streams live YUV420p frames straight onto Jason's 3D TV RenderTarget (`0xA928F050`), complete with in-world lighting, reflections, and perspective. Powered by **single-slot Bink ping-pong** (halving RAM/GPU bandwidth), **auto-calibrated Bink2 YUV color matrix**, **SSE2 + non-temporal streaming stores**, **MMCSS RAGE Bink thread boost**, and **non-blocking 3-slot D3D11/WGC staging**.
- **Interactive 3D TV Game Launcher** — Sit down at Jason's console and pick from up to **8 PC games or apps** rendered directly on the TV screen using keyboard, mouse, or gamepad.
- **Game and desktop capture**
  - **Vulkan / OpenGL / DX9, 10, 12** captures the client area of a windowed or borderless game with Windows Graphics Capture. It preserves the window size and fits large frames into the 1920×1080 buffer. No proxy DLL is installed.
  - `d3d8.dll` + `dinput8.dll` (32-bit) for classic DirectX 8 titles like **GTA: Vice City** (`gta-vc.exe`) with zero-lag single staging, GPU/CPU priority boost, instant keyboard/mouse forwarding, and native DirectInput8 gamepad passthrough.
  - `dxgi.dll` (64-bit) with non-blocking 3-slot `D3D11_MAP_FLAG_DO_NOT_WAIT` staging, `SetGPUThreadPriority(7)`, and synthetic Win32 RawInput (`WM_INPUT`) for modern **DirectX 11 / Unity** games.
  - **WGC Window Capture mode** (Windows.Graphics.Capture D3D11 async staging + SSE2 BGRA→RGBA with automatic `PrintWindow` fallback, no proxy DLL needed) for browsers (Chrome, Edge, Brave, Firefox) and regular Windows desktop apps.
- **Full Gamepad Support & Native TV Game Blocker** — Navigate both the 3D TV Launcher and `F12` Settings Menu with a controller, use hold combos (`LB+Start` Fullscreen, `LB+Y` Picker, `RB+Back` Settings, `LB+Back` Stop), pass native DirectInput8/XInput directly to console games, and automatically block GTA VI's built-in TV mini-games while sitting at the console (`R` / `B` still stands Jason up).
- **100% Transparent Standalone Mode** — Proxy DLLs stay completely inactive when you launch your games normally outside GTA VI (activated only when `MOD4VC_EMBEDDED=1`).
- **Seamless Fullscreen & Native GTA VI HUD** — Toggle fullscreen (`PgUp`) at any time, with bottom-right prompts styled to match GTA VI's native console HUD (built for **VISE v1.0.1 / ABI 1.10**, including external D3D11 HUD rendering under DLSS Frame Generation).
- **In-Game Settings & Keybind Editor (`F12`)** — Live FPS/resolution/gamepad telemetry, FPS cap, optional TV FPS stabilizer, brightness, aspect ratio, Zero-Decode fast path, live RU/EN language toggle, and custom key rebinding with full mouse & gamepad support.
- **Redesigned GUI Launcher (`ViceBoxLauncher.exe`)** —
  - Clean obsidian hardware UI with single-line navigation, auto-detection of **VODKA / Vodka Continued / TEQUILA / LARP (LMB) / Anachronic / Flamingo** (automatically launching `vodka-launcher.exe` when present).
  - **Built-in Full Auto-Updater (GitHub + GTAHub Mirror + VISE)** — Automatically checks and updates **ViceBox** (launcher + `.asi` + all proxy DLLs) from GitHub with seamless failover to the **GTAHub (`git.gtahub.st`)** mirror, AND checks/installs **VISE** updates with SHA-256 verification in one click.
  - Save a separate capture method for each of up to 8 games or browsers.
  - **One-click Mod Enable / Disable toggle** (uses VISE's native `plugins/.disabled/` folder — restores vanilla GTA VI cleanly without losing settings).
  - **Instant RU / EN language switcher** synced between the GUI launcher and the in-game 3D TV / HUD.

---

## 🏗️ Architecture

```mermaid
flowchart LR
    GUI["ViceBoxLauncher.exe<br/>(WPF .NET 10 GUI)"] -- "Writes vc_console.ini<br/>Deploys .asi & proxy DLLs" --> Plugin

    subgraph GTAVI["GTA VI Process (VODKA + VISE x64)"]
        Plugin["vc_console.asi<br/>Bink2 IAT Hooks + 3D TV UI<br/>+ Input Isolation"]
        TV["Jason's 3D TV<br/>(Bink2 YUV420p RenderTarget)"]
        Plugin -- "Zero-Decode Fast YUV" --> TV
    end

    subgraph IPC["Shared Memory IPC"]
        FB["Local\\Mod4ViceCity_FrameBuf_v1<br/>(Double-Buffered RGBA8 up to 1080p)"]
        IN["Local\\Mod4ViceCity_Input_v1<br/>(Keyboard / Mouse / Gamepad)"]
    end

    subgraph Child["Embedded Child Game Process"]
        DX8["d3d8.dll + dinput8.dll<br/>(32-bit DX8 Proxy)"]
        DX11["dxgi.dll<br/>(64-bit DX11 + RawInput Proxy)"]
    end

    Plugin <-- "Reads frames / Writes input" --> FB
    Plugin <-- "Forwards KBM & XInput" --> IN
    FB <-- "Captures backbuffer" --> DX8
    FB <-- "Captures swapchain" --> DX11
    IN --> DX8
    IN --> DX11
```

---

## 🚀 Quick Start (Using GUI Launcher)

1. Make sure your GTA VI runner (**VODKA**, **Vodka Continued**, **TEQUILA**, **LARP / LMB**, **Anachronic**, etc.) and **VISE** (`vise_core.dll`) are installed.
2. Run **`ViceBoxLauncher.exe`** (from `build/` after building, or from a release archive).
3. **Select your runner folder** (or click **Auto**).
4. **Add your game `.exe`** (e.g. `gta-vc.exe` or a 64-bit DX11/Unity game) via **Select .exe...** or the **Console Games** tab.
   - The launcher checks imports and architecture for DX8 x86 and DX11 x64 proxies. Unknown renderers default to game capture. For a game with multiple renderers, select **Edit → Capture method → Vulkan / OpenGL / DX9, 10, 12** and use windowed or borderless mode in the game. This setting controls capture only. It does not change the renderer.
   - Exclusive fullscreen and games that pause in the background or require raw input may not work. The capture mode forwards standard Windows keyboard and mouse messages. For manual INI setup use `game0_capture = game` (other values are `dx8`, `dx11`, `window`).
5. Choose your language (**RU** / **EN**) in the top-right bar and click **Install / Apply Changes**.
6. Click **Launch GTA VI (VODKA)**, walk up to Jason's console, and sit down!

> **Want to play vanilla GTA VI?** Just flip the **Mod Status** switch in the left sidebar of `ViceBoxLauncher.exe` to **OFF** (moves `vc_console.asi` to `plugins/.disabled/` without deleting your game list or settings).

---

## ⌨️ Default In-Game Controls

All hotkeys are conflict-free with VODKA & VISE defaults and can be customized in **`ViceBoxLauncher.exe`** or directly inside GTA VI via **`F12`**.

| Key | Action |
|---|---|
| `Home` | Open / close 3D TV Game Launcher |
| `F12` | Open / close In-Game Mod Settings & Keybinds Menu |
| `PgDn` | Toggle 3D In-World TV (Bink2) / 2D Overlay mode |
| `End` | Stop running console game (or hold `LB + Back` on gamepad) |
| `PgUp` | Toggle Fullscreen / Exit Fullscreen |
| `← / →` or `A / D` | Select game card on the 3D TV Launcher |
| `Enter` / `Click` / `(A)` | Launch selected game |
| `Esc` / `(B)` | Close 3D TV Launcher |

### 📱 VicePhone Controls (TikTok & YouTube on Jason's Phone)

| Key / Gamepad | Action |
|---|---|
| Phone Icon / `F9` | Open / toggle TikTok or YouTube on Jason's 3D phone |
| `↑ / ↓` or `D-Pad ↑/↓` | Previous / next video (Shorts & TikTok feed) |
| `Tab` or `LB / RB` | Switch between TikTok, YouTube Shorts, and full YouTube |
| `Y` | Toggle YouTube Shorts / full mobile YouTube (`m.youtube.com`) |
| `Z` / `F8` | Toggle zoomed phone view |
| `F7` / `Middle Click` | Toggle interactive mouse cursor mode on the phone screen |
| `F10` | Open / hide interactive desktop WebView window (for login / search) |
| `Space` / `Enter` / `(A)` | Play / pause |
| `M` / `(Y)` | Mute / unmute |
| `L` / `(X)` | Like video |
| `R` / `H` | Reload page / toggle HUD hints |
| `Esc` / `Backspace` | Close phone app |

---

## 🛠️ Building from Source

### Prerequisites
- **Windows 10 / 11 (x64)**
- **[Zig](https://ziglang.org/)** (`winget install --exact --id zig.zig`) — cross-compiles both 32-bit x86 and 64-bit x64 C++ DLLs/ASI with zero MSVC hassle.
- **VISE Developer SDK** — extract into `./sdk/` so `vise.hpp` is discoverable (or pass `-ViseSdkInclude <path>`).
- **[.NET 10 SDK](https://dotnet.microsoft.com/)** — to build `ViceBoxLauncher.exe` (WPF GUI).

### Build Command
```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

All outputs are placed in `./build/`:
- `vc_console.asi` — 64-bit VISE plugin for GTA VI (3D TV Console)
- `vice_phone.asi` — 64-bit VISE plugin for GTA VI (TikTok & YouTube on Jason's 3D Phone)
- `VicePhoneWeb.exe` — Slim WebView2 host for VicePhone
- `d3d8.dll` & `dinput8.dll` — 32-bit DirectX 8 capture & input proxies (with smooth right-stick camera look)
- `dxgi.dll` — 64-bit DirectX 11 capture & synthetic RawInput proxy
- `ViceBoxLauncher.exe` — Modern WPF GUI launcher & mod manager

---

## 📁 Repository Layout

```text
.
├── src/
│   ├── common/
│   │   └── vc_ipc.h              # Shared-memory framebuffer & input IPC protocol
│   ├── vise_plugin/
│   │   └── vc_console.cpp        # GTA VI VISE plugin (Bink2 3D TV, 3D Launcher, HUD, F12 menu)
│   ├── vice_phone/
│   │   ├── vice_phone.cpp        # GTA VI VISE plugin (TikTok & YouTube on Jason's 3D Phone)
│   │   └── vice_phone_ipc.h      # VicePhone shared-memory frame & input ring IPC
│   ├── vc_proxy/
│   │   ├── d3d8_proxy.cpp        # 32-bit DX8 capture + Win32 keyboard/mouse pump
│   │   ├── d3d8.def
│   │   ├── dinput8_proxy.cpp     # 32-bit DirectInput8 mouse/keyboard/gamepad proxy
│   │   └── dinput8.def
│   └── dx11_proxy/
│       ├── dxgi_proxy.cpp        # 64-bit DX11 SwapChain capture + Unity synthetic RawInput
│       └── dxgi.def
├── tools/
│   └── VicePhoneWeb/             # Slim .NET 10 WebView2 host for VicePhone
├── launcher/
│   └── ViceBoxLauncher/          # WPF (.NET 10) modern GUI mod manager (RU/EN)
├── build.ps1                     # Unified C++ (Zig) + WPF (.NET) build script
├── Install-Mod.ps1               # Optional CLI installer
├── Uninstall-Mod.ps1             # Optional CLI uninstaller
├── vc_console.example.ini        # Clean template configuration (3D TV Console)
├── vice_phone.example.ini        # Clean template configuration (VicePhone)
├── LICENSE                       # MIT License
├── README.md                     # English documentation
└── docs/
    ├── demo.webp                 # 3D TV Console animated preview
    ├── demo_phone.webp           # VicePhone animated preview (v1.3.0)
    ├── demo_phone.mp4            # VicePhone full gameplay video with sound (v1.3.0)
    └── README_RU.md              # Russian documentation
```

---

## 🙏 Credits & Acknowledgments

ViceBox builds upon the open-source SDKs, research, and compatibility layers created by the GTA VI modding community:

- **[VISE (VI Script Extender & Developer SDK)](https://github.com/letilav0/VISE)** by **[letilav0](https://github.com/letilav0)** — Core plugin host (`vise_core.dll`), C++ SDK (`vise.hpp`, `vise_game.hpp`, `vise/game_ui.hpp`), DX12 overlay/HUD API, native catalog (`1.0.2.1`), and `.disabled` plugin management.
- **[ViceHook](https://github.com/0x000NULL/vicehook)** by **Ethan Aldrich ([0x000NULL](https://github.com/0x000NULL))** — Story VM / native research and optional `ViceHook.dll` (`blockGameInput`) input isolation support.
- **[VODKA](https://git.gtahub.st/skuza/vodka)** by **[skuza](https://git.gtahub.st/skuza)** — Primary Windows x64 compatibility layer used for developing and testing ViceBox.
- **[Vodka Continued](https://git.gtahub.st/ClemEsBot1/vodka-continued)** by **[ClemEsBot1](https://git.gtahub.st/ClemEsBot1)** — Community continuation fork of VODKA.
- **[TEQUILA](https://git.gtahub.st/github/recompdev--tequila)** by **recompdev** — Alternative GTA VI compatibility runner.
- **[LARP More Better (LMB)](https://git.gtahub.st/larp-more-better/larp-more-better)** & the **LARP** community — Foundational compatibility layer ecosystem.
- **[Zig](https://github.com/ziglang/zig)** — Cross-compilation toolchain used to build both 32-bit x86 and 64-bit x64 C++ proxies and plugins.
- **[.NET & WPF](https://github.com/dotnet/wpf)** — Framework powering `ViceBoxLauncher.exe`.

---

## ⚠️ Disclaimer

This repository contains **only original open-source mod code and launcher tools**. No copyrighted game files, executables, assets, SDKs, or proprietary binaries are included. You must own legal copies of any games you choose to configure.
