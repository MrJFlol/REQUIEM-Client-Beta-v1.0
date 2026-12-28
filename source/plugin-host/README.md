# Plugin host reference source

This folder contains the plugin host that runs inside the Requiem client (x64 Windows):

| File | Purpose |
| --- | --- |
| `requiem_plugins_notretail.h` | Public host entry points used by the client (`RequiemPlugins_*`, `RequiemIdentity_*`) |
| `requiem_plugins_notretail.cpp` | Host implementation: DLL scanner/loader, v1 interface objects, callback/scheduler/GSC/client-command tables, plugin/mod identity (`rplug`/`rmod`/`rmodhash`) and handshake validation |

It is published as **reference source** for modders: you can read exactly what the host does with a plugin and what each interface call maps to. It is not a standalone library — it depends on the client's engine headers (`full_prelude.h`, `Com_Printf`, `Sys_DefaultInstallPath`, `SV_IsUNCMPMatchmakingUI`, ...) and is compiled into the client as part of the x64 build (`REQUIEM_PLUGINS_ENABLED` is set for `_WIN32 && T6_X64`).

For the API itself use the headers in [`sdk/`](../../sdk) and the guide in [`docs/PLUGINS.md`](../../docs/PLUGINS.md).

## What the host does, in order

1. **`RequiemPlugins_HostAllowed_NotRetail()`** — allowed only when the process is not a dedicated server and not in an UNC matchmaking session.
2. **`RequiemPlugins_EnsureLoaded_NotRetail()`** — called from `G_InitGame`:
   - lists top-level `*.dll` in `<exe dir>\plugins` (max 32 scanned, 16 loaded, sorted by name);
   - skips non-x64 PE files by reading the COFF machine field (`0x8664` is x64);
   - loads the DLL, requires `on_initialize()`, accepts `requiem_sdk_version() == 1` as a native plugin and the absence of that export as a v1 compat plugin from other clients;
   - calls `plugin_name()`, `is_game_supported(t6)`, `on_startup(interface, t6)`;
   - after startup fires `on_dvar_init` / `on_after_dvar_init`.
3. **Dispatch** — scheduler callbacks run from the client frame (`FrameMain`) and game frame (`FrameGame`); GSC resolution calls `GetGscFunction`/`GetGscMethod`; `SV_ExecuteClientCommand` calls `ClientCommand`; game events call the `On*` wrappers.
4. **`RequiemPlugins_EndSession_NotRetail()`** — called from `G_ShutdownGame`: calls `on_shutdown()` on started plugins and clears every table. Loaded DLLs stay mapped for the process; a later local match calls `on_startup` again.
5. **Identity** — `InventoryHash` produces the `rplug` fingerprint (SHA-256 over lowercase `name size sha256\n` lines of the loaded plugin set). `AddConnectKeys`, `AddServerInfoKeys`, `CheckConnect` and `CheckHostInfo` implement the join handshake described in [`docs/PLUGINS.md`](../../docs/PLUGINS.md).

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

16 plugins, 32 DLL files scanned, 256 GSC functions, 256 GSC methods, 128 client commands, 128 scheduler entries, 32 callbacks per event, 63-character names.
