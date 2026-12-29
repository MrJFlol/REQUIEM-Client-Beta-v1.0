# Requiem plugin system

This guide describes how the Requiem client (`blackops2_client.exe` and `blackops2_zm.exe`, Windows x64) hosts native plugins, what a plugin can do, and the rules that keep matchmaking and other players safe.

## 1. Summary

- **Requiem SDK v1 is the primary API** (`requiem::sdk`, header [`sdk/requiem-sdk/include/requiem_sdk.hpp`](../sdk/requiem-sdk/include/requiem_sdk.hpp)). A native plugin exports `requiem_sdk_version() == 1` and `on_initialize()`.
- **Other clients v1 SDK is ABI/source compatibility** (`otherclients::sdk`, header [`sdk/otherclients-sdk/otherclients_sdk.hpp`](../sdk/otherclients-sdk/otherclients_sdk.hpp)). No `requiem_sdk_version` export → the plugin is loaded as a v1 compatibility plugin.
- **x64 and x86 DLLs both load.** x64 DLLs run inside the client process; x86 DLLs run in the bundled 32-bit helper `rqm_plugin_host_x86.exe` (same API, out of process). Both architectures can be mixed in the same folder.
- **Plugins run on local listen servers** owned by the player (`G_InitGame`, not dedicated, not matchmaking) **and in guest sessions**: a client that joins a private listen host with the same plugin fingerprint runs the same plugin set for that match.
- **Joining players need the same files**: the host advertises a plugin fingerprint (`rplug`) and the server refuses mismatched clients. No DLL is downloaded automatically.
- **Servers without mods or plugins are unchanged**: no extra keys are sent or required, so older builds and other platforms keep joining.

## 2. Architecture

| Piece | File in this repository | Role |
| --- | --- | --- |
| Plugin host (x64) | [`source/plugin-host/requiem_plugins_notretail.cpp`](../source/plugin-host/requiem_plugins_notretail.cpp), [`requiem_plugins_notretail.h`](../source/plugin-host/requiem_plugins_notretail.h) | Loads DLLs, exposes the v1 interfaces, dispatches callbacks/scheduler/GSC/client commands, computes plugin/mod identity and validates the handshake; also owns the guest session |
| x86 bridge (x64 client) | [`source/plugin-host/requiem_plugins_x86_notretail.cpp`](../source/plugin-host/requiem_plugins_x86_notretail.cpp), [`requiem_plugins_x86_protocol.h`](../source/plugin-host/requiem_plugins_x86_protocol.h) | Starts the x86 helper when the plugins folder has x86 DLLs, owns the two local pipes (overlapped, bounded timeouts), turns registered names into x64 stubs and forwards ticks, events and invokes |
| x86 plugin host helper | [`source/plugin-host/requiem_plugins_x86_helper.cpp`](../source/plugin-host/requiem_plugins_x86_helper.cpp) (the same host compiled with `RP_X86_HELPER`) | `rqm_plugin_host_x86.exe`, shipped next to the client: loads the 32-bit DLLs, runs their callbacks and returns log lines and registrations in the reply outbox |
| Native SDK | [`sdk/requiem-sdk/include/requiem_sdk.hpp`](../sdk/requiem-sdk/include/requiem_sdk.hpp) | `requiem::sdk` |
| Other clients v1 compat | [`sdk/otherclients-sdk/otherclients_sdk.hpp`](../sdk/otherclients-sdk/otherclients_sdk.hpp) | `otherclients::sdk` with the identical v1 vtable prefix |
| Examples | [`sdk/examples/requiem_example`](../sdk/examples/requiem_example), [`sdk/examples/otherclients_compat_example`](../sdk/examples/otherclients_compat_example) | Test plugins using logging, GSC, client commands, scheduler and callbacks |
| Plugin folder | `%LOCALAPPDATA%\Requiem\t6\storage\t6\plugins` | In a managed install the launcher links `runtime\mp\plugins` and `runtime\zm\plugins` to this folder |

