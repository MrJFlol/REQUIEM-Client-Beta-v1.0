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
| **`RequiemSDK-Example-x64.zip`** | Optional. Prebuilt x64 example plugins (`requiem_example.dll`, `otherclients_example.dll`) plus the headers. Drop the DLL in `storage\t6\plugins` and start a local match. |

**After installing**

1. Open **Requiem**.
2. Pick your **Black Ops II game folder** when the launcher asks.
3. Choose **Multiplayer** or **Zombies** and press **Play**.

The launcher checks for updates on every start and can update itself in place (download → SHA-256 check → swap → relaunch, with rollback on failure).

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
- Native x64 plugin host with **Requiem SDK v1**.
- **Other clients SDK v1** compatibility: the same host loads both ABIs.
- Logging, GSC functions/methods, client commands, scheduler and 9 callbacks.
- Plugins run **only on your own local matches** — never in matchmaking, never on remote servers.

</td>
</tr>
</table>

---

## 🔌 Requiem SDK &amp; Plugins

Requiem ships a real plugin host. A plugin is a Windows **x64 DLL** placed in `storage\t6\plugins` (the launcher links `runtime\mp\plugins` and `runtime\zm\plugins` to that folder). The host loads up to 16 DLLs at the start of a **local listen server** and exposes a small, stable v1 API.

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
- ❌ No matchmaking sessions, no dedicated server, no remote server joins.
- ❌ DLLs are **never** downloaded automatically. Players joining a host that runs plugins must have the same DLLs installed; the server checks a plugin fingerprint (`rplug`) during the handshake.

Read [`docs/PLUGINS.md`](docs/PLUGINS.md) for the complete lifecycle, callback list, limits and security model.

---

## 📦 Latest build

The newest build is always on the **[Releases](https://github.com/MrJFlol/REQUIEM-Client-Beta-v1.0-/releases/latest)** page — this repository keeps only the latest build.

**Build 47 — Launcher 2.0.38**

- **Launcher crash fixed for real:** the self-guard woke up right after a Windows file dialog closed and killed the launcher while the shell extension DLL (MEGAsync, OneDrive, 7-Zip, TortoiseGit...) was not yet allowed. **Select Folder** and **Cancel** both crashed. The guard now stays paused until those modules are allowed.
- **64-bit engine fixes (from the RME report):** occluders enabled on PC, light-grid crash near the Crazy Place (Origins), effect lighting read as 16-bit indices, free-camera fog and detail, collision brush contents copied as bits, faster map loads with `r_vsync 1`, and the `T6.LegacyMenu` alias for older menu mods.
- **From build 46:** softer launcher music that always starts at **25%**, COD TV no longer shows `map_vote_set_votes_and_maps is not transcribed yet`, and the Requiem SDK plugin host.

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
    └── plugin-host/              plugin host reference source (C++17, Win32)
```

---

## 🛠️ Build a plugin (Windows x64)

Requirements: **Windows 10/11 x64** and an x64 C++ toolchain — **LLVM clang-cl** or **Visual Studio 2022** (`cl.exe`).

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
