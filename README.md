<p align="center">
  <img src="assets/logo_requiem.png" alt="Requiem" width="460">
</p>

<p align="center">
  <b>Call of Duty: Black Ops II rebuilt for PC — Multiplayer, Zombies, mods and plugins.</b><br>
  A custom black &amp; orange launcher, automatic updates and the <b>Requiem SDK</b> for modders.
</p>

<p align="center">
  <a href="https://github.com/MrJFlol/REQUIEM-Client-Beta-v1.0-/releases/latest">
    <img alt="Latest release" src="https://img.shields.io/github/v/release/MrJFlol/REQUIEM-Client-Beta-v1.0-?style=for-the-badge&label=build&color=ff6a00&labelColor=050403">
  </a>
  <img alt="Platform" src="https://img.shields.io/badge/platform-Windows%20x64-ff6a00?style=for-the-badge&labelColor=050403">
  <img alt="Launcher" src="https://img.shields.io/badge/launcher-PySide6%20%2F%20Qt-ff6a00?style=for-the-badge&labelColor=050403">
  <img alt="License" src="https://img.shields.io/badge/license-MIT-ff6a00?style=for-the-badge&labelColor=050403">
</p>

<p align="center">
  <a href="#-download"><b>Download</b></a> ·
  <a href="#-features"><b>Features</b></a> ·
  <a href="#-requiem-sdk--plugins"><b>Requiem SDK</b></a> ·
  <a href="#-latest-build"><b>Latest build</b></a> ·
  <a href="#-repository-layout"><b>Repository</b></a>
</p>

---

## 🔥 What is Requiem?

**Requiem** is a PC rebuild of the Black Ops II client with its own launcher and online layer. You keep your own Black Ops II game files; Requiem brings the client, the launcher, the servers browser, the Zombies globe, the mod loader and native plugin support.