### Host entry points (how the client calls the host)

The host is compiled in only for x64 Windows non-Switch builds (`REQUIEM_PLUGINS_ENABLED` in `requiem_plugins_notretail.h`).

| Call site | Host function | When |
| --- | --- | --- |
| Server game init (`G_InitGame`) | `RequiemPlugins_EnsureLoaded_NotRetail()` | Start of a game session |
| Server game shutdown (`G_ShutdownGame`) | `on_game_shutdown` callbacks, then `RequiemPlugins_EndSession_NotRetail()` | End of a game session |
| Frame (client main loop) | `RequiemPlugins_FrameMain_NotRetail()` | Every client frame — scheduler `main` thread |
| Frame (game loop, `G_RunFrame`) | `RequiemPlugins_FrameGame_NotRetail()` | Every game frame — scheduler `game` thread |
| GSC resolver hook | `RequiemPlugins_GetGscFunction_NotRetail`, `RequiemPlugins_GetGscMethod_NotRetail` | Server script instance only |
| `SV_ExecuteClientCommand` | `RequiemPlugins_ClientCommand_NotRetail()` | After retail `ucmds`, before the retail fallback; ignored when `fromOldServer != 0` |
| Game callbacks | `RequiemPlugins_OnGameInit/OnGameShutdown/OnScriptsLoad/OnScriptsExecute/OnPlayerPreConnect/OnPlayerConnect/OnPlayerDisconnect_NotRetail` | Matching game events |
| Client connect packet | `RequiemIdentity_AddConnectKeys_NotRetail()` | `CL_CheckForResend` and split-screen guest connect |
| Server `SVC_Info` / direct connect | `RequiemIdentity_AddServerInfoKeys_NotRetail()`, `RequiemIdentity_CheckConnect_NotRetail()` | `getinfo` replies and `SV_DirectConnect` |
| Server browser / direct join | `RequiemPlugins_InventoryHash_NotRetail()`, `RequiemIdentity_CheckHostInfo_NotRetail()` | Join gate before the mod gate |
| Server browser lobby (`NetDirect_ModGate` / `NetDirect_PartyConnect`) | `RequiemPlugins_NoteLobbyHostPlug_NotRetail()`, `RequiemPlugins_TakeLobbyHostPlug_NotRetail()` | Lobby (party) joins: the listed lobby's `rplug` is remembered at the gate and the guest session starts when the match starts (that path never calls `CheckHostInfo`) |
| Client frame (guest session) | `RequiemPlugins_GuestFrame_NotRetail()` | Starts/ends the guest plugin set with the match state and pumps the `game`-thread scheduler on the main thread |
| Process exit | `RequiemPlugins_Shutdown_NotRetail()` | Before the process leaves |

## 3. Session policy

`RequiemPlugins_HostAllowed_NotRetail()` returns true only when:

- `Com_IsDedicatedBuild_desc()` is false, **and**
- `SV_IsUNCMPMatchmakingUI()` is false (no `net_matchmaking_playlist` / `sv_matchmakingPlaylist`).

When a session is not allowed, `EnsureLoaded` logs `[plugins] disabled for this session (matchmaking or dedicated server)`, stops any state left over from an earlier local match and returns without loading DLLs.

### Lifecycle of a local session

1. `G_InitGame` → `RequiemPlugins_EnsureLoaded_NotRetail()`.
2. Allowed session: list top-level `*.dll` in `<exe dir>\plugins` (alphabetical, up to 32 scanned, 16 loaded; directories and reparse points skipped).
3. For each DLL:
   - read the PE COFF machine field; anything other than `0x8664` (x64) is skipped with `not an x64 DLL (machine ...); skipped`;
   - `LoadLibraryA`;
   - if `requiem_sdk_version` exists it must return `1` (native Requiem plugin); otherwise it is a v1 compat plugin from other clients;
   - `on_initialize` is required and must return a plugin object;
   - `is_game_supported(t6)` must be true;
   - the host logs the plugin name and type, calls `on_startup(interface, t6)`.
