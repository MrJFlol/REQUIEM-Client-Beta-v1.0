# Plugin host reference source

This folder contains the plugin host that runs inside the Requiem client (x64 Windows) and its x86 helper:

| File | Purpose |
| --- | --- |
| `requiem_plugins_notretail.h` | Public host entry points used by the client (`RequiemPlugins_*`, `RequiemIdentity_*`) |
| `requiem_plugins_notretail.cpp` | Host implementation: DLL scanner/loader, v1 interface objects, callback/scheduler/GSC/client-command tables, plugin/mod identity (`rplug`/`rmod`/`rmodhash`), handshake validation, guest session |
| `requiem_plugins_x86_notretail.cpp` | x64 side of the x86 bridge: starts `rqm_plugin_host_x86.exe` when the plugins folder has x86 DLLs, owns the two local pipes (overlapped, bounded timeouts), turns registered names into x64 stubs and forwards ticks, events and invokes |
| `requiem_plugins_x86_helper.cpp` | `main` of `rqm_plugin_host_x86.exe`: opens the pipes, loads the x86 DLLs through the same host compiled with `RP_X86_HELPER` and answers requests |
| `requiem_plugins_x86_protocol.h` | Wire format between the client and the helper (frame size, outbox record kinds, events, requests) |
| `requiem_plugins_x86_shim.h` | Small glue the 32-bit build needs around the recovered engine prelude |

It is published as **reference source** for modders: you can read exactly what the host does with a plugin and what each interface call maps to. It is not a standalone library — it depends on the client's engine headers (`full_prelude.h`, `Com_Printf`, `Sys_DefaultInstallPath`, `SV_IsUNCMPMatchmakingUI`, ...) and is compiled into the client as part of the x64 build (`REQUIEM_PLUGINS_ENABLED` is set for `_WIN32 && T6_X64`). The helper is the same `requiem_plugins_notretail.cpp` compiled as 32-bit with `RP_X86_HELPER`.

For the API itself use the headers in [`sdk/`](../../sdk) and the guide in [`docs/PLUGINS.md`](../../docs/PLUGINS.md).

## What the host does, in order

1. **`RequiemPlugins_HostAllowed_NotRetail()`** — allowed only when the process is not a dedicated server and not in an UNC matchmaking session.
2. **`RequiemPlugins_EnsureLoaded_NotRetail()`** — called from `G_InitGame`:
   - lists top-level `*.dll` in `<exe dir>\plugins` (max 32 scanned, 16 loaded per host, sorted by name);
   - reads the PE COFF machine field of each file (`0x8664` x64, `0x14c` x86) without loading it;
   - loads the x64 DLLs in-process: requires `on_initialize()`, accepts `requiem_sdk_version() == 1` as a native plugin and the absence of that export as a v1 compat plugin from other clients; calls `plugin_name()`, `is_game_supported(t6)`, `on_startup(interface, t6)`; after startup fires `on_dvar_init` / `on_after_dvar_init`;
   - when at least one x86 DLL is present, starts `rqm_plugin_host_x86.exe` (same folder as the client) and sends it the plugins folder: the helper loads the x86 DLLs with the same checks and returns its log lines and registered names, which the client turns into x64 stubs (`RequiemPlugins_BridgeAdd*`) and logs (`[plugins] x86 plugin host: N plugin(s) active in rqm_plugin_host_x86.exe`). An x64-only folder never starts the helper.
3. **Dispatch** — scheduler callbacks run from the client frame (`FrameMain`) and game frame (`FrameGame`); GSC resolution calls `GetGscFunction`/`GetGscMethod`; `SV_ExecuteClientCommand` calls `ClientCommand`; game events call the `On*` wrappers. For x86 plugins every tick/event and every GSC/client-command call is forwarded to the helper and its reply outbox is applied; log lines printed off the main thread go straight to the client's log sink (`CL_Console_Emit`), because the console tee only sees main-thread prints.
4. **`RequiemPlugins_EndSession_NotRetail()`** — called from `G_ShutdownGame`: calls `on_shutdown()` on started plugins, clears every table and stops the x86 helper. Loaded DLLs stay mapped for the process; a later local match calls `on_startup` again.
5. **Guest session** — when a client joins a private listen host with the same `rplug` (direct `connect` via `CheckHostInfo`, or the browser lobby via `NetDirect_ModGate` → `NetDirect_PartyConnect`), `RequiemPlugins_GuestFrame_NotRetail` starts the same plugin set for the match and stops it when the match ends. Matchmaking hosts and hosts without plugins never start it.
6. **Identity** — `InventoryHash` produces the `rplug` fingerprint (SHA-256 over lowercase `name size sha256\n` lines of the installed plugin set). `AddConnectKeys`, `AddServerInfoKeys`, `CheckConnect` and `CheckHostInfo` implement the join handshake described in [`docs/PLUGINS.md`](../../docs/PLUGINS.md).

## Interface objects

The host exposes five interface pointers through `iinterface`:

| Accessor | Interface | Operations |
| --- | --- | --- |
| `logging()` | `logging` | `info`, `warn`, `error` → `[plugins] ...` |
| `gsc()` | `gsc` | `register_function`, `register_method` (server GSC) |
| `client_command()` | `client_command` | `register_client_command` |
| `scheduler()` | `scheduler` | `once`, `delay`, `every`, `on_frame` on `main` or `game` thread |
| `callbacks()` | `callbacks` | nine event registrations (`on_dvar_init` … `on_scripts_execute`) |

The virtual function order is the shared v1 ABI; do not reorder it. The native SDK header appends `plugin_author()` after the v1 prefix.

## Limits

16 plugins per host process (x64 client and x86 helper each), 32 DLL files scanned, 256 GSC functions, 256 GSC methods, 128 client commands, 128 scheduler entries, 32 callbacks per event, 63-character names. The pipe between the client and the helper uses 1 MB frames; connect waits at most 8 s and each exchange at most 30 s.
