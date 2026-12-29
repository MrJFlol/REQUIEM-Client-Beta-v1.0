# Requiem SDK

The **Requiem SDK** is the native plugin API of the Requiem client (Windows x64). A plugin is a DLL — **x64 or x86** — that the host loads at the start of a local listen server (or of a private-match guest session with the same DLLs) and that can log, schedule work, register GSC functions/methods and client commands, and subscribe to game callbacks.

Plugins written for the v1 SDK API of **other clients** are supported through the same host: the same plugin source compiles unchanged with [`sdk/otherclients-sdk/otherclients_sdk.hpp`](otherclients-sdk/otherclients_sdk.hpp) and is loaded through a compatible v1 ABI.

> Full system guide (lifecycle, hooks, join identity, security): [`docs/PLUGINS.md`](../docs/PLUGINS.md).

## Repository layout

| Path | Purpose |
| --- | --- |
| `sdk/requiem-sdk/include/requiem_sdk.hpp` | Main SDK — `requiem::sdk` |
| `sdk/otherclients-sdk/otherclients_sdk.hpp` | Other clients v1 SDK compatibility header — `otherclients::sdk` |
| `sdk/examples/requiem_example/` | Native example (all interfaces) + `build.bat` |
| `sdk/examples/otherclients_compat_example/` | Example written in the v1 SDK style of other clients + `build.bat` |
| `docs/PLUGINS.md` | Plugin system guide |
| `source/plugin-host/` | Plugin host implementation used by the client (x64 host + x86 bridge/helper) |

## Install location

Put x64 and/or x86 DLLs in:

```
%LOCALAPPDATA%\Requiem\t6\storage\t6\plugins\
```

The launcher links `runtime\mp\plugins` and `runtime\zm\plugins` to that folder. The host reads the top-level `*.dll` files of the folder next to the running client executable (`<exe dir>\plugins`), in alphabetical order, up to 16 DLLs per architecture. Directories and symlinks/reparse points are ignored. Files that are neither x64 (`0x8664`) nor x86 (`0x14c`) DLLs are skipped with a clear log line.

- **x64 DLLs** load inside the client process.
- **x86 DLLs** load in the bundled 32-bit helper `rqm_plugin_host_x86.exe` (next to the client), started only when the folder has at least one x86 DLL. Same API, same headers, out of process: logging, GSC functions/methods, client commands, scheduler and callbacks all work through a local pipe. Without the helper, x86 DLLs are skipped (`x86 plugin host helper (rqm_plugin_host_x86.exe) not found; x86 DLLs are skipped`) and x64 DLLs keep working.

## Plugin contract

### Native Requiem plugin (preferred)

```cpp
#include <requiem_sdk.hpp>

REQUIEM_API std::uint32_t requiem_sdk_version() { return REQUIEM_SDK_VERSION; }  // must be 1
REQUIEM_API requiem::sdk::plugin* on_initialize() { /* return your plugin */ }
```

### Other clients v1 SDK compatibility plugin

```cpp
#include <otherclients_sdk.hpp>

OTHERCLIENTS_API otherclients::sdk::plugin* on_initialize() { /* return your plugin */ }
```

The host decides by export:

- **`requiem_sdk_version` present** → native Requiem plugin. The value must be `1`; anything else is skipped.
- **no `requiem_sdk_version` export** → treated as a v1 compatibility plugin from other clients. Only `on_initialize` is required.

For both kinds the host calls:

1. `plugin_name()` — shown in the log.
2. `is_game_supported(requiem::sdk::game::t6)` — return `false` and the DLL is skipped (for example plugins made only for `iw5`/`t4`/`t5`).
3. `on_startup(iinterface*, game::t6)` — give the plugin its API pointer and call registrations here.
4. `on_shutdown()` — called when the local session ends and when the process exits.

Native plugins may also override `plugin_author()`.

After `on_startup`, the host fires `on_dvar_init` and `on_after_dvar_init` for the callbacks the plugin registered.

## Interfaces (v1)

| Interface | Methods | Notes |
| --- | --- | --- |
| `logging` | `info(msg)`, `warn(msg)`, `error(msg)` | Printed to the game console/log as `[plugins] ...` |
| `gsc` | `register_function(name, void())`, `register_method(name, void(entref))` | Registers server-side GSC builtins/methods. v1 callbacks take no GSC arguments and return no value. `entref` is `{ entnum, classnum }` (two `uint16`). |
| `client_command` | `register_client_command(name, void(int client_num))` | Handled in `SV_ExecuteClientCommand` before the retail fallback |
| `scheduler` | `once(cb, thread)`, `delay(cb, ms, thread)`, `every(cb, ms, thread)`, `on_frame(cb, thread)` | Threads: `scheduler::thread::main` (client frame) and `scheduler::thread::game` (`G_RunFrame`). `every` reschedules while the callback returns `scheduler::reschedule`. |
| `callbacks` | `on_dvar_init`, `on_after_dvar_init`, `on_game_init(int levelTime, int restart)`, `on_game_shutdown(int freeScripts)`, `on_player_pre_connect(uint)`, `on_player_connect(uint)`, `on_player_disconnect(uint)`, `on_scripts_load`, `on_scripts_execute` | All callbacks are `__cdecl`. |