4. DLLs already loaded by an earlier local match in the same process are **not loaded again**; `on_startup` is called again with clean tables.
5. After startup the host fires `on_dvar_init` and `on_after_dvar_init` callbacks.
6. `G_ShutdownGame` fires `on_game_shutdown`, then `RequiemPlugins_EndSession_NotRetail()` calls `on_shutdown()` for started plugins and clears GSC, client command, scheduler and callback tables.
7. Process exit calls `RequiemPlugins_Shutdown_NotRetail()`. DLLs are never unloaded with `FreeLibrary` after a successful start.

### x86 plugins (out-of-process helper)

The x64 client cannot load 32-bit DLLs. When the plugins folder also holds x86 DLLs (PE machine `0x14c`), `RequiemPluginsX86_StartSession_NotRetail` starts `rqm_plugin_host_x86.exe` from the client's own folder — a 32-bit build of the same plugin host (`RP_X86_HELPER`). The helper is started **only** when at least one x86 DLL is present: an x64-only setup never pays for, or depends on, another process. Without the helper next to the client the log shows `x86 plugin host helper (rqm_plugin_host_x86.exe) not found; x86 DLLs are skipped` and the x64 DLLs keep working.

The two processes talk over two local named pipes (`\\.\pipe\rqm_x86plug_<pid>_<tick>_in` / `_out`) with the request/reply framing of `requiem_plugins_x86_protocol.h`:

- every request carries a tick (main/game frame), a game/player event, a shutdown, or an INVOKE for one registered GSC function/method or client command;
- every reply carries an outbox: log lines (printed by the client as `[plugins] ...`, from any thread) and the GSC/client-command names the x86 plugins registered — each name becomes a small x64 stub in the client host that calls back into the helper;
- the pipes are overlapped: connect waits at most 5 s and each read/write at most 30 s. A helper that does not attach or stops answering is terminated and its x86 DLLs are dropped for that session (the game keeps running; `x86 plugin host: ... did not connect` / the x64 plugins are unaffected);
- the helper is stopped (`TerminateProcess`) and reaped when the session ends or the client exits.

The API is identical to the in-process host: the same headers, the same v1 ABI, the same limits per process (16 plugins per architecture) and the same lifecycle. The difference is memory: an x86 plugin lives in the 32-bit helper process, so it cannot touch the client's data structures directly — it only uses the SDK interfaces (which is all v1 offers).

### Guest sessions

A client that joins a **private (non-matchmaking) listen host** which runs plugins gets a **guest session** when its installed plugin DLLs have the same fingerprint (`rplug`) the host advertises:

1. Direct connect: `getinfo` → `RequiemIdentity_CheckHostInfo_NotRetail` compares `rplug` with `RequiemPlugins_InventoryHash_NotRetail()`. Same → notes the host has the same plugin set; different → `This server needs Requiem plugins. Put the same DLL files in storage\t6\plugins to join.` and the join is refused.
2. Server browser / lobby path (`joinserver`): `NetDirect_ModGate` compares the listed row's `rplug` with the local fingerprint and notes it; `NetDirect_PartyConnect` consumes that note when the host starts the match. Mismatch: `This lobby runs Requiem plugins. Install the same DLL files in storage\t6\plugins to join.`
3. Once the client is in the match, `RequiemPlugins_GuestFrame_NotRetail` starts the same plugin set for the match: the log shows `[plugins] guest session: loading from ...`, the DLLs start (`guest session: N plugin(s) active with the host's plugin set`) and receive dvar init, a synthetic game init, scripts load/execute and the `game`-thread scheduler pumped from the client frame. x64 DLLs run in the client process, x86 DLLs in the helper.
4. When the match ends (or the host leaves) the session stops: `guest session ended`, `on_shutdown`, tables cleared.