> **No game assets are distributed here.** Requiem ships the client and the launcher only. The first time you press Play, the launcher asks for your Black Ops II install folder (the folder with `zone\` and `sound\`).

---

## ⬇️ Download

Grab the newest installer from **[Releases → Latest](https://github.com/MrJFlol/REQUIEM-Client-Beta-v1.0-/releases/latest)**.

| File | What it is |
| --- | --- |
| **`RequiemSetup.exe`** | Recommended. One-click installer for Windows 10/11 x64. Installs to `%LOCALAPPDATA%\Requiem\t6` — no admin rights needed. Creates Desktop and Start Menu shortcuts. |
| **`RequiemSetup.msi`** | Windows Installer package with the same content, for people who prefer MSI / managed deployment. |
| **`RequiemSDK-Example-x64.zip`** | Optional. Prebuilt example plugins — x64 (`requiem_example.dll`, `otherclients_example.dll`) and x86 (`requiem_example_x86.dll`, `otherclients_example_x86.dll`) — plus the headers. Drop the DLL(s) in `storage\t6\plugins` and start a local match. |

**After installing**

1. Open **Requiem**.
2. Pick your **Black Ops II game folder** when the launcher asks.
3. Choose **Multiplayer** or **Zombies** and press **Play**.

The launcher checks for updates on every start and can update itself in place (download → SHA-256 check → swap → relaunch, with rollback on failure).

> **Automatic updates are paused for now.** If you have **launcher 2.0.38 or 2.0.39** (build 47/48), download and run **`RequiemSetup.exe`** from the latest release to move to build 51. See [Latest build](#-latest-build).

---

## ✨ Features

<table>
<tr>
<td width="50%" valign="top">

### 🎮 Launcher
- Custom black &amp; orange Black Ops II look, frameless window, intro video.
- Music with a soft volume curve — always starts at **25%**.
- English, Português and Español.
- Graphics API switch (**DX11 / Vulkan**), FOV and in-game settings synced both ways.
- File **integrity manifest** and server **gate**: a modified or outdated build is caught before Play.
- **Self-updater** with verified downloads.

</td>
<td width="50%" valign="top">

### 🌐 Online
- **UNC matchmaking** for Multiplayer and Zombies (playlists, map/mode vote, ready-up).
- **Server browser** and direct join, with mod/plugin identity checks.
- **Host Match / Custom Games**, party and lobby flows.
- Achievements, barracks, create-a-class, scorestreaks.
- Cross-play friendly: servers without mods/plugins stay open to other builds.

</td>
</tr>
<tr>
<td valign="top">

### 🧟 Zombies
- **Map globe** selection with the stock flow.
- Host lobby with **READY UP** and **TIMED** lobby types, **EDIT GAME RULES** (shows the selected map's globe icon) and **CHANGE MAP** back to the globe.
- Tranzit, Survival, Grief and Turned modes.
- Rolling Mayhem support (mod stack).

</td>
<td valign="top">

### 🎬 Theater &amp; COD TV
- Record matches and watch your **local films** in Theater / COD TV.
- Screenshots and profile shots from playback.
- Stock Theater lobby with local film selection.

</td>
</tr>
<tr>
<td valign="top">

### 🧩 Mods
- Mod loader with **mod stacking** (`mods/<folder>`).
- Server browser mod gate: only allowed file types are downloaded, with size + SHA-256 checks.
- Server list marks modded, plugin and script hosts.

</td>
<td valign="top">

### 🔌 Plugins — Requiem SDK
- Native plugin host with **Requiem SDK v1**: x64 DLLs in-process, x86 DLLs through the bundled 32-bit helper.
- **Other clients SDK v1** compatibility: the same host loads both ABIs.
- Logging, GSC functions/methods, client commands, scheduler and 9 callbacks.
- Runs on **local matches** and in **guest sessions** (the same DLLs) — never in matchmaking, never on remote servers.

</td>
</tr>
</table>

---

## 🔌 Requiem SDK &amp; Plugins

Requiem ships a real plugin host. A plugin is a Windows **DLL — x64 or x86** — placed in `storage\t6\plugins` (the launcher links `runtime\mp\plugins` and `runtime\zm\plugins` to that folder). x64 DLLs load inside the client; x86 DLLs load in the bundled **`rqm_plugin_host_x86.exe`** helper (same API, out of process, started only when the folder has x86 DLLs). The host loads up to 16 DLLs per architecture and exposes a small, stable v1 API.

**Where everything lives in this repository**

| Path | Contents |
| --- | --- |
| [`sdk/requiem-sdk/include/requiem_sdk.hpp`](sdk/requiem-sdk/include/requiem_sdk.hpp) | Main SDK (`requiem::sdk`) |
| [`sdk/otherclients-sdk/otherclients_sdk.hpp`](sdk/otherclients-sdk/otherclients_sdk.hpp) | Other clients v1 SDK compatibility header (`otherclients::sdk`) |
| [`sdk/examples/`](sdk/examples) | Native and other-clients-compat example plugins with build scripts |
| [`sdk/README.md`](sdk/README.md) | Modder quick start: contract, interfaces, folder, build |
| [`docs/PLUGINS.md`](docs/PLUGINS.md) | Full plugin-system guide: lifecycle, hooks, identity, security |
| [`source/plugin-host/`](source/plugin-host) | Plugin host implementation used by the client (reference source) |

**A minimal plugin**

```cpp
#include <requiem_sdk.hpp>

class my_plugin final : public requiem::sdk::plugin
{
public:
    const char* plugin_name() override { return "My Plugin"; }
    const char* plugin_author() override { return "You"; }
    bool is_game_supported(requiem::sdk::game game) override { return game == requiem::sdk::game::t6; }

    void on_startup(requiem::sdk::iinterface* api, requiem::sdk::game) override
    {
        api->logging()->info("My Plugin loaded");
        api->scheduler()->every(
            []() -> requiem::sdk::interfaces::scheduler::evaluation {
                return requiem::sdk::interfaces::scheduler::reschedule;
            },
            1000, requiem::sdk::interfaces::scheduler::thread::game);
    }

    void on_shutdown() override {}
};

REQUIEM_API std::uint32_t requiem_sdk_version() { return REQUIEM_SDK_VERSION; }
REQUIEM_API requiem::sdk::plugin* on_initialize() { static my_plugin p; return &p; }
```

Build it as x64 (clang-cl or MSVC):

```bat
clang-cl /LD /O2 /std:c++17 /I sdk\requiem-sdk\include ^
    sdk\examples\requiem_example\dllmain.cpp /Fe:requiem_example.dll
```

Copy the DLL to `%LOCALAPPDATA%\Requiem\t6\storage\t6\plugins\`, start a local match, and the console/log shows:

```
[plugins] loading from ...\plugins (N DLL(s) found)
[plugins] requiem_example.dll: Requiem SDK Example (Requiem SDK v1)
[plugins] Requiem SDK Example startup
[plugins] 1 plugin(s) active
```

**When plugins run**

- ✅ Local listen server started from your own client (`G_InitGame`).
- ✅ Guest session: joining a private (non-matchmaking) listen host that runs the same plugin DLLs (same `rplug` fingerprint) runs the same plugin set for that match; it ends with the match.
- ❌ No matchmaking sessions, no dedicated server, no remote server with a different plugin set.
- ❌ DLLs are **never** downloaded automatically. Players joining a host that runs plugins must have the same DLLs installed; the server checks a plugin fingerprint (`rplug`) during the handshake.

Read [`docs/PLUGINS.md`](docs/PLUGINS.md) for the complete lifecycle, callback list, limits and security model.

---

## 📦 Latest build

The newest build is always on the **[Releases](https://github.com/MrJFlol/REQUIEM-Client-Beta-v1.0-/releases/latest)** page — this repository keeps only the latest build.

**Build 51 — Launcher 2.0.42**

- **Plugins on the 64-bit client — x64 and x86:** x64 DLLs load in the client as before; **x86 (32-bit) plugin DLLs** now work too. The client starts the bundled `rqm_plugin_host_x86.exe` helper (out of process) only when `storage\t6\plugins` has x86 DLLs, and forwards logging, GSC functions/methods, client commands, scheduler and callbacks over a local pipe with bounded timeouts. Both ABIs can run side by side in the same folder.
- **Guest sessions:** a player who joins a private listen host with the same plugin DLL set (same `rplug` fingerprint) runs the same plugins for that match, like a solo host, and the session ends when the match ends. A different DLL set (missing, extra or renamed DLL) is still refused with a clear message, and a host without plugins never starts the guest's plugins. Tested with direct connect (`connect <ip>`); the server browser path is described in `docs/PLUGINS.md`.
- **No more "Missing: steam_api.dll / localization.txt":** the 64-bit client does not use the 32-bit `steam_api.dll` (it only delay-loads the optional `steam_api64.dll`/`binkw64.dll`), so the launcher no longer asks for it and no longer refuses a game folder without it. When `localization.txt` is missing, the client and the launcher create the standard English file automatically.
- **Host handoff tested with more players:** 64-bit host handoff (crash and pause-leave) with 3 and 4 clients, with 32-bit guests in the match, with bots, and in unlimited mode (the migrated match keeps its network mode and seats).
- **Online on 64-bit:** server browser list (`servers`, `indexstatus`), public and PIN-locked lobbies (`joinserver <id> [pin]`), direct `connect` and the online lobby self-test tested against the local indexer.
- **From build 50:** host handoff between 32-bit and 64-bit players and the unlimited-match handoff plan (`UMB3`/`UMS2`); bots keep seat, weapon and score across a handoff; safer installer and self-updater (keeps `runtime`, never follows junctions, checks free disk space); `RequiemSetup.exe` upgrades an existing installation without touching config, logs, storage or crash dumps.
- **Automatic updates are paused:** the in-app updater stays off for now. If you are on **launcher 2.0.38 / 2.0.39** (build 47/48), download and run **`RequiemSetup.exe`** from this release instead of using the old updater.
- **From build 48:** 64-bit engine type fixes (AI secondary-target threat, party/team assignment sizes and rankings, league and party skill math, flame-damage timings, minigun turret spin, broad-phase sort values, bad-place angle, DObj radius in entity link, sight traces and killcam/demo).

---

## 🗂️ Repository layout

```
.
├── README.md                     this page
├── LICENSE                       MIT
├── assets/
│   └── logo_requiem.png          Requiem title art (launcher logo)
├── sdk/
│   ├── README.md                 modder quick start
│   ├── requiem-sdk/include/      requiem_sdk.hpp
│   ├── otherclients-sdk/         otherclients_sdk.hpp (v1 ABI compatibility)
│   └── examples/
│       ├── requiem_example/      native Requiem SDK example + build.bat
│       └── otherclients_compat_example/  other clients v1 SDK style example + build.bat
├── docs/
│   └── PLUGINS.md                plugin system guide (lifecycle, hooks, security)
└── source/
    └── plugin-host/              plugin host reference source (C++17, Win32, x64 host + x86 helper bridge)
```

---

## 🛠️ Build a plugin (Windows x64 or x86)

Requirements: **Windows 10/11 x64** and a C++ toolchain — **LLVM clang-cl** or **Visual Studio 2022** (`cl.exe`). The same headers build **x64** plugins (loaded by the client) and **x86** plugins (loaded by the bundled `rqm_plugin_host_x86.exe` helper).

```bat
:: Native Requiem SDK plugin
cd sdk\examples\requiem_example
build.bat
:: -> requiem_example.dll

:: Other clients v1 SDK style plugin (same host, compatibility ABI)
cd ..\otherclients_compat_example
build.bat
:: -> otherclients_example.dll
```

For an **x86 plugin**, compile the same source with a 32-bit toolchain (for example `clang-cl --target=i686-pc-windows-msvc /LD /O2 /std:c++17 ...`); the DLL goes in the same `storage\t6\plugins` folder.

Install: copy the DLL into `%LOCALAPPDATA%\Requiem\t6\storage\t6\plugins\`. See [`sdk/examples`](sdk/examples) for both examples and [`docs/PLUGINS.md`](docs/PLUGINS.md) for every interface.

---

## 📋 Requirements

- **Windows 10 / 11 x64** with a DirectX 11 or Vulkan capable GPU.
- Your own **Call of Duty: Black Ops II** game files (`zone\`, `sound\`, …). Game assets are not included.
- Internet connection for updates, matchmaking and the server browser.

---

## ⚖️ Legal

Requiem is a fan-made, non-commercial project. It is **not affiliated with or endorsed by** Activision, Treyarch or any of their partners. *Call of Duty* and *Black Ops II* are trademarks of Activision Publishing, Inc. Game assets are not distributed here.

The launcher, SDK and plugin host source in this repository are released under the **MIT License** — see [`LICENSE`](LICENSE).