The interface layout is exactly the v1 prefix shared with the v1 SDK of other clients; `plugin_author()` is appended **after** it in the native Requiem header.

## Limits

| Item | Limit |
| --- | --- |
| Plugins per process | 16 (DLLs loaded), top-level files scanned: 32 |
| GSC functions / methods | 256 each |
| Client commands | 128 |
| Scheduler entries | 128 |
| Callbacks per event | 32 |
| Names | 63 characters (truncated safely) |

## When plugins run

Plugins run on a **local listen server owned by your own client** (`G_InitGame`) **and in guest sessions** on a private listen host that runs the same DLLs:

- ❌ **Not in matchmaking** — `SV_IsUNCMPMatchmakingUI()` blocks loading; the log shows `[plugins] disabled for this session (matchmaking or dedicated server)`.
- ❌ **Not on a dedicated server** — `Com_IsDedicatedBuild_desc()` blocks loading.
- ❌ **Not when joining a remote/dedicated server or a host with a different plugin set** — there is no plugin load path for those joins.
- ✔️ **Guest session** — joining a private (non-matchmaking) listen host that advertises the same plugin fingerprint (`rplug`) starts the same plugin set for that match (`guest session: ... active with the host's plugin set`) and ends it when the match ends (`guest session ended`).
- ✔️ **End of a local match** — `G_ShutdownGame` fires `on_game_shutdown`, then `on_shutdown` runs and every dispatch table is cleared. The DLL stays loaded for the process lifetime; the next local match calls `on_startup` again with fresh tables.
- ✔️ **Process exit** — `on_shutdown` is called for started plugins before exit. DLLs are never unloaded while the process is alive.

## Servers with plugins and joining players

Any local server that has plugins in `plugins` is a modified server outside matchmaking:

- The server marks itself `[MODDED]` in the server browser (`modded\1` plus the legacy hostname suffix) and does not award progress.
- The host advertises `rplug` — a 32-hex SHA-256 fingerprint of the installed plugin DLLs (lowercase `name size sha256\n` lines, alphabetical, first 16) — in the server browser heartbeat and `getinfo`.
- Clients send their own `rplug` (plus `rmod`/`rmodhash` for client mods) in the `connect` packet.
- `SV_DirectConnect` rejects a client whose plugin/mod set differs, with a clear message (`This server uses Requiem plugins. Install the same DLL files in storage\t6\plugins and try again.`).
- A client with the **same** plugin DLLs that joins a private listen host runs the same plugin set as a **guest session** for that match (direct `connect` or `joinserver` through the browser). The fingerprint covers names, sizes and SHA-256 of the DLLs, so a renamed, missing or extra DLL is refused.
- **No plugin DLL is ever downloaded automatically.** The server browser mod gate only downloads `.ff .ipak .iwd .sabl .sabs` with size and SHA-256 validation.
- Servers without mods or plugins do not send or require these keys; other clients and platforms keep joining them normally.

## Build the examples

Requirements: Windows x64 and **clang-cl** (LLVM) or **MSVC `cl.exe`** in a developer prompt.

From the repository root:

```bat
clang-cl /LD /O2 /std:c++17 /I sdk\requiem-sdk\include ^
    sdk\examples\requiem_example\dllmain.cpp /Fe:requiem_example.dll

clang-cl /LD /O2 /std:c++17 /I sdk\otherclients-sdk ^
    sdk\examples\otherclients_compat_example\dllmain.cpp /Fe:otherclients_example.dll
```

Or simply run `sdk\examples\requiem_example\build.bat` and `sdk\examples\otherclients_compat_example\build.bat`.

For an **x86 plugin** (loaded by the bundled `rqm_plugin_host_x86.exe` helper), compile the same source with a 32-bit toolchain, for example:

```bat
clang-cl --target=i686-pc-windows-msvc /LD /O2 /std:c++17 /I sdk\requiem-sdk\include ^
    sdk\examples\requiem_example\dllmain.cpp /Fe:requiem_example_x86.dll
```

Copy the DLLs to `%LOCALAPPDATA%\Requiem\t6\storage\t6\plugins\`, start a local match, and check the console/log:

```
[plugins] loading from ...\plugins (2 DLL(s) found)
[plugins] otherclients_example.dll: Other Clients SDK v1 Compat Example (other client SDK v1 compatibility)
[plugins] Plugin Startup Called
[plugins] requiem_example.dll: Requiem SDK Example (Requiem SDK v1)
[plugins] Requiem SDK Example startup
...
[plugins] Game Initialized
[plugins] 2 plugin(s) active
```

## Notes and good practices

- Write to the API only from the callbacks/scheduler threads the host gives you (`main` or `game`); the host serializes access to its tables with a critical section.
- Keep `on_startup`/`on_shutdown` fast; schedule heavy work through the scheduler.
- Return `scheduler::reschedule` from `every` callbacks to keep repeating; return `remove` to stop.
- Plugins are native code with the same privileges as the game. Only install DLLs from sources you trust.
- x86 plugins run in the helper process (`rqm_plugin_host_x86.exe`): every callback/interface call is a synchronous pipe round trip (bounded timeouts) and the plugin cannot touch the client's memory directly. Both architectures can be installed together; each host process loads up to 16 DLLs.