A host without plugins never sends `rplug`, so a client with plugins installed does not start a guest session. Matchmaking sessions never start one either. Split-screen and mod rules are unchanged.

### Interfaces (v1)

**logging** — `info`, `warn`, `error` → `[plugins] ...` in the console/log.

**gsc** — `register_function(name, void())` and `register_method(name, void(entref))` register server GSC builtins. The host answers the script linker and validation; in v1 callbacks receive no arguments and return no value. `entref = { uint16 entnum; uint16 classnum; }`.

**client_command** — `register_client_command(name, void(int client_num))`. The callback runs on the client that sent the command.

**scheduler**

| Method | Behaviour |
| --- | --- |
| `once(cb, thread)` | Run once on the next frame of `thread` |
| `delay(cb, ms, thread)` | Run once after `ms` milliseconds |
| `every(cb, ms, thread)` | Run every `ms` ms while the callback returns `scheduler::reschedule` (return `scheduler::remove` to stop) |
| `on_frame(cb, thread)` | Run every frame |

Threads: `scheduler::thread::main` (client frame) and `scheduler::thread::game` (`G_RunFrame`).

**callbacks** — `on_dvar_init()`, `on_after_dvar_init()`, `on_game_init(levelTime, restart)`, `on_game_shutdown(freeScripts)`, `on_player_pre_connect(clientNum)`, `on_player_connect(clientNum)`, `on_player_disconnect(clientNum)`, `on_scripts_load()`, `on_scripts_execute()`.

**plugin** — `plugin_version()`, `plugin_name()`, `is_game_supported(game)`, `on_startup(interface, game)`, `on_shutdown()`. Native Requiem plugins add `plugin_author()` **after** the v1 prefix so the layout stays identical to the v1 compatibility ABI.

### Limits

| Item | Limit |
| --- | --- |
| Loaded plugins | 16 per host process (x64 client and x86 helper each) |
| DLL files scanned | 32 (x64 and x86 DLLs share the count) |
| GSC functions / methods | 256 each |
| Client commands | 128 |
| Scheduler entries | 128 |
| Callbacks per event | 32 |
| Callback names | 63 characters |

Callbacks that would overflow a table are ignored with a warning. Duplicate GSC/client-command names are ignored with a warning (`already registered; ignored`).

## 4. Requiem SDK vs other clients v1 SDK

| Aspect | Requiem SDK (primary) | Other clients v1 SDK (compatibility) |
| --- | --- | --- |
| Header | `sdk/requiem-sdk/include/requiem_sdk.hpp` | `sdk/otherclients-sdk/otherclients_sdk.hpp` |
| Namespace | `requiem::sdk` | `otherclients::sdk` |
| Version export | `requiem_sdk_version() == 1` (required for native) | absent (that is how the host detects compat) |
| Entry point | `on_initialize()` | `on_initialize()` |
| `plugin` vtable | identical v1 prefix + `plugin_author()` at the end | v1 only |
| `iinterface` / interfaces | identical | identical |
| Detection in host | `requiem_sdk_version` export | absence of that export |
| Build | x64 (clang-cl or MSVC), DLL | x64 (DLL x86 does not load) |
| Example | `sdk/examples/requiem_example` | `sdk/examples/otherclients_compat_example` |
| Lifecycle | same host: local listen server only | same host: local listen server only |

## 5. Join protocol and identity

