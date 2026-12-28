#pragma once

// NOT RETAIL: Requiem SDK plugin host (x64 Windows only).
//
// Plugins are x64 DLLs in <install>\plugins. The host loads them at G_InitGame
// only when this process owns a local listen server that is neither dedicated
// nor a matchmaking session; a matchmaking, dedicated or remote session never
// starts plugins, and G_ShutdownGame stops them and clears their dispatch
// tables. Plugins written for other clients' v1 SDK are supported through the
// same ABI (without the requiem_sdk_version export).
//
// The identity helpers feed the join handshake: the client sends the SHA-256
// fingerprint of its installed plugins and the name/fast signature of its mod,
// and the server refuses a client that lacks the same plugin/mod files. No DLL
// is ever downloaded.
//
// Call sites check REQUIEM_PLUGINS_ENABLED so x86 and Switch builds do not
// reference any of these symbols.

#if defined(_WIN32) && defined(T6_X64) && (!defined(BO2_NOT_RETAIL) || BO2_NOT_RETAIL)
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
}
#endif
