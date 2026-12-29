#pragma once

// NOT RETAIL: Requiem SDK plugin host (Windows).
//
// Plugins are DLLs in <install>\plugins. The host loads them at G_InitGame
// only when this process owns a local listen server that is neither dedicated
// nor a matchmaking session; a matchmaking, dedicated or remote session never
// starts plugins, and G_ShutdownGame stops them and clears their dispatch
// tables. Plugins written for other clients' v1 SDK are supported through the
// same ABI (without the requiem_sdk_version export).
//
// Architecture: the x64 client loads x64 DLLs in-process and delegates x86 DLLs
// to the x86 plugin host helper (rqm_plugin_host_x86.exe, same folder as the
// client), which loads them out-of-process and forwards logging, GSC, client
// command, scheduler and callback traffic over a local pipe. A 32-bit build of
// the client loads its own 32-bit DLLs directly.
//
// Guest sessions: when a client joins a private (non-matchmaking) listen host
// that advertises the same plugin fingerprint as the DLLs installed locally,
// the client starts the same plugin set for the match, as a solo host does,
// and stops it when the match ends. Matchmaking sessions never load plugins.
//
// The identity helpers feed the join handshake: the client sends the SHA-256
// fingerprint of its installed plugins and the name/fast signature of its mod,
// and the server refuses a client that lacks the same plugin/mod files. No DLL
// is ever downloaded.
//
// Call sites check REQUIEM_PLUGINS_ENABLED so Switch builds do not reference
// any of these symbols.

#if defined(_WIN32) && !defined(T6_NX) && (!defined(BO2_NOT_RETAIL) || BO2_NOT_RETAIL)
#define REQUIEM_PLUGINS_ENABLED 1
#else
#define REQUIEM_PLUGINS_ENABLED 0
#endif

#if REQUIEM_PLUGINS_ENABLED
extern "C" {
void RequiemPlugins_EnsureLoaded_NotRetail(void);
void RequiemPlugins_EndSession_NotRetail(void);
void RequiemPlugins_Shutdown_NotRetail(void);
int RequiemPlugins_AnyAvailable_NotRetail(void);
int RequiemPlugins_HostAllowed_NotRetail(void);
int RequiemPlugins_InventoryHash_NotRetail(char *hash, int hashSize);

void RequiemIdentity_AddConnectKeys_NotRetail(char *info, int infoSize);
const char *RequiemIdentity_CheckConnect_NotRetail(const char *info);
const char *RequiemIdentity_CheckHostInfo_NotRetail(const char *info);
void RequiemIdentity_AddServerInfoKeys_NotRetail(char *info, int infoSize);

void RequiemPlugins_FrameMain_NotRetail(void);
void RequiemPlugins_FrameGame_NotRetail(void);
void RequiemPlugins_OnGameInit_NotRetail(int levelTime, int restart);
void RequiemPlugins_OnGameShutdown_NotRetail(int freeScripts);
void RequiemPlugins_OnScriptsLoad_NotRetail(void);
void RequiemPlugins_OnScriptsExecute_NotRetail(void);
void RequiemPlugins_OnPlayerPreConnect_NotRetail(unsigned int clientNum);
void RequiemPlugins_OnPlayerConnect_NotRetail(unsigned int clientNum);
void RequiemPlugins_OnPlayerDisconnect_NotRetail(unsigned int clientNum);

int RequiemPlugins_GetGscFunction_NotRetail(char **pName, int *type, int *minArgs, int *maxArgs, void **fnOut);
int RequiemPlugins_GetGscMethod_NotRetail(char **pName, int *type, int *minArgs, int *maxArgs, void **fnOut);
int RequiemPlugins_ClientCommand_NotRetail(const char *name, int clientNum);

// Prints one already formatted "[plugins] ..." line to the game console and, when the
// caller is not the main thread (the client console tee only sees main-thread
// Com_Printf), straight to the client's stdout/log sink.
void RequiemPlugins_EmitLine_NotRetail(int level, const char *line);

// Guest session (client joining a private listen host with the same plugin set).
void RequiemPlugins_GuestNoteHost_NotRetail(int hostHasSamePlugins);
// Lobby (party) joins: NetDirect_ModGate compared the listed lobby's rplug with ours;
// NetDirect_PartyConnect consumes it when the host starts the match.
void RequiemPlugins_NoteLobbyHostPlug_NotRetail(int sameAsLocal);
int RequiemPlugins_TakeLobbyHostPlug_NotRetail(void);
void RequiemPlugins_GuestFrame_NotRetail(int state);
int RequiemPlugins_GuestActive_NotRetail(void);
void RequiemPlugins_OnGuestScriptsLoad_NotRetail(void);
void RequiemPlugins_OnGuestScriptsExecute_NotRetail(void);

// Registration entry points used by the x86 plugin host bridge (x64 host).
int RequiemPlugins_BridgeAddGscFunction_NotRetail(const char *name, void *fn);
int RequiemPlugins_BridgeAddGscMethod_NotRetail(const char *name, void *fn);
int RequiemPlugins_BridgeAddClientCommand_NotRetail(const char *name, void *fn);

// x86 plugins in the x64 client: out-of-process host helper (requiem_plugins_x86_notretail.cpp).
int RequiemPluginsX86_StartSession_NotRetail(const char *pluginDir);
void RequiemPluginsX86_EndSession_NotRetail(void);
void RequiemPluginsX86_FrameMain_NotRetail(void);
void RequiemPluginsX86_FrameGame_NotRetail(void);
void RequiemPluginsX86_Event_NotRetail(int event, int a, int b);
}
#endif