| Key | Sent by | Content | When |
| --- | --- | --- | --- |
| `rplug` | Host (indexer/getinfo) and client (`connect`) | 32 hex: SHA-256 of `"<lowercase name> <size> <sha256>\n"` lines, alphabetical, first 16 DLLs — the same set the host loads | Host: allowed local session with DLLs in `plugins`. Client: any installed plugin DLL |
| `rmod` | Host and client | Client-mod name from `fs_game mods/<name>` (max 40 chars, `[A-Za-z0-9._-]`, no `..`) | Client mod only (not server-only mods) |
| `rmodhash` | Host and client | 16 hex: SHA-256 of `"<lowercase name> <size>\n"` for each top-level `.ff/.ipak/.iwd/.sabl/.sabs` file, with an overflow marker | Together with `rmod` |
| `modded` | Host (indexer) | `1` when there is a plugin, mod, script or unlock-all | Server browser |
| `migrating` | Client | `1` on host-migration reconnect | Handshake skips identity checks for migration |

### Server browser (`joinserver`)

1. Matchmaking metadata is checked first: host `modded` is refused in matchmaking playlists.
2. `NetDirect_ModGate` (outside matchmaking) compares the browser row's `rplug` with `RequiemPlugins_InventoryHash_NotRetail()`. Mismatch: `This lobby runs Requiem plugins. Install the same DLL files in storage\t6\plugins to join.` Nothing is downloaded.
3. The existing mod gate runs (compares `mod`/`modhash`, downloads only allowed file types with size and SHA-256 validation).
4. Heartbeat publishes `modded\1`, `mod`, `modhash` and, when allowed, `rplug`.

### Direct connect (`connect <ip>[:port]`)

1. The client asks `getinfo`; the server replies with `rplug`/`rmod`/`rmodhash` when applicable.
2. `NetDirect_Connect_f` calls `RequiemIdentity_CheckHostInfo_NotRetail(info)` before connecting and shows the error if something is missing.
3. `CL_CheckForResend` (and the split-screen guest) adds `rplug`/`rmod`/`rmodhash` to the `connect` packet.
4. `SV_DirectConnect` validates protocol and session, then `RequiemIdentity_CheckConnect_NotRetail`:
   - `migrating != 0` → accepted (host-migration reconnect);
   - host allowed with `rplug` → client `rplug` must match;
   - host has a client mod → `rmod` and `rmodhash` must match.
   Failure replies `error\n<reason>` before a slot/challenge is reserved.

## 6. Security model

| Threat | Mitigation | Known limit |
| --- | --- | --- |
| A third-party plugin running in my client when I join a remote server | Plugins are only loaded in `G_InitGame` of a local listen server; the client join path has no load call | A plugin is native local code; installing a DLL means trusting it |
| A plugin giving an advantage in matchmaking | `HostAllowed` blocks matchmaking and dedicated; `EndSession` clears state; matchmaking hosts do not advertise plugins or `[MODDED]` | — |
| Joining a plugin/mod server without the files | `rplug`/`rmod`/`rmodhash` in getinfo, heartbeat and connect; `SV_DirectConnect` check; browser gate | The client hash is self-declared; strong anti-cheat would need attestation |
| Automatic plugin download | Plugins never use FastDL; the mod gate accepts only `.ff .ipak .iwd .sabl .sabs` | Mod assets are still untrusted content |
| Wrong architecture / invalid ABI | PE machine check before `LoadLibrary`; `requiem_sdk_version != 1`, missing exports, null `on_initialize`, unsupported game are rejected | — |
| Table overflows | Fixed limits (see above); bounded string copies | — |
| State leaking from a local match into matchmaking | `G_ShutdownGame` → `EndSession` calls `on_shutdown` and clears every table; forbidden sessions also clear leftovers | The DLL stays mapped (no `FreeLibrary`) without active callbacks |
| Breaking host migration | Identity check is skipped when `migrating != 0` | The migrated client was already admitted by the original host |

### What plugins can and cannot do

- ✔️ Log to the game console/log.
- ✔️ Register GSC server functions/methods (v1: no arguments/return).
- ✔️ Register client commands.
- ✔️ Schedule callbacks on the main or game thread.
- ✔️ React to game lifecycle/player callbacks.
- ❌ Load in matchmaking, dedicated servers or remote client sessions.
- ❌ Be downloaded automatically for joining players.

## 7. Compatibility matrix

| Client \ Server | Clean | Mod | Local plugin host | Matchmaking | Dedicated with mod | Dedicated with plugin |
| --- | --- | --- | --- | --- | --- | --- |
| Requiem x64, no mod/plugin | Join | Refused (mod) | Refused (plugin) | Normal | Refused (mod) | Normal (plugin ignored) |
| Requiem x64, same mod | Join | Join | Refused if plugin missing | Normal (mod not loaded) | Join | Normal |
| Requiem x64, same plugin | Join (plugin not loaded) | Join if mod matches | Join | Normal | Refused if mod differs | Normal (plugin not loaded) |
| Older build / other platform | Join | Refused | Refused | Normal | Refused | Normal |

## 8. Testing a plugin

1. Build `sdk/examples/requiem_example` (x64).
2. Copy `requiem_example.dll` to `%LOCALAPPDATA%\Requiem\t6\storage\t6\plugins\`.
3. Start the game and open a local match (for example, in the console: `map mp_raid`).
4. Look for the `[plugins]` lines in the console or in `launcher\runtime\mp\blackops2_client.log`:

```
[plugins] loading from ...\plugins (1 DLL(s) found)
[plugins] requiem_example.dll: Requiem SDK Example (Requiem SDK v1)
[plugins] Requiem SDK Example startup
[plugins] 1 plugin(s) active
[plugins] Dvar System Ready
[plugins] Game Dvars Ready
[plugins] Scripts Loading
[plugins] Scripts Executing
[plugins] Game Initialized
[plugins] Main Frame Test!
[plugins] Main Thread Once Test
[plugins] Main Thread Delayed Test
```

5. With an x86 DLL in the folder, the same log shows `[plugins] x86 plugin host: N plugin(s) active in rqm_plugin_host_x86.exe` followed by the plugin's lines; the helper is started only when an x86 DLL is present.
6. Start matchmaking with DLLs installed: the log shows `[plugins] disabled for this session (matchmaking or dedicated server)`.

### Verified behaviour (build 46, 2026-12-28)

On a Windows 11 x64 machine, a local match started from the client (`map mp_raid`) loaded both example DLLs from `storage\t6\plugins`:

```
[plugins] loading from ...\runtime\mp\plugins (3 DLL(s) found)
[plugins] otherclients_example.dll: Other Clients SDK v1 Compat Example (other client SDK v1 compatibility)
[plugins] Plugin Startup Called
[plugins] requiem_example.dll: Requiem SDK Example (Requiem SDK v1)
[plugins] Requiem SDK Example startup
[plugins] GSC function 'testPluginFunction' already registered; ignored
[plugins] GSC method 'testPluginMethod' already registered; ignored
[plugins] client command 'testClientCommand' already registered; ignored
[plugins] rm_plugin.dll: not an x64 DLL (machine 0x14c); skipped
[plugins] 2 plugin(s) active
[plugins] Dvar System Ready
[plugins] Game Dvars Ready
[plugins] Scripts Loading
[plugins] Scripts Executing
[plugins] Game Initialized!
[plugins] Game Initialized
[plugins] Main Frame Test!
[plugins] Main Thread Once Test
[plugins] Main Thread Delayed Test
```

The duplicate GSC/client-command warnings appear because both examples register the same names; the second registration is ignored by design.

### Verified behaviour (build 51, 2026-12-29)

On a Windows 11 x64 machine with the 64-bit client (`blackops2_client.exe`, launcher 2.0.42):

- **x64 plugin** (`requiem_example.dll`): host loads it in-process (`1 plugin(s) active`), all callbacks, scheduler (`main` and `game` threads) and the GSC function `testPluginFunction` from the test script fire.
- **x86 plugins** (`requiem_example_x86.dll`, `otherclients_example_x86.dll`): the client starts `rqm_plugin_host_x86.exe` (`x86 plugin host: 2 plugin(s) active in rqm_plugin_host_x86.exe`), the helper loads both DLLs and their logs, GSC function, client command and scheduler callbacks run through the bridge; the helper exits when the session ends and no helper process is left behind.
- **Mixed folder** (x64 + two x86 DLLs): `3 plugin(s) active`, both ABIs in the same match.
- **Guest session:** a second x64 client with the same DLLs joins a private listen host (`connect 127.0.0.1`): `guest session: ... active with the host's plugin set`, the plugin's startup/GSC/scheduler lines appear on the guest, and `guest session ended` appears when the host leaves. Guests with a missing, extra or renamed DLL are refused with `This server needs Requiem plugins...` and keep no plugin loaded; a host without plugins does not start the guest's plugins.
- **Same set, direct path:** the `rplug` in `getinfo`/heartbeat is the same fingerprint for the host and the guest.

Not covered by this run: the dedicated-build skip; the browser refusal paths (`joinserver` with a mismatched plugin set) are covered by the game-side gate implemented in `NetDirect_ModGate`/`NetDirect_PartyConnect` (the lobby join itself was tested without plugins).

## 9. Files touched in the client for the plugin host

- `Engine/src/requiem_plugins_notretail.cpp`
- `Engine/Include/requiem_plugins_notretail.h`
- `Engine/src/requiem_plugins_x86_notretail.cpp` (x64 side of the x86 bridge)
- `Engine/src/requiem_plugins_x86_helper.cpp` (main of `rqm_plugin_host_x86.exe`)
- `Engine/Include/requiem_plugins_x86_protocol.h`, `Engine/Include/requiem_plugins_x86_shim.h`
- `Engine/src/script/scr_custom_scripts.cpp` (GSC resolver hooks)
- `Game/Client/Modules/cl_main.cpp`, `Game/Client/Executable/modules/cl_splitscreen_pc/cl_splitscreen_guest.cpp` (connect keys)
- `Game/Client/Executable/modules/net_direct_pc/net_direct_client.cpp` (heartbeat key, join gate, lobby plugin note, `PartyConnect` guest start)
- `Game/Server/Modules/sv_main.cpp`, `sv_client_mp.cpp`, `g_main_mp.cpp` (getinfo, validate, callbacks, client command)
- `Game/Client/Executable/modules/com_frame_pc/com_frame_client.cpp` (main-thread scheduler + guest session frame)
- `Game/Client/Modules/cg_main_mp.cpp` (guest session hooks)
- `Game/Client/Executable/client_console.cpp` (`CL_Console_Emit`: log sink used for `[plugins]` lines printed off the main thread)
- `Game/Client/Executable/modules/lui_cod_pc/lui_cod_systems_mp.cpp` (per-session spawn/end hooks)
- `Engine/src/platform/win_main.cpp` (process exit shutdown)
- `requiem-launcher/packaging/package_release.py` + launcher runtime (creates `storage\t6\plugins` and the runtime junctions)

## 10. Limitations and next steps

- A plugin is trusted native code: no sandbox, no signature requirement.
- The plugin fingerprint sent by a client is self-declared; it prevents accidental mismatches and gates the server browser, but it is not anti-cheat attestation.
- The mod fast hash covers names and sizes (up to 128 files), not file content. Mods with up to 16 client files still use full SHA-256 validation in the browser download.
- GSC callbacks in v1 take no GSC arguments and return no value; richer GSC bindings are the natural next step for the SDK.
- DLLs are never unloaded while the process lives (`FreeLibrary` is not called after startup).
- An x86 plugin runs in the helper process: its callback runs while the client waits for the reply (synchronous RPC with a 30 s timeout per exchange); a plugin that blocks for longer drops the whole x86 set for that session instead of freezing the game.
- The guest session is a private-match feature: matchmaking sessions never load plugins and a host without plugins never announces `rplug`.
