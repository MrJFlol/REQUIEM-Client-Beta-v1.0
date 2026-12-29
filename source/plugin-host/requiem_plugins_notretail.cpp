// ============================================================================
// NOT RETAIL: Requiem SDK plugin host (x64 Windows).
//
// Loads every *.dll in <install>\plugins at G_InitGame, only for a local listen
// server that is neither dedicated nor matchmaking, and exposes the Requiem SDK
// v1 interfaces. A DLL is a native Requiem plugin when it exports
// requiem_sdk_version (== 1) plus on_initialize; otherwise it is treated as a
// v1 compatibility plugin from other clients (on_initialize only), whose layout is
// identical to the Requiem SDK v1 prefix. G_ShutdownGame calls on_shutdown and
// clears all dispatch tables, so a later matchmaking/dedicated session cannot
// use a plugin started in an earlier local match.
//
// The same file computes the installed-plugin SHA-256 fingerprint and the mod
// fast signature used by getinfo, the index heartbeat and the connect packet.
//
// Everything the host needs is plain Win32 + engine print helpers, so it does
// not depend on the server or client modules. Main-thread scheduler callbacks
// run from Com_Frame; game-thread ones from G_RunFrame; GSC builtins are
// resolved by the GSC resolver hooks (RequiemPlugins_GetGscFunction_NotRetail /
// RequiemPlugins_GetGscMethod_NotRetail);
// client commands are offered before the retail ClientCommand fallback.
// ============================================================================

#include "requiem_plugins_notretail.h"

#if REQUIEM_PLUGINS_ENABLED

#include "requiem_plugins_x86_protocol.h"
#if defined(RP_X86_HELPER)
#include "requiem_plugins_x86_shim.h"
#endif
// x64 client: x86 DLLs run in the x86 plugin host helper.
#if !defined(RP_X86_HELPER) && defined(T6_X64)
#define RP_X86_BRIDGE 1
#else
#define RP_X86_BRIDGE 0
#endif

// Mirror of the Requiem SDK v1 ABI (sdk/requiem-sdk/include/requiem_sdk.hpp).
// It is written with plain C++ types on purpose: this translation unit is built
// with the recovered full_prelude, whose C runtime declarations must not be
// mixed with the compiler's <cstdint>/<string>/<memory> headers. The virtual
// function order below must stay identical to the SDK headers (the v1 ABI
// compatibility depends on it).
namespace rsdk
{
    enum class game
    {
        iw5,
        t4,
        t5,
        t6,
    };

    namespace v1
    {
        namespace types
        {
            struct entref
            {
                unsigned short entnum;
                unsigned short classnum;
            };
        }

        namespace interfaces
        {
            class callbacks
            {
            public:
                using on_dvar_init_callback = void(__cdecl *)();
                using on_after_dvar_init_callback = void(__cdecl *)();
                using on_game_init_callback = void(__cdecl *)(int, int);
                using on_game_shutdown_callback = void(__cdecl *)(int);
                using on_player_pre_connect_callback = void(__cdecl *)(unsigned int);
                using on_player_connect_callback = void(__cdecl *)(unsigned int);
                using on_player_disconnect_callback = void(__cdecl *)(unsigned int);
                using on_scripts_load_callback = void(__cdecl *)();
                using on_scripts_execute_callback = void(__cdecl *)();

                virtual void on_dvar_init(on_dvar_init_callback callback) = 0;
                virtual void on_after_dvar_init(on_after_dvar_init_callback callback) = 0;
                virtual void on_game_init(on_game_init_callback callback) = 0;
                virtual void on_game_shutdown(on_game_shutdown_callback callback) = 0;
                virtual void on_player_pre_connect(on_player_pre_connect_callback callback) = 0;
                virtual void on_player_connect(on_player_connect_callback callback) = 0;
                virtual void on_player_disconnect(on_player_disconnect_callback callback) = 0;
                virtual void on_scripts_load(on_scripts_load_callback callback) = 0;
                virtual void on_scripts_execute(on_scripts_execute_callback callback) = 0;
            };

            class client_command
            {
            public:
                using function_callback = void(__cdecl *)(int client_num);
                virtual void register_client_command_internal(const char *function, function_callback callback) = 0;
            };

            class gsc
            {
            public:
                using method_callback = void(__cdecl *)(types::entref);
                using function_callback = void(__cdecl *)();
                virtual void register_method_internal(const char *method, method_callback callback) = 0;
                virtual void register_function_internal(const char *function, function_callback callback) = 0;
            };

            class logging
            {
            public:
                virtual void info_internal(const char *message) = 0;
                virtual void warn_internal(const char *message) = 0;
                virtual void error_internal(const char *message) = 0;
            };

            class scheduler
            {
            public:
                enum thread : unsigned int
                {
                    main = 0,
                    game = 1,
                };

                enum evaluation : bool
                {
                    reschedule = false,
                    remove = true
                };

                using scheduled_callback = void(__cdecl *)();
                using reschedulable_callback = evaluation(__cdecl *)();

                virtual void delay(scheduled_callback callback, unsigned int milliseconds, thread thread = main) = 0;
                virtual void every(reschedulable_callback callback, unsigned int milliseconds, thread thread = main) = 0;
                virtual void on_frame(scheduled_callback callback, thread thread = main) = 0;
                virtual void once(scheduled_callback callback, thread thread = main) = 0;
            };
        }

        class iinterface
        {
        public:
            virtual ~iinterface() = default;
            virtual interfaces::callbacks *callbacks() = 0;
            virtual interfaces::client_command *client_command() = 0;
            virtual interfaces::gsc *gsc() = 0;
            virtual interfaces::logging *logging() = 0;
            virtual interfaces::scheduler *scheduler() = 0;
        };
    }

    using iinterface = v1::iinterface;
    namespace interfaces = v1::interfaces;
    namespace types = v1::types;
}

namespace rif = rsdk::interfaces;

#define RP_MAX_PLUGINS 16
#define RP_MAX_PLUGIN_FILES 32
#define RP_PLUGIN_FILE_LEN 96
#define RP_PLUGIN_NAME_LEN 128
#define RP_GSC_NAME_LEN 64
#define RP_MAX_GSC_FUNCTIONS 256
#define RP_MAX_GSC_METHODS 256
#define RP_MAX_CLIENT_COMMANDS 128
#define RP_MAX_SCHEDULED 128
#define RP_MAX_CALLBACKS 32
#define RP_INVALID_HANDLE ((HANDLE)(intptr_t)-1)
#define RP_GAME_T6 3
#define RP_PLUGIN_HASH_LEN 33
#define RP_MOD_NAME_LEN 48
#define RP_MOD_HASH_LEN 17
#define RP_MOD_MAX_FILES 128
#define RP_SHA_HEX_LEN 65

bool SV_IsUNCMPMatchmakingUI(void);

// The v1 plugin object layout shared by the Requiem SDK and the compatibility SDK.
// Do not reorder: the virtual table offsets must match both SDKs.
struct RpPluginV1
{
    virtual ~RpPluginV1() = default;
    virtual unsigned int plugin_version() = 0;
    virtual const char *plugin_name() = 0;
    virtual bool is_game_supported(int game) = 0;
    virtual void on_startup(void *interface_ptr, int game) = 0;
    virtual void on_shutdown() = 0;
};

struct RpPlugin
{
    void *module;
    RpPluginV1 *plugin;
    int native; // 1: Requiem SDK (requiem_sdk_version export), 0: other client v1 compat
    int started;
    char file[RP_PLUGIN_FILE_LEN];
    char name[RP_PLUGIN_NAME_LEN];
};

struct RpGscEntry
{
    char name[RP_GSC_NAME_LEN];
    void *fn;
};

struct RpClientCommandEntry
{
    char name[RP_GSC_NAME_LEN];
    rif::client_command::function_callback callback;
};

union RpSchedFn
{
    rif::scheduler::scheduled_callback scheduled;
    rif::scheduler::reschedulable_callback reschedulable;
};

struct RpSchedEntry
{
    int used;
    int kind;   // 0: once/delay, 1: every, 2: on_frame
    int thread; // 0: main, 1: game
    unsigned int due;
    unsigned int interval;
    RpSchedFn fn;
};

using RpDvarInitCb = rif::callbacks::on_dvar_init_callback;
using RpAfterDvarInitCb = rif::callbacks::on_after_dvar_init_callback;
using RpGameInitCb = rif::callbacks::on_game_init_callback;
using RpGameShutdownCb = rif::callbacks::on_game_shutdown_callback;
using RpPlayerPreConnectCb = rif::callbacks::on_player_pre_connect_callback;
using RpPlayerConnectCb = rif::callbacks::on_player_connect_callback;
using RpPlayerDisconnectCb = rif::callbacks::on_player_disconnect_callback;
using RpScriptsLoadCb = rif::callbacks::on_scripts_load_callback;
using RpScriptsExecuteCb = rif::callbacks::on_scripts_execute_callback;

static RpPlugin s_plugins[RP_MAX_PLUGINS];
static int s_pluginCount;
static int s_sessionActive;
// Lobby path (joinserver -> join -> PartyConnect) never calls CheckHostInfo: the mod
// gate notes here that the host runs the same plugin set the local client has.
static int s_lobbyHostPlug;
static int s_noPluginsLogged;
static int s_shutdownDone;

static RpGscEntry s_gscFunctions[RP_MAX_GSC_FUNCTIONS];
static int s_gscFunctionCount;
static RpGscEntry s_gscMethods[RP_MAX_GSC_METHODS];
static int s_gscMethodCount;
static RpClientCommandEntry s_clientCommands[RP_MAX_CLIENT_COMMANDS];
static int s_clientCommandCount;
static RpSchedEntry s_scheduled[RP_MAX_SCHEDULED];
static int s_scheduledCount;

static RpDvarInitCb s_cbDvarInit[RP_MAX_CALLBACKS];
static int s_cbDvarInitCount;
static RpAfterDvarInitCb s_cbAfterDvarInit[RP_MAX_CALLBACKS];
static int s_cbAfterDvarInitCount;
static RpGameInitCb s_cbGameInit[RP_MAX_CALLBACKS];
static int s_cbGameInitCount;
static RpGameShutdownCb s_cbGameShutdown[RP_MAX_CALLBACKS];
static int s_cbGameShutdownCount;
static RpPlayerPreConnectCb s_cbPlayerPreConnect[RP_MAX_CALLBACKS];
static int s_cbPlayerPreConnectCount;
static RpPlayerConnectCb s_cbPlayerConnect[RP_MAX_CALLBACKS];
static int s_cbPlayerConnectCount;
static RpPlayerDisconnectCb s_cbPlayerDisconnect[RP_MAX_CALLBACKS];
static int s_cbPlayerDisconnectCount;
static RpScriptsLoadCb s_cbScriptsLoad[RP_MAX_CALLBACKS];
static int s_cbScriptsLoadCount;
static RpScriptsExecuteCb s_cbScriptsExecute[RP_MAX_CALLBACKS];
static int s_cbScriptsExecuteCount;

static struct _RTL_CRITICAL_SECTION__alt1 s_lock;
static int s_lockReady;

// ---------------------------------------------------------------------------
// helpers
// ---------------------------------------------------------------------------

static int Rp_StrLen(const char *s)
{
    int n = 0;
    if (s) while (s[n]) ++n;
    return n;
}

static char Rp_ToLower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static bool Rp_EqualsCI(const char *a, const char *b)
{
    if (!a || !b) return false;
    while (*a && *b)
    {
        if (Rp_ToLower(*a) != Rp_ToLower(*b)) return false;
        ++a; ++b;
    }
    return *a == *b;
}

static int Rp_StrCmp(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static bool Rp_Copy(char *dst, int cap, const char *src)
{
    int i = 0;
    if (!src) src = "";
    while (src[i] && i < cap - 1) { dst[i] = src[i]; ++i; }
    dst[i] = 0;
    return src[i] == 0;
}

static void Rp_EnsureLock(void)
{
    if (!s_lockReady)
    {
        InitializeCriticalSection((LPCRITICAL_SECTION__alt1)&s_lock);
        s_lockReady = 1;
    }
}

static void Rp_Lock(void)
{
    Rp_EnsureLock();
    EnterCriticalSection((LPCRITICAL_SECTION__alt1)&s_lock);
}

static void Rp_Unlock(void)
{
    LeaveCriticalSection((LPCRITICAL_SECTION__alt1)&s_lock);
}

// The client console tee (client_console.cpp) only sees Com_Printf made on the main
// thread: retail Sys_Print gates Conbuf_AppendText on the main thread id. A plugin
// callback that runs on the game thread (SV_ServerThread: scheduler `game` callbacks,
// player connect events, GSC builtins called by server scripts) would print to the
// game console only and never reach the log file. CL_Console_Emit is the same sink
// the tee uses and is safe from any thread; the dedicated server and the x86 helper
// link the no-op fallback.
#if !defined(RP_X86_HELPER)
extern "C" void CL_Console_Emit(const char *text);
extern "C" void Rp_ConsoleEmit_Fallback(const char *text) { (void)text; }
#pragma comment(linker, "/alternatename:CL_Console_Emit=Rp_ConsoleEmit_Fallback")
#endif

extern "C" void RequiemPlugins_EmitLine_NotRetail(int level, const char *line)
{
    if (!line) return;
    if (level == 1)
        Com_PrintWarning(0, (char *)"%s", line);
    else if (level == 2)
        Com_PrintError(0, (char *)"%s", line);
    else
        Com_Printf(0, (char *)"%s", line);
#if !defined(RP_X86_HELPER)
    if (!Sys_IsMainThread())
        CL_Console_Emit(line);
#endif
}

static void Rp_LogLine(int kind, const char *message)
{
    if (!message) return;
    int n = Rp_StrLen(message);
    bool newline = n > 0 && message[n - 1] == '\n';
    const char *suffix = newline ? "" : "\n";
#if defined(RP_X86_HELPER)
    // The helper's own output never reaches the client log; its lines go out through
    // the reply outbox instead (RequiemPlugins_EmitLine_NotRetail on the client side).
    if (kind == 1)
        Com_PrintWarning(0, (char *)"[plugins] %s%s", message, suffix);
    else if (kind == 2)
        Com_PrintError(0, (char *)"[plugins] %s%s", message, suffix);
    else
        Com_Printf(0, (char *)"[plugins] %s%s", message, suffix);
#else
    char line[1200];
    // _snprintf, not Com_sprintf: the corpus Com_sprintf template overload matches
    // (const char *, const char *) arguments and has no definition.
    _snprintf(line, (uint)sizeof(line), (char *)"[plugins] %s%s", message, suffix);
    line[sizeof(line) - 1] = 0;
    RequiemPlugins_EmitLine_NotRetail(kind, line);
#endif
}

static void Rp_PluginDir(char *dir, int cap)
{
#if defined(RP_X86_HELPER)
    Rp_Copy(dir, cap, RpX86H_PluginDir());
#else
    const char *install = Sys_DefaultInstallPath();
    if (!install) install = "";
    int n = Rp_StrLen(install);
    if (n > 0 && (install[n - 1] == '\\' || install[n - 1] == '/'))
        _snprintf(dir, (uint)cap, (char *)"%splugins", install);
    else
        _snprintf(dir, (uint)cap, (char *)"%s\\plugins", install);
    dir[cap - 1] = 0;
#endif
}

static int Rp_FindDlls(const char *dir, char names[][RP_PLUGIN_FILE_LEN], int maxNames)
{
    char pattern[512];
    _WIN32_FIND_DATAA__alt1 found;
    HANDLE find;
    int count = 0;

    _snprintf(pattern, (uint)sizeof(pattern), (char *)"%s\\*.dll", dir);
    pattern[sizeof(pattern) - 1] = 0;
    memset((uchar *)&found, 0, sizeof(found));
    find = FindFirstFileExA((LPCSTR__alt1)pattern, (FINDEX_INFO_LEVELS__alt1)0, &found,
                            (FINDEX_SEARCH_OPS__alt1)0, (LPVOID)0, 0);
    if (find == RP_INVALID_HANDLE || find == (HANDLE)0) return 0;
    do
    {
        int n;
        if ((found.dwFileAttributes & 0x10u) != 0) continue; // directory
        if ((found.dwFileAttributes & 0x400u) != 0) continue; // reparse point / symlink
        n = Rp_StrLen(found.cFileName);
        if (n < 5 || !Rp_EqualsCI(found.cFileName + n - 4, ".dll")) continue;
        if (count >= maxNames) continue;
        if (!Rp_Copy(names[count], RP_PLUGIN_FILE_LEN, found.cFileName)) continue;
        ++count;
    } while (FindNextFileA(find, &found));
    FindClose(find);

    // Stable alphabetical loading order.
    for (int i = 1; i < count; ++i)
    {
        char tmp[RP_PLUGIN_FILE_LEN];
        int j = i;
        Rp_Copy(tmp, (int)sizeof(tmp), names[i]);
        while (j > 0 && Rp_StrCmp(names[j - 1], tmp) > 0)
        {
            Rp_Copy(names[j], RP_PLUGIN_FILE_LEN, names[j - 1]);
            --j;
        }
        Rp_Copy(names[j], RP_PLUGIN_FILE_LEN, tmp);
    }
    return count;
}

static void *Rp_Proc(void *module, const char *name)
{
    return (void *)GetProcAddress((HMODULE__alt1)module, (LPCSTR__alt1)name);
}

// Reads the PE COFF machine field without loading the DLL, so a non-x64 file
// gets a clear message instead of LoadLibrary's generic error.
static int Rp_PeMachine(const char *path, unsigned short *machine)
{
    HANDLE h;
    unsigned char buf[4096];
    DWORD got = 0;
    long peOff;

    if (machine) *machine = 0;
    h = CreateFileA((LPCSTR__alt1)path, 0x80000000u, 7u, (LPSECURITY_ATTRIBUTES__alt1)0, 3u, 0x80u, (HANDLE)0);
    if (h == RP_INVALID_HANDLE || h == (HANDLE)0) return 0;
    if (!ReadFile(h, buf, (DWORD)sizeof(buf), (LPDWORD__alt1)&got, (LPOVERLAPPED__alt1)0))
    {
        CloseHandle(h);
        return 0;
    }
    CloseHandle(h);
    if (got < 0x40 || buf[0] != 'M' || buf[1] != 'Z') return 0;
    peOff = *(long *)(buf + 0x3c);
    if (peOff < 0x40 || peOff > (long)sizeof(buf) - 6) return 0;
    if (buf[peOff] != 'P' || buf[peOff + 1] != 'E' || buf[peOff + 2] != 0 || buf[peOff + 3] != 0) return 0;
    if (machine) *machine = (unsigned short)(buf[peOff + 4] | ((unsigned short)buf[peOff + 5] << 8));
    return 1;
}

// ---------------------------------------------------------------------------
// SHA-256, file fingerprints and mod/plugin identity
// ---------------------------------------------------------------------------

static bool Rp_StartsWithCI(const char *s, const char *prefix)
{
    if (!s || !prefix) return false;
    while (*prefix)
    {
        if (Rp_ToLower(*s) != Rp_ToLower(*prefix)) return false;
        ++s; ++prefix;
    }
    return true;
}

struct RpSha256
{
    unsigned int h[8];
    unsigned char block[64];
    unsigned int used;
    unsigned long long total;
};

static const unsigned int s_rpShaK[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

static unsigned int Rp_Ror(unsigned int x, int n)
{
    return (x >> n) | (x << (32 - n));
}

static void Rp_ShaBlock(RpSha256 *s, const unsigned char *p)
{
    unsigned int w[64];
    unsigned int v[8];
    unsigned int t1, t2;
    int i;
    for (i = 0; i < 16; ++i)
        w[i] = ((unsigned int)p[i * 4] << 24) | ((unsigned int)p[i * 4 + 1] << 16) |
               ((unsigned int)p[i * 4 + 2] << 8) | (unsigned int)p[i * 4 + 3];
    for (i = 16; i < 64; ++i)
        w[i] = w[i - 16] + (Rp_Ror(w[i - 15], 7) ^ Rp_Ror(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 7] +
               (Rp_Ror(w[i - 2], 17) ^ Rp_Ror(w[i - 2], 19) ^ (w[i - 2] >> 10));
    for (i = 0; i < 8; ++i) v[i] = s->h[i];
    for (i = 0; i < 64; ++i)
    {
        t1 = v[7] + (Rp_Ror(v[4], 6) ^ Rp_Ror(v[4], 11) ^ Rp_Ror(v[4], 25)) +
             ((v[4] & v[5]) ^ (~v[4] & v[6])) + s_rpShaK[i] + w[i];
        t2 = (Rp_Ror(v[0], 2) ^ Rp_Ror(v[0], 13) ^ Rp_Ror(v[0], 22)) +
             ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        v[7] = v[6]; v[6] = v[5]; v[5] = v[4]; v[4] = v[3] + t1;
        v[3] = v[2]; v[2] = v[1]; v[1] = v[0]; v[0] = t1 + t2;
    }
    for (i = 0; i < 8; ++i) s->h[i] += v[i];
}

static void Rp_ShaInit(RpSha256 *s)
{
    static const unsigned int start[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                                          0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    for (int i = 0; i < 8; ++i) s->h[i] = start[i];
    s->used = 0;
    s->total = 0;
}

static void Rp_ShaAdd(RpSha256 *s, const void *data, unsigned int length)
{
    const unsigned char *p = (const unsigned char *)data;
    s->total += length;
    while (length > 0)
    {
        unsigned int take = 64 - s->used < length ? 64 - s->used : length;
        for (unsigned int k = 0; k < take; ++k) s->block[s->used + k] = p[k];
        s->used += take;
        p += take;
        length -= take;
        if (s->used == 64)
        {
            Rp_ShaBlock(s, s->block);
            s->used = 0;
        }
    }
}

// First `digits` lowercase hex digits of the SHA-256 digest (digits <= 64).
static void Rp_ShaEndPrefix(RpSha256 *s, char *out, int digits)
{
    static const char hexDigits[] = "0123456789abcdef";
    unsigned char digest[32];
    unsigned char tail[8];
    unsigned char mark = 0x80;
    unsigned char zero = 0;
    unsigned long long bits = s->total * 8ULL;
    int i;

    Rp_ShaAdd(s, &mark, 1);
    while (s->used != 56) Rp_ShaAdd(s, &zero, 1);
    for (i = 0; i < 8; ++i) tail[i] = (unsigned char)(bits >> (56 - 8 * i));
    Rp_ShaAdd(s, tail, 8);
    for (i = 0; i < 32; ++i) digest[i] = (unsigned char)(s->h[i / 4] >> (24 - 8 * (i % 4)));
    if (digits > 64) digits = 64;
    for (i = 0; i < digits; ++i)
        out[i] = hexDigits[(digest[i / 2] >> ((i & 1) ? 0 : 4)) & 15];
    out[digits] = 0;
}

static void Rp_AppendStr(char *buf, int cap, int *len, const char *s)
{
    while (s && *s && *len < cap - 1) buf[(*len)++] = *s++;
    buf[*len] = 0;
}

static void Rp_AppendChar(char *buf, int cap, int *len, char c)
{
    if (*len < cap - 1) buf[(*len)++] = c;
    buf[*len] = 0;
}

static void Rp_AppendUInt(char *buf, int cap, int *len, unsigned int v)
{
    char tmp[12];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    else while (v != 0) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n > 0) Rp_AppendChar(buf, cap, len, tmp[--n]);
}

static void Rp_MakePath(char *out, int cap, const char *dir, const char *name)
{
    if (cap < 1) return;
    _snprintf(out, (uint)cap, (char *)"%s\\%s", dir, name);
    out[cap - 1] = 0;
}

static void Rp_InstallJoin(char *out, int cap, const char *sub)
{
    const char *install = Sys_DefaultInstallPath();
    int n;
    if (!install) install = "";
    n = Rp_StrLen(install);
    if (cap < 1) return;
    if (n > 0 && (install[n - 1] == '\\' || install[n - 1] == '/'))
        _snprintf(out, (uint)cap, (char *)"%s%s", install, sub);
    else
        _snprintf(out, (uint)cap, (char *)"%s\\%s", install, sub);
    out[cap - 1] = 0;
}

static int Rp_ShaFile(const char *path, char *hex)
{
    RpSha256 sha;
    HANDLE h;
    unsigned char buf[4096];
    DWORD got;
    int ok = 1;

    h = CreateFileA((LPCSTR__alt1)path, 0x80000000u, 7u, (LPSECURITY_ATTRIBUTES__alt1)0, 3u, 0x80u,
                    (HANDLE)0);
    if (h == RP_INVALID_HANDLE || h == (HANDLE)0) return 0;
    Rp_ShaInit(&sha);
    for (;;)
    {
        got = 0;
        if (!ReadFile(h, buf, (DWORD)sizeof(buf), (LPDWORD__alt1)&got, (LPOVERLAPPED__alt1)0))
        {
            ok = 0;
            break;
        }
        if (got == 0) break;
        Rp_ShaAdd(&sha, buf, (unsigned int)got);
    }
    CloseHandle(h);
    if (!ok) return 0;
    Rp_ShaEndPrefix(&sha, hex, 64);
    return 1;
}

struct RpPluginFileInfo
{
    char name[RP_PLUGIN_FILE_LEN];
    unsigned int size;
};

static int Rp_CollectPluginFiles(const char *dir, RpPluginFileInfo *out, int max)
{
    char pattern[560];
    _WIN32_FIND_DATAA__alt1 found;
    HANDLE find;
    int count = 0;

    _snprintf(pattern, (uint)sizeof(pattern), (char *)"%s\\*.dll", dir);
    pattern[sizeof(pattern) - 1] = 0;
    memset((uchar *)&found, 0, sizeof(found));
    find = FindFirstFileExA((LPCSTR__alt1)pattern, (FINDEX_INFO_LEVELS__alt1)0, &found,
                            (FINDEX_SEARCH_OPS__alt1)0, (LPVOID)0, 0);
    if (find == RP_INVALID_HANDLE || find == (HANDLE)0) return 0;
    do
    {
        int n;
        if ((found.dwFileAttributes & 0x10u) != 0) continue;
        if ((found.dwFileAttributes & 0x400u) != 0) continue;
        if (found.nFileSizeHigh != 0) continue;
        n = Rp_StrLen(found.cFileName);
        if (n < 5 || !Rp_EqualsCI(found.cFileName + n - 4, ".dll")) continue;
        if (count >= max) continue;
        if (!Rp_Copy(out[count].name, RP_PLUGIN_FILE_LEN, found.cFileName)) continue;
        out[count].size = (unsigned int)found.nFileSizeLow;
        ++count;
    } while (FindNextFileA(find, &found));
    FindClose(find);

    for (int i = 1; i < count; ++i)
    {
        RpPluginFileInfo tmp = out[i];
        int j = i;
        while (j > 0 && Rp_StrCmp(out[j - 1].name, tmp.name) > 0)
        {
            out[j] = out[j - 1];
            --j;
        }
        out[j] = tmp;
    }
    return count;
}

extern "C" int RequiemPlugins_InventoryHash_NotRetail(char *hash, int hashSize)
{
    static char s_meta[2048];
    static char s_cached[RP_PLUGIN_HASH_LEN];
    static int s_rpInvValid;
    RpPluginFileInfo files[RP_MAX_PLUGINS];
    char dir[512];
    char meta[2048];
    int mlen = 0;
    int count;

    if (!hash || hashSize < RP_PLUGIN_HASH_LEN) return 0;
    hash[0] = 0;
    Rp_Lock();
    Rp_PluginDir(dir, (int)sizeof(dir));
    count = Rp_CollectPluginFiles(dir, files, RP_MAX_PLUGINS);
    if (count <= 0)
    {
        s_rpInvValid = 0;
        Rp_Unlock();
        return 0;
    }
    meta[0] = 0;
    for (int i = 0; i < count; ++i)
    {
        for (const char *p = files[i].name; *p; ++p) Rp_AppendChar(meta, (int)sizeof(meta), &mlen, Rp_ToLower(*p));
        Rp_AppendChar(meta, (int)sizeof(meta), &mlen, '|');
        Rp_AppendUInt(meta, (int)sizeof(meta), &mlen, files[i].size);
        Rp_AppendChar(meta, (int)sizeof(meta), &mlen, '\n');
    }
    if (s_rpInvValid && Rp_StrCmp(s_meta, meta) == 0)
    {
        Rp_Copy(hash, hashSize, s_cached);
        Rp_Unlock();
        return 1;
    }
    {
        RpSha256 outer;
        char computed[RP_PLUGIN_HASH_LEN];
        char path[640];
        char fileHex[RP_SHA_HEX_LEN];
        char line[260];

        Rp_ShaInit(&outer);
        for (int i = 0; i < count; ++i)
        {
            int ll = 0;
            Rp_MakePath(path, (int)sizeof(path), dir, files[i].name);
            if (!Rp_ShaFile(path, fileHex))
                Rp_Copy(fileHex, (int)sizeof(fileHex), "unreadable");
            line[0] = 0;
            for (const char *p = files[i].name; *p; ++p) Rp_AppendChar(line, (int)sizeof(line), &ll, Rp_ToLower(*p));
            Rp_AppendChar(line, (int)sizeof(line), &ll, ' ');
            Rp_AppendUInt(line, (int)sizeof(line), &ll, files[i].size);
            Rp_AppendChar(line, (int)sizeof(line), &ll, ' ');
            Rp_AppendStr(line, (int)sizeof(line), &ll, fileHex);
            Rp_AppendChar(line, (int)sizeof(line), &ll, '\n');
            Rp_ShaAdd(&outer, line, (unsigned int)ll);
        }
        Rp_ShaEndPrefix(&outer, computed, 32);
        Rp_Copy(hash, hashSize, computed);
        Rp_Copy(s_cached, (int)sizeof(s_cached), computed);
        Rp_Copy(s_meta, (int)sizeof(s_meta), meta);
        s_rpInvValid = 1;
    }
    Rp_Unlock();
    return 1;
}

#if !defined(RP_X86_HELPER)
static int Rp_ValidModName(const char *s)
{
    int n = 0;
    if (!s || !s[0] || s[0] == '.') return 0;
    for (; s[n]; ++n)
    {
        char c = s[n];
        if (n >= 40) return 0;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-' || c == '.')) return 0;
        if (c == '.' && s[n + 1] == '.') return 0;
    }
    return n > 0;
}

static int Rp_ModNameFromFsGame(char *out, int cap)
{
    dvar_t *v;
    const char *g;
    if (!out || cap < 1) return 0;
    out[0] = 0;
    v = Dvar_FindVar((char *)"fs_game");
    if (!v) return 0;
    g = Dvar_GetString(v);
    if (!g || Rp_StrLen(g) < 5 || !Rp_StartsWithCI(g, "mods") || (g[4] != '/' && g[4] != '\\')) return 0;
    if (!Rp_ValidModName(g + 5)) return 0;
    return Rp_Copy(out, cap, g + 5) ? 1 : 0;
}

static int Rp_ModDirResolve(const char *mod, char *out, int cap)
{
    char rel[96];
    char alt[360];
    DWORD attr;
    if (cap < 1) return 0;
    out[0] = 0;
    _snprintf(rel, (uint)sizeof(rel), (char *)"mods\\%s", mod);
    rel[sizeof(rel) - 1] = 0;
    Rp_InstallJoin(out, cap, rel);
    attr = GetFileAttributesA((LPCSTR__alt1)out);
    if (attr != 0xffffffffu && (attr & 0x10u) != 0) return 1;
    _snprintf(rel, (uint)sizeof(rel), (char *)"content\\mods\\%s", mod);
    rel[sizeof(rel) - 1] = 0;
    Rp_InstallJoin(alt, (int)sizeof(alt), rel);
    attr = GetFileAttributesA((LPCSTR__alt1)alt);
    if (attr != 0xffffffffu && (attr & 0x10u) != 0)
    {
        Rp_Copy(out, cap, alt);
        return 1;
    }
    return 0;
}

static int Rp_ValidModFileName(const char *name)
{
    static const char *const exts[] = {".ff", ".ipak", ".iwd", ".sabl", ".sabs"};
    const char *dot = 0;
    int n = 0;
    int i;
    if (!name || !name[0] || name[0] == '.') return 0;
    for (; name[n]; ++n)
    {
        char c = name[n];
        if (n >= 47) return 0;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-' || c == '.')) return 0;
        if (c == '.') dot = name + n;
        if (c == '.' && name[n + 1] == '.') return 0;
    }
    for (i = 0; dot && i < 5; ++i) if (Rp_EqualsCI(dot, exts[i])) return 1;
    return 0;
}

static int Rp_ServerOnlyFolder(const char *dir, int depth, int scripts, int *gscCount)
{
    char pattern[520];
    char path[512];
    _WIN32_FIND_DATAA__alt1 found;
    HANDLE find;
    DWORD attr;
    int ok = 1;

    if (depth > 8 || Rp_StrLen(dir) > 420) return 0;
    attr = GetFileAttributesA((LPCSTR__alt1)dir);
    if (attr == 0xffffffffu || (attr & 0x10u) == 0 || (attr & 0x400u) != 0) return 0;
    _snprintf(pattern, (uint)sizeof(pattern), (char *)"%s\\*", dir);
    pattern[sizeof(pattern) - 1] = 0;
    memset((uchar *)&found, 0, sizeof(found));
    find = FindFirstFileExA((LPCSTR__alt1)pattern, (FINDEX_INFO_LEVELS__alt1)0, &found,
                            (FINDEX_SEARCH_OPS__alt1)0, (LPVOID)0, 0);
    if (find == RP_INVALID_HANDLE || find == (HANDLE)0) return 0;
    do
    {
        const char *name = found.cFileName;
        const char *dot = 0;
        if (Rp_StrCmp(name, ".") == 0 || Rp_StrCmp(name, "..") == 0) continue;
        if (Rp_StrLen(dir) + Rp_StrLen(name) + 2 > (int)sizeof(path)) { ok = 0; break; }
        Rp_MakePath(path, (int)sizeof(path), dir, name);
        if ((found.dwFileAttributes & 0x400u) != 0) { ok = 0; break; }
        if ((found.dwFileAttributes & 0x10u) != 0)
        {
            if ((!scripts && !Rp_EqualsCI(name, "scripts") && !Rp_EqualsCI(name, "raw") && !Rp_EqualsCI(name, "maps")) ||
                !Rp_ServerOnlyFolder(path, depth + 1, 1, gscCount))
            {
                ok = 0;
                break;
            }
        }
        else
        {
            for (const char *p = name; *p; ++p) if (*p == '.') dot = p;
            if (scripts && dot && Rp_EqualsCI(dot, ".gsc")) { ++*gscCount; continue; }
            if (!scripts && (Rp_EqualsCI(name, "modload.txt") || Rp_EqualsCI(name, "mod.json") ||
                Rp_EqualsCI(name, "readme") || Rp_EqualsCI(name, "readme.txt") || Rp_EqualsCI(name, "readme.md") ||
                Rp_EqualsCI(name, "license") || Rp_EqualsCI(name, "license.txt"))) continue;
            ok = 0;
            break;
        }
    } while (FindNextFileA(find, &found));
    FindClose(find);
    return ok;
}

static int Rp_LowerStrCmp(const char *a, const char *b)
{
    while (*a && Rp_ToLower(*a) == Rp_ToLower(*b)) { ++a; ++b; }
    return (int)(unsigned char)Rp_ToLower(*a) - (int)(unsigned char)Rp_ToLower(*b);
}

static void Rp_ModFastHash(const char *mod, char *out, int outCap)
{
    char dir[340];
    char names[RP_MOD_MAX_FILES][48];
    unsigned int sizes[RP_MOD_MAX_FILES];
    char pattern[380];
    _WIN32_FIND_DATAA__alt1 found;
    HANDLE find;
    int count = 0;
    int overflow = 0;
    RpSha256 sha;
    char full[RP_MOD_HASH_LEN];

    if (!out || outCap < 1) return;
    out[0] = 0;
    Rp_ModDirResolve(mod, dir, (int)sizeof(dir));
    _snprintf(pattern, (uint)sizeof(pattern), (char *)"%s\\*", dir);
    pattern[sizeof(pattern) - 1] = 0;
    memset((uchar *)&found, 0, sizeof(found));
    find = FindFirstFileExA((LPCSTR__alt1)pattern, (FINDEX_INFO_LEVELS__alt1)0, &found,
                            (FINDEX_SEARCH_OPS__alt1)0, (LPVOID)0, 0);
    if (find != RP_INVALID_HANDLE && find != (HANDLE)0)
    {
        do
        {
            if ((found.dwFileAttributes & 0x10u) != 0) continue;
            if ((found.dwFileAttributes & 0x400u) != 0) continue;
            if (!Rp_ValidModFileName(found.cFileName)) continue;
            if (count >= RP_MOD_MAX_FILES) { overflow = 1; continue; }
            if (!Rp_Copy(names[count], 48, found.cFileName)) continue;
            sizes[count] = found.nFileSizeHigh == 0 ? (unsigned int)found.nFileSizeLow : 0xffffffffu;
            ++count;
        } while (FindNextFileA(find, &found));
        FindClose(find);
    }
    for (int i = 1; i < count; ++i)
    {
        char tmpName[48];
        unsigned int tmpSize = sizes[i];
        int j = i;
        Rp_Copy(tmpName, (int)sizeof(tmpName), names[i]);
        while (j > 0 && Rp_LowerStrCmp(names[j - 1], tmpName) > 0)
        {
            Rp_Copy(names[j], 48, names[j - 1]);
            sizes[j] = sizes[j - 1];
            --j;
        }
        Rp_Copy(names[j], 48, tmpName);
        sizes[j] = tmpSize;
    }

    Rp_ShaInit(&sha);
    if (overflow) Rp_ShaAdd(&sha, "overflow\n", 9);
    for (int i = 0; i < count; ++i)
    {
        char line[160];
        int ll = 0;
        line[0] = 0;
        for (const char *p = names[i]; *p; ++p) Rp_AppendChar(line, (int)sizeof(line), &ll, Rp_ToLower(*p));
        Rp_AppendChar(line, (int)sizeof(line), &ll, ' ');
        Rp_AppendUInt(line, (int)sizeof(line), &ll, sizes[i]);
        Rp_AppendChar(line, (int)sizeof(line), &ll, '\n');
        Rp_ShaAdd(&sha, line, (unsigned int)ll);
    }
    Rp_ShaEndPrefix(&sha, full, 16);
    Rp_Copy(out, outCap, full);
}

// Returns 1 when fs_game selects a client-visible mod (not loose server-only GSC).
static int Rp_ModIdentity(char *name, int nameCap, char *hash, int hashCap)
{
    char mod[RP_MOD_NAME_LEN];
    char dir[340];
    char fast[RP_MOD_HASH_LEN];

    if (nameCap < 1 || hashCap < 1) return 0;
    name[0] = 0;
    hash[0] = 0;
    if (!Rp_ModNameFromFsGame(mod, (int)sizeof(mod))) return 0;
    if (Rp_ModDirResolve(mod, dir, (int)sizeof(dir)))
    {
        int gscCount = 0;
        if (Rp_ServerOnlyFolder(dir, 0, 0, &gscCount)) return 0;
    }
    Rp_ModFastHash(mod, fast, (int)sizeof(fast));
    Rp_Copy(name, nameCap, mod);
    Rp_Copy(hash, hashCap, fast);
    return 1;
}
#endif // !RP_X86_HELPER

#if !defined(RP_X86_HELPER)
extern "C" void RequiemIdentity_AddConnectKeys_NotRetail(char *info, int infoSize)
{
    char plug[RP_PLUGIN_HASH_LEN];
    char mod[RP_MOD_NAME_LEN];
    char modHash[RP_MOD_HASH_LEN];
    (void)infoSize;
    if (!info) return;
    if (RequiemPlugins_InventoryHash_NotRetail(plug, (int)sizeof(plug)) && plug[0])
        Info_SetValueForKey(info, (char *)"rplug", plug);
    if (Rp_ModIdentity(mod, (int)sizeof(mod), modHash, (int)sizeof(modHash)))
    {
        Info_SetValueForKey(info, (char *)"rmod", mod);
        Info_SetValueForKey(info, (char *)"rmodhash", modHash);
    }
}

extern "C" void RequiemIdentity_AddServerInfoKeys_NotRetail(char *info, int infoSize)
{
    char plug[RP_PLUGIN_HASH_LEN];
    char mod[RP_MOD_NAME_LEN];
    char modHash[RP_MOD_HASH_LEN];
    (void)infoSize;
    if (!info) return;
    if (RequiemPlugins_HostAllowed_NotRetail() &&
        RequiemPlugins_InventoryHash_NotRetail(plug, (int)sizeof(plug)) && plug[0])
        Info_SetValueForKey(info, (char *)"rplug", plug);
    if (Rp_ModIdentity(mod, (int)sizeof(mod), modHash, (int)sizeof(modHash)))
    {
        Info_SetValueForKey(info, (char *)"rmod", mod);
        Info_SetValueForKey(info, (char *)"rmodhash", modHash);
    }
}

static char s_identityError[192];

extern "C" const char *RequiemIdentity_CheckConnect_NotRetail(const char *info)
{
    char migrating[8];
    char hostPlug[RP_PLUGIN_HASH_LEN];
    char mod[RP_MOD_NAME_LEN];
    char modHash[RP_MOD_HASH_LEN];

    if (!info) return 0;
    Rp_Copy(migrating, (int)sizeof(migrating), Info_ValueForKey((char *)info, (char *)"migrating"));
    // A host-migration reconnect was already admitted by the original host;
    // its server-built packet carries no fingerprint keys.
    if (atoi(migrating) != 0) return 0;
    if (RequiemPlugins_HostAllowed_NotRetail() &&
        RequiemPlugins_InventoryHash_NotRetail(hostPlug, (int)sizeof(hostPlug)) && hostPlug[0])
    {
        char clientPlug[RP_PLUGIN_HASH_LEN];
        Rp_Copy(clientPlug, (int)sizeof(clientPlug), Info_ValueForKey((char *)info, (char *)"rplug"));
        if (!Rp_EqualsCI(clientPlug, hostPlug))
        {
            Com_sprintf(s_identityError, (int)sizeof(s_identityError),
                        (char *)"This server uses Requiem plugins. Install the same DLL files in storage\\t6\\plugins and try again.");
            return s_identityError;
        }
    }
    if (Rp_ModIdentity(mod, (int)sizeof(mod), modHash, (int)sizeof(modHash)))
    {
        char clientMod[RP_MOD_NAME_LEN];
        char clientHash[RP_MOD_HASH_LEN];
        Rp_Copy(clientMod, (int)sizeof(clientMod), Info_ValueForKey((char *)info, (char *)"rmod"));
        Rp_Copy(clientHash, (int)sizeof(clientHash), Info_ValueForKey((char *)info, (char *)"rmodhash"));
        if (!Rp_EqualsCI(clientMod, mod) || !Rp_EqualsCI(clientHash, modHash))
        {
            Com_sprintf(s_identityError, (int)sizeof(s_identityError),
                        (char *)"This server runs the mod %s. Install and select the same mod to join.", mod);
            return s_identityError;
        }
    }
    return 0;
}

static char s_hostInfoError[192];

extern "C" const char *RequiemIdentity_CheckHostInfo_NotRetail(const char *info)
{
    char hostPlug[RP_PLUGIN_HASH_LEN];
    char hostMod[RP_MOD_NAME_LEN];
    char hostHash[RP_MOD_HASH_LEN];

    if (!info) return 0;
    RequiemPlugins_GuestNoteHost_NotRetail(0);
    s_lobbyHostPlug = 0;
    Rp_Copy(hostPlug, (int)sizeof(hostPlug), Info_ValueForKey((char *)info, (char *)"rplug"));
    if (hostPlug[0])
    {
        char ownPlug[RP_PLUGIN_HASH_LEN];
        if (!RequiemPlugins_InventoryHash_NotRetail(ownPlug, (int)sizeof(ownPlug)) || !ownPlug[0] ||
            !Rp_EqualsCI(hostPlug, ownPlug))
        {
            Com_sprintf(s_hostInfoError, (int)sizeof(s_hostInfoError),
                        (char *)"This server needs Requiem plugins. Put the same DLL files in storage\\t6\\plugins to join.");
            return s_hostInfoError;
        }
        // Same fingerprint as the host: the guest session starts this plugin set
        // once the client is connected to the private match (GuestFrame).
        RequiemPlugins_GuestNoteHost_NotRetail(1);
    }
    Rp_Copy(hostMod, (int)sizeof(hostMod), Info_ValueForKey((char *)info, (char *)"rmod"));
    Rp_Copy(hostHash, (int)sizeof(hostHash), Info_ValueForKey((char *)info, (char *)"rmodhash"));
    if (hostMod[0])
    {
        char ownMod[RP_MOD_NAME_LEN];
        char ownHash[RP_MOD_HASH_LEN];
        if (!Rp_ModIdentity(ownMod, (int)sizeof(ownMod), ownHash, (int)sizeof(ownHash)) ||
            !Rp_EqualsCI(ownMod, hostMod) || !Rp_EqualsCI(ownHash, hostHash))
        {
            Com_sprintf(s_identityError, (int)sizeof(s_identityError),
                        (char *)"This server runs the mod %s. Install and select the same mod to join.", hostMod);
            return s_identityError;
        }
    }
    return 0;
}
#endif // !RP_X86_HELPER

// ---------------------------------------------------------------------------
// host interfaces (Requiem SDK v1 layout == other clients v1 SDK layout)
// ---------------------------------------------------------------------------

class HostLogging final : public rif::logging
{
private:
    void info_internal(const char *message) override { Rp_LogLine(0, message); }
    void warn_internal(const char *message) override { Rp_LogLine(1, message); }
    void error_internal(const char *message) override { Rp_LogLine(2, message); }
};

class HostGsc final : public rif::gsc
{
private:
    void register_method_internal(const char *method, method_callback callback) override
    {
        if (!method || method[0] == 0 || !callback) return;
        Rp_Lock();
        for (int i = 0; i < s_gscMethodCount; ++i)
        {
            if (Rp_EqualsCI(s_gscMethods[i].name, method))
            {
                Com_PrintWarning(0, (char *)"[plugins] GSC method '%s' already registered; ignored\n", method);
                Rp_Unlock();
                return;
            }
        }
        if (s_gscMethodCount >= RP_MAX_GSC_METHODS ||
            !Rp_Copy(s_gscMethods[s_gscMethodCount].name, RP_GSC_NAME_LEN, method))
        {
            Com_PrintWarning(0, (char *)"[plugins] cannot register GSC method '%s' (table full or name too long)\n", method);
            Rp_Unlock();
            return;
        }
        s_gscMethods[s_gscMethodCount].fn = (void *)callback;
#if defined(RP_X86_HELPER)
        RpX86H_NotifyGscMethod(s_gscMethodCount, s_gscMethods[s_gscMethodCount].name);
#endif
        ++s_gscMethodCount;
        Rp_Unlock();
    }

    void register_function_internal(const char *function, function_callback callback) override
    {
        if (!function || function[0] == 0 || !callback) return;
        Rp_Lock();
        for (int i = 0; i < s_gscFunctionCount; ++i)
        {
            if (Rp_EqualsCI(s_gscFunctions[i].name, function))
            {
                Com_PrintWarning(0, (char *)"[plugins] GSC function '%s' already registered; ignored\n", function);
                Rp_Unlock();
                return;
            }
        }
        if (s_gscFunctionCount >= RP_MAX_GSC_FUNCTIONS ||
            !Rp_Copy(s_gscFunctions[s_gscFunctionCount].name, RP_GSC_NAME_LEN, function))
        {
            Com_PrintWarning(0, (char *)"[plugins] cannot register GSC function '%s' (table full or name too long)\n", function);
            Rp_Unlock();
            return;
        }
        s_gscFunctions[s_gscFunctionCount].fn = (void *)callback;
#if defined(RP_X86_HELPER)
        RpX86H_NotifyGscFunction(s_gscFunctionCount, s_gscFunctions[s_gscFunctionCount].name);
#endif
        ++s_gscFunctionCount;
        Rp_Unlock();
    }
};

class HostClientCommand final : public rif::client_command
{
private:
    void register_client_command_internal(const char *function, function_callback callback) override
    {
        if (!function || function[0] == 0 || !callback) return;
        Rp_Lock();
        for (int i = 0; i < s_clientCommandCount; ++i)
        {
            if (Rp_EqualsCI(s_clientCommands[i].name, function))
            {
                Com_PrintWarning(0, (char *)"[plugins] client command '%s' already registered; ignored\n", function);
                Rp_Unlock();
                return;
            }
        }
        if (s_clientCommandCount >= RP_MAX_CLIENT_COMMANDS ||
            !Rp_Copy(s_clientCommands[s_clientCommandCount].name, RP_GSC_NAME_LEN, function))
        {
            Com_PrintWarning(0, (char *)"[plugins] cannot register client command '%s' (table full or name too long)\n", function);
            Rp_Unlock();
            return;
        }
        s_clientCommands[s_clientCommandCount].callback = callback;
#if defined(RP_X86_HELPER)
        RpX86H_NotifyClientCommand(s_clientCommandCount, s_clientCommands[s_clientCommandCount].name);
#endif
        ++s_clientCommandCount;
        Rp_Unlock();
    }
};

#define RP_BIND_CALLBACK(list, count, cb) \
    do { \
        if ((cb) == 0) return; \
        Rp_Lock(); \
        if ((count) < RP_MAX_CALLBACKS) (list)[(count)++] = (cb); \
        else Com_PrintWarning(0, (char *)"[plugins] callback table full for %s\n", #list); \
        Rp_Unlock(); \
    } while (0)

class HostCallbacks final : public rif::callbacks
{
public:
    void on_dvar_init(on_dvar_init_callback callback) override { RP_BIND_CALLBACK(s_cbDvarInit, s_cbDvarInitCount, callback); }
    void on_after_dvar_init(on_after_dvar_init_callback callback) override { RP_BIND_CALLBACK(s_cbAfterDvarInit, s_cbAfterDvarInitCount, callback); }
    void on_game_init(on_game_init_callback callback) override { RP_BIND_CALLBACK(s_cbGameInit, s_cbGameInitCount, callback); }
    void on_game_shutdown(on_game_shutdown_callback callback) override { RP_BIND_CALLBACK(s_cbGameShutdown, s_cbGameShutdownCount, callback); }
    void on_player_pre_connect(on_player_pre_connect_callback callback) override { RP_BIND_CALLBACK(s_cbPlayerPreConnect, s_cbPlayerPreConnectCount, callback); }
    void on_player_connect(on_player_connect_callback callback) override { RP_BIND_CALLBACK(s_cbPlayerConnect, s_cbPlayerConnectCount, callback); }
    void on_player_disconnect(on_player_disconnect_callback callback) override { RP_BIND_CALLBACK(s_cbPlayerDisconnect, s_cbPlayerDisconnectCount, callback); }
    void on_scripts_load(on_scripts_load_callback callback) override { RP_BIND_CALLBACK(s_cbScriptsLoad, s_cbScriptsLoadCount, callback); }
    void on_scripts_execute(on_scripts_execute_callback callback) override { RP_BIND_CALLBACK(s_cbScriptsExecute, s_cbScriptsExecuteCount, callback); }
};

static void Rp_SchedAdd(int kind, int thread, unsigned int ms, bool reschedulable, void *callback)
{
    int slot = -1;
    if (!callback) return;
    Rp_Lock();
    for (int i = 0; i < RP_MAX_SCHEDULED; ++i)
    {
        if (!s_scheduled[i].used) { slot = i; break; }
    }
    if (slot < 0)
    {
        Com_PrintWarning(0, (char *)"[plugins] scheduler table full; callback ignored\n");
        Rp_Unlock();
        return;
    }
    RpSchedEntry &entry = s_scheduled[slot];
    unsigned int now = (unsigned int)timeGetTime();
    entry.used = 1;
    entry.kind = kind;
    entry.thread = thread == 1 ? 1 : 0;
    entry.interval = kind == 1 ? ms : 0;
    entry.due = kind == 2 ? now : now + ms;
    if (reschedulable) entry.fn.reschedulable = (rif::scheduler::reschedulable_callback)callback;
    else entry.fn.scheduled = (rif::scheduler::scheduled_callback)callback;
    ++s_scheduledCount;
    Rp_Unlock();
}

class HostScheduler final : public rif::scheduler
{
public:
    void delay(scheduled_callback callback, unsigned int milliseconds, thread th = main) override
    {
        Rp_SchedAdd(0, (int)th, milliseconds, false, (void *)callback);
    }
    void every(reschedulable_callback callback, unsigned int milliseconds, thread th = main) override
    {
        Rp_SchedAdd(1, (int)th, milliseconds, true, (void *)callback);
    }
    void on_frame(scheduled_callback callback, thread th = main) override
    {
        Rp_SchedAdd(2, (int)th, 0, false, (void *)callback);
    }
    void once(scheduled_callback callback, thread th = main) override
    {
        Rp_SchedAdd(0, (int)th, 0, false, (void *)callback);
    }
};

class HostInterface final : public rsdk::iinterface
{
private:
    HostCallbacks m_callbacks;
    HostClientCommand m_clientCommand;
    HostGsc m_gsc;
    HostLogging m_logging;
    HostScheduler m_scheduler;

public:
    rif::callbacks *callbacks() override { return &m_callbacks; }
    rif::client_command *client_command() override { return &m_clientCommand; }
    rif::gsc *gsc() override { return &m_gsc; }
    rif::logging *logging() override { return &m_logging; }
    rif::scheduler *scheduler() override { return &m_scheduler; }
};

static HostInterface s_interface;

// ---------------------------------------------------------------------------
// callback, scheduler and GSC dispatch
// ---------------------------------------------------------------------------

static void Rp_RunScheduler(int thread)
{
    if (!s_lockReady || s_pluginCount == 0 || s_scheduledCount == 0) return;
    Rp_Lock();
    unsigned int now = (unsigned int)timeGetTime();
    for (int i = 0; i < RP_MAX_SCHEDULED; ++i)
    {
        RpSchedEntry &entry = s_scheduled[i];
        if (!entry.used || entry.thread != thread) continue;
        if (entry.kind != 2 && (int)(now - entry.due) < 0) continue;
        if (entry.kind == 0)
        {
            rif::scheduler::scheduled_callback cb = entry.fn.scheduled;
            entry.used = 0;
            if (s_scheduledCount > 0) --s_scheduledCount;
            if (cb) cb();
        }
        else if (entry.kind == 2)
        {
            rif::scheduler::scheduled_callback cb = entry.fn.scheduled;
            if (cb) cb();
        }
        else
        {
            rif::scheduler::reschedulable_callback cb = entry.fn.reschedulable;
            entry.due = now + entry.interval;
            if (cb && cb() == rif::scheduler::remove)
            {
                entry.used = 0;
                if (s_scheduledCount > 0) --s_scheduledCount;
            }
        }
    }
    Rp_Unlock();
}

// ---------------------------------------------------------------------------
// plugin loading / shutdown
// ---------------------------------------------------------------------------

static void Rp_FireDvarInitCallbacks(void)
{
    Rp_Lock();
    int n = s_cbDvarInitCount;
    for (int i = 0; i < n; ++i) if (s_cbDvarInit[i]) s_cbDvarInit[i]();
    n = s_cbAfterDvarInitCount;
    for (int i = 0; i < n; ++i) if (s_cbAfterDvarInit[i]) s_cbAfterDvarInit[i]();
    Rp_Unlock();
}

extern "C" int RequiemPlugins_HostAllowed_NotRetail(void)
{
#if defined(RP_X86_HELPER)
    return 1;   // the helper is started by the client only for allowed sessions
#else
    if (Com_IsDedicatedBuild_desc()) return 0;
    if (SV_IsUNCMPMatchmakingUI()) return 0;
    return 1;
#endif
}

static void Rp_StopStartedPluginsUnlocked(void)
{
    for (int i = 0; i < s_pluginCount; ++i)
    {
        if (s_plugins[i].plugin && s_plugins[i].started)
        {
            s_plugins[i].started = 0;
            s_plugins[i].plugin->on_shutdown();
        }
    }
}

static void Rp_ClearSessionUnlocked(void)
{
    s_gscFunctionCount = 0;
    s_gscMethodCount = 0;
    s_clientCommandCount = 0;
    s_scheduledCount = 0;
    memset((uchar *)s_gscFunctions, 0, sizeof(s_gscFunctions));
    memset((uchar *)s_gscMethods, 0, sizeof(s_gscMethods));
    memset((uchar *)s_clientCommands, 0, sizeof(s_clientCommands));
    memset((uchar *)s_scheduled, 0, sizeof(s_scheduled));
    s_cbDvarInitCount = 0;
    s_cbAfterDvarInitCount = 0;
    s_cbGameInitCount = 0;
    s_cbGameShutdownCount = 0;
    s_cbPlayerPreConnectCount = 0;
    s_cbPlayerConnectCount = 0;
    s_cbPlayerDisconnectCount = 0;
    s_cbScriptsLoadCount = 0;
    s_cbScriptsExecuteCount = 0;
    s_sessionActive = 0;
}

// Loads the plugin DLLs of <exe>\plugins for the current session; caller holds no lock.
// Returns the number of plugins that started (in-process DLLs plus, in the x64 client,
// the plugins loaded by the x86 plugin host helper).
static int Rp_LoadSessionCore(int guest)
{
    char dir[512];
    char files[RP_MAX_PLUGIN_FILES][RP_PLUGIN_FILE_LEN];
    int fileCount;
#if RP_X86_BRIDGE
    int x86Count = 0;   // x86 DLLs found in the folder (loaded by rqm_plugin_host_x86.exe)
#endif

    Rp_Lock();
    if (s_sessionActive) { Rp_Unlock(); return s_pluginCount; }

    Rp_PluginDir(dir, (int)sizeof(dir));
    fileCount = Rp_FindDlls(dir, files, RP_MAX_PLUGIN_FILES);
    if (fileCount == 0)
    {
#if !defined(RP_X86_HELPER)
        if (!s_noPluginsLogged)
        {
            s_noPluginsLogged = 1;
            Com_Printf(0, (char *)"[plugins] no plugin DLLs in %s\n", dir);
        }
#endif
        Rp_Unlock();
        return 0;
    }
#if !defined(RP_X86_HELPER)
    if (guest)
        Com_Printf(0, (char *)"[plugins] guest session: loading from %s (%d DLL(s) found)\n", dir, fileCount);
    else
        Com_Printf(0, (char *)"[plugins] loading from %s (%d DLL(s) found)\n", dir, fileCount);
#endif

    for (int i = 0; i < fileCount; ++i)
    {
        char path[620];
        RpPlugin *existing = 0;
        for (int j = 0; j < s_pluginCount; ++j)
        {
            if (Rp_EqualsCI(s_plugins[j].file, files[i])) { existing = &s_plugins[j]; break; }
        }
        if (existing)
        {
            // The DLL stays loaded for the process lifetime; a later session calls
            // on_startup again with fresh dispatch tables.
            if (existing->plugin && !existing->started)
            {
                existing->plugin->on_startup((void *)&s_interface, RP_GAME_T6);
                existing->started = 1;
            }
            continue;
        }
        if (s_pluginCount >= RP_MAX_PLUGINS) break;
        HMODULE__alt1 module;
        void *versionProc;
        void *initProc;
        RpPluginV1 *plugin;
        const char *pluginName;
        unsigned int sdkVersion = 0;
        int native = 0;
        typedef unsigned int (__cdecl *RpVersionFn)(void);
        typedef void *(__cdecl *RpInitFn)(void);

        _snprintf(path, (uint)sizeof(path), (char *)"%s\\%s", dir, files[i]);
        path[sizeof(path) - 1] = 0;
        {
            unsigned short machine = 0;
            if (!Rp_PeMachine(path, &machine))
            {
                Com_Printf(0, (char *)"[plugins] %s: not a valid PE file; skipped\n", files[i]);
                continue;
            }
#if defined(RP_X86_HELPER)
            // The helper only owns the 32-bit DLLs; the x64 client loads the x64 ones.
            if (machine != 0x14cu) continue;
#elif defined(T6_X64)
            // x64 client: x86 DLLs go to the x86 plugin host helper.
            if (machine == 0x14cu) { ++x86Count; continue; }
            if (machine != 0x8664u)
            {
                Com_Printf(0, (char *)"[plugins] %s: not an x64 DLL (machine 0x%x); skipped\n",
                           files[i], (unsigned)machine);
                continue;
            }
#else
            if (machine != 0x14cu)
            {
                Com_Printf(0, (char *)"[plugins] %s: not an x86 DLL (machine 0x%x); skipped\n",
                           files[i], (unsigned)machine);
                continue;
            }
#endif
        }
        module = LoadLibraryA((LPCSTR__alt1)path);
        if (module == (HMODULE__alt1)0)
        {
            Com_Printf(0, (char *)"[plugins] %s: LoadLibrary failed (error %u)\n",
                       files[i], (unsigned)GetLastError());
            continue;
        }

        versionProc = Rp_Proc((void *)module, "requiem_sdk_version");
        if (versionProc != (void *)0)
        {
            sdkVersion = ((RpVersionFn)versionProc)();
            if (sdkVersion != 1u)
            {
                Com_Printf(0, (char *)"[plugins] %s: requiem_sdk_version %u is not supported (host: 1); skipped\n",
                           files[i], sdkVersion);
                FreeLibrary(module);
                continue;
            }
            native = 1;
        }

        initProc = Rp_Proc((void *)module, "on_initialize");
        if (initProc == (void *)0)
        {
            Com_Printf(0, (char *)"[plugins] %s: missing on_initialize export; not a Requiem/other client SDK plugin\n",
                       files[i]);
            FreeLibrary(module);
            continue;
        }

        plugin = (RpPluginV1 *)((RpInitFn)initProc)();
        if (plugin == (RpPluginV1 *)0)
        {
            Com_Printf(0, (char *)"[plugins] %s: on_initialize returned null; skipped\n", files[i]);
            FreeLibrary(module);
            continue;
        }

        pluginName = plugin->plugin_name();
        if (!pluginName) pluginName = files[i];

        if (!plugin->is_game_supported(RP_GAME_T6))
        {
            Com_Printf(0, (char *)"[plugins] %s (%s): is_game_supported(t6) is false; skipped\n", files[i], pluginName);
            FreeLibrary(module);
            continue;
        }

        if (native)
            Com_Printf(0, (char *)"[plugins] %s: %s (Requiem SDK v%u)\n", files[i], pluginName, sdkVersion);
        else
            Com_Printf(0, (char *)"[plugins] %s: %s (other client SDK v1 compatibility)\n", files[i], pluginName);

        plugin->on_startup((void *)&s_interface, RP_GAME_T6);

        RpPlugin &slot = s_plugins[s_pluginCount];
        slot.module = (void *)module;
        slot.plugin = plugin;
        slot.native = native;
        slot.started = 1;
        Rp_Copy(slot.file, RP_PLUGIN_FILE_LEN, files[i]);
        Rp_Copy(slot.name, RP_PLUGIN_NAME_LEN, pluginName);
        ++s_pluginCount;
    }

    s_sessionActive = 1;
    Rp_Unlock();

    int total = s_pluginCount;
#if RP_X86_BRIDGE
    // Only start the 32-bit helper when the folder really has x86 DLLs: an x64-only
    // setup must not pay for, or depend on, another process.
    if (x86Count > 0)
        total += RequiemPluginsX86_StartSession_NotRetail(dir);
#endif
#if !defined(RP_X86_HELPER)
    if (total > 0)
        Com_Printf(0, (char *)"[plugins] %d plugin(s) active\n", total);
    else
        Com_Printf(0, (char *)"[plugins] no plugin loaded from %s\n", dir);
#endif
    if (total > 0)
    {
        // Plugins load at G_InitGame, after the dvar system is up: deliver the
        // two dvar callbacks now so plugins can register dvars.
        Rp_FireDvarInitCallbacks();
    }
    return total;
}

static void Rp_StopSession(void)
{
#if RP_X86_BRIDGE
    RequiemPluginsX86_EndSession_NotRetail();
#endif
    if (!s_lockReady) return;
    Rp_Lock();
    Rp_StopStartedPluginsUnlocked();
    Rp_ClearSessionUnlocked();
    Rp_Unlock();
}

extern "C" void RequiemPlugins_EndSession_NotRetail(void)
{
    Rp_StopSession();
}

extern "C" void RequiemPlugins_EnsureLoaded_NotRetail(void)
{
    if (!RequiemPlugins_HostAllowed_NotRetail())
    {
        if (s_sessionActive && s_lockReady)
            Rp_StopSession();
        Com_Printf(0, (char *)"[plugins] disabled for this session (matchmaking or dedicated server)\n");
        return;
    }
    if (s_sessionActive) return;
    Rp_LoadSessionCore(0);
}

extern "C" void RequiemPlugins_Shutdown_NotRetail(void)
{
#if RP_X86_BRIDGE
    RequiemPluginsX86_EndSession_NotRetail();
#endif
    if (!s_lockReady || s_shutdownDone) return;
    Rp_Lock();
    if (s_shutdownDone) { Rp_Unlock(); return; }
    s_shutdownDone = 1;
    Rp_StopStartedPluginsUnlocked();
    Rp_ClearSessionUnlocked();
    Rp_Unlock();
}

extern "C" int RequiemPlugins_AnyAvailable_NotRetail(void)
{
    if (!RequiemPlugins_HostAllowed_NotRetail()) return 0;
    if (s_pluginCount > 0) return 1;
    {
        char dir[512];
        char files[1][RP_PLUGIN_FILE_LEN];
        Rp_PluginDir(dir, (int)sizeof(dir));
        if (Rp_FindDlls(dir, files, 1) > 0) return 1;
    }
    return 0;
}

extern "C" void RequiemPlugins_FrameMain_NotRetail(void)
{
    Rp_RunScheduler(0);
#if RP_X86_BRIDGE
    RequiemPluginsX86_FrameMain_NotRetail();
#endif
}

extern "C" void RequiemPlugins_FrameGame_NotRetail(void)
{
    Rp_RunScheduler(1);
#if RP_X86_BRIDGE
    RequiemPluginsX86_FrameGame_NotRetail();
#endif
}

extern "C" void RequiemPlugins_OnGameInit_NotRetail(int levelTime, int restart)
{
    Rp_Lock();
    int n = s_cbGameInitCount;
    for (int i = 0; i < n; ++i) if (s_cbGameInit[i]) s_cbGameInit[i](levelTime, restart);
    Rp_Unlock();
#if RP_X86_BRIDGE
    RequiemPluginsX86_Event_NotRetail(RPX_EVENT_GAME_INIT, levelTime, restart);
#endif
}

extern "C" void RequiemPlugins_OnGameShutdown_NotRetail(int freeScripts)
{
    Rp_Lock();
    int n = s_cbGameShutdownCount;
    for (int i = 0; i < n; ++i) if (s_cbGameShutdown[i]) s_cbGameShutdown[i](freeScripts);
    Rp_Unlock();
#if RP_X86_BRIDGE
    RequiemPluginsX86_Event_NotRetail(RPX_EVENT_GAME_SHUTDOWN, freeScripts, 0);
#endif
}

extern "C" void RequiemPlugins_OnScriptsLoad_NotRetail(void)
{
    Rp_Lock();
    int n = s_cbScriptsLoadCount;
    for (int i = 0; i < n; ++i) if (s_cbScriptsLoad[i]) s_cbScriptsLoad[i]();
    Rp_Unlock();
#if RP_X86_BRIDGE
    RequiemPluginsX86_Event_NotRetail(RPX_EVENT_SCRIPTS_LOAD, 0, 0);
#endif
}

extern "C" void RequiemPlugins_OnScriptsExecute_NotRetail(void)
{
    Rp_Lock();
    int n = s_cbScriptsExecuteCount;
    for (int i = 0; i < n; ++i) if (s_cbScriptsExecute[i]) s_cbScriptsExecute[i]();
    Rp_Unlock();
#if RP_X86_BRIDGE
    RequiemPluginsX86_Event_NotRetail(RPX_EVENT_SCRIPTS_EXECUTE, 0, 0);
#endif
}

extern "C" void RequiemPlugins_OnPlayerPreConnect_NotRetail(unsigned int clientNum)
{
    Rp_Lock();
    int n = s_cbPlayerPreConnectCount;
    for (int i = 0; i < n; ++i) if (s_cbPlayerPreConnect[i]) s_cbPlayerPreConnect[i](clientNum);
    Rp_Unlock();
#if RP_X86_BRIDGE
    RequiemPluginsX86_Event_NotRetail(RPX_EVENT_PLAYER_PRE_CONNECT, (int)clientNum, 0);
#endif
}

extern "C" void RequiemPlugins_OnPlayerConnect_NotRetail(unsigned int clientNum)
{
    Rp_Lock();
    int n = s_cbPlayerConnectCount;
    for (int i = 0; i < n; ++i) if (s_cbPlayerConnect[i]) s_cbPlayerConnect[i](clientNum);
    Rp_Unlock();
#if RP_X86_BRIDGE
    RequiemPluginsX86_Event_NotRetail(RPX_EVENT_PLAYER_CONNECT, (int)clientNum, 0);
#endif
}

extern "C" void RequiemPlugins_OnPlayerDisconnect_NotRetail(unsigned int clientNum)
{
    Rp_Lock();
    int n = s_cbPlayerDisconnectCount;
    for (int i = 0; i < n; ++i) if (s_cbPlayerDisconnect[i]) s_cbPlayerDisconnect[i](clientNum);
    Rp_Unlock();
#if RP_X86_BRIDGE
    RequiemPluginsX86_Event_NotRetail(RPX_EVENT_PLAYER_DISCONNECT, (int)clientNum, 0);
#endif
}

extern "C" int RequiemPlugins_GetGscFunction_NotRetail(char **pName, int *type, int *minArgs, int *maxArgs, void **fnOut)
{
    if (fnOut) *fnOut = 0;
    if (!pName || !*pName || !fnOut) return 0;
    Rp_Lock();
    for (int i = 0; i < s_gscFunctionCount; ++i)
    {
        if (Rp_EqualsCI(*pName, s_gscFunctions[i].name))
        {
            *pName = s_gscFunctions[i].name;
            if (type) *type = 0;
            if (minArgs) *minArgs = 0;
            if (maxArgs) *maxArgs = 0;
            *fnOut = s_gscFunctions[i].fn;
            Rp_Unlock();
            return 1;
        }
    }
    Rp_Unlock();
    return 0;
}

extern "C" int RequiemPlugins_GetGscMethod_NotRetail(char **pName, int *type, int *minArgs, int *maxArgs, void **fnOut)
{
    if (fnOut) *fnOut = 0;
    if (!pName || !*pName || !fnOut) return 0;
    Rp_Lock();
    for (int i = 0; i < s_gscMethodCount; ++i)
    {
        if (Rp_EqualsCI(*pName, s_gscMethods[i].name))
        {
            *pName = s_gscMethods[i].name;
            if (type) *type = 0;
            if (minArgs) *minArgs = 0;
            if (maxArgs) *maxArgs = 0;
            *fnOut = s_gscMethods[i].fn;
            Rp_Unlock();
            return 1;
        }
    }
    Rp_Unlock();
    return 0;
}

extern "C" int RequiemPlugins_ClientCommand_NotRetail(const char *name, int clientNum)
{
    if (!name || name[0] == 0 || !s_lockReady) return 0;
    rif::client_command::function_callback cb = 0;
    Rp_Lock();
    for (int i = 0; i < s_clientCommandCount; ++i)
    {
        if (Rp_EqualsCI(name, s_clientCommands[i].name))
        {
            cb = s_clientCommands[i].callback;
            break;
        }
    }
    Rp_Unlock();
    if (!cb) return 0;
    cb(clientNum);
    return 1;
}

// ---------------------------------------------------------------------------
// guest session: a client that joined a private listen host with the same
// plugin fingerprint runs the same plugin set the host runs, as in solo.
// ---------------------------------------------------------------------------
static int s_guestPending;
static volatile int s_guestActive;

extern "C" void RequiemPlugins_NoteLobbyHostPlug_NotRetail(int sameAsLocal)
{
    s_lobbyHostPlug = sameAsLocal ? 1 : 0;
}

extern "C" int RequiemPlugins_TakeLobbyHostPlug_NotRetail(void)
{
    int v = s_lobbyHostPlug;
    s_lobbyHostPlug = 0;
    return v;
}

extern "C" void RequiemPlugins_GuestNoteHost_NotRetail(int hostHasSamePlugins)
{
    s_guestPending = hostHasSamePlugins ? 1 : 0;
}

extern "C" int RequiemPlugins_GuestActive_NotRetail(void)
{
    return s_guestActive;
}

extern "C" void RequiemPlugins_OnGuestScriptsLoad_NotRetail(void)
{
    if (s_guestActive) RequiemPlugins_OnScriptsLoad_NotRetail();
}

extern "C" void RequiemPlugins_OnGuestScriptsExecute_NotRetail(void)
{
    if (s_guestActive) RequiemPlugins_OnScriptsExecute_NotRetail();
}

// state: 0 = menu or disconnected, 1 = connecting or loading, 2 = active guest (in game, not hosting)
extern "C" void RequiemPlugins_GuestFrame_NotRetail(int state)
{
    if (s_guestActive)
    {
        if (state == 0)
        {
            // Match ended or link dropped: same order as G_ShutdownGame.
            s_guestActive = 0;
            RequiemPlugins_OnGameShutdown_NotRetail(0);
            RequiemPlugins_EndSession_NotRetail();
            Com_Printf(0, (char *)"[plugins] guest session ended\n");
            return;
        }
        if (state == 2)
        {
            // A guest has no server frame: the game-thread scheduler runs here.
            Rp_RunScheduler(1);
#if RP_X86_BRIDGE
            RequiemPluginsX86_FrameGame_NotRetail();
#endif
        }
        return;
    }
    if (state == 0)
    {
        // s_lobbyHostPlug survives here: a player waiting in the host's lobby (menu, not
        // connected yet) keeps the rplug comparison until PartyConnect or the match start.
        s_guestPending = 0;
        return;
    }
    if (!s_guestPending || s_sessionActive) return;
    if (!RequiemPlugins_HostAllowed_NotRetail())
    {
        s_guestPending = 0;
        return;
    }
    s_guestPending = 0;
    int started = Rp_LoadSessionCore(1);
    if (started > 0)
    {
        s_guestActive = 1;
        Com_Printf(0, (char *)"[plugins] guest session: %d plugin(s) active with the host's plugin set\n", started);
        RequiemPlugins_OnGameInit_NotRetail(0, 0);
    }
    else
    {
        Com_Printf(0, (char *)"[plugins] guest session: no plugin started for the host's plugin set\n");
    }
}

// ---------------------------------------------------------------------------
// registration entry points for the x86 plugin host bridge
// ---------------------------------------------------------------------------
extern "C" int RequiemPlugins_BridgeAddGscFunction_NotRetail(const char *name, void *fn)
{
    if (!name || name[0] == 0 || !fn) return 0;
    Rp_Lock();
    for (int i = 0; i < s_gscFunctionCount; ++i)
    {
        if (Rp_EqualsCI(s_gscFunctions[i].name, name)) { Rp_Unlock(); return 0; }
    }
    if (s_gscFunctionCount >= RP_MAX_GSC_FUNCTIONS ||
        !Rp_Copy(s_gscFunctions[s_gscFunctionCount].name, RP_GSC_NAME_LEN, name))
    {
        Rp_Unlock();
        Com_PrintWarning(0, (char *)"[plugins] x86: cannot register GSC function '%s' (table full or name too long)\n", name);
        return 0;
    }
    s_gscFunctions[s_gscFunctionCount].fn = fn;
    ++s_gscFunctionCount;
    Rp_Unlock();
    return 1;
}

extern "C" int RequiemPlugins_BridgeAddGscMethod_NotRetail(const char *name, void *fn)
{
    if (!name || name[0] == 0 || !fn) return 0;
    Rp_Lock();
    for (int i = 0; i < s_gscMethodCount; ++i)
    {
        if (Rp_EqualsCI(s_gscMethods[i].name, name)) { Rp_Unlock(); return 0; }
    }
    if (s_gscMethodCount >= RP_MAX_GSC_METHODS ||
        !Rp_Copy(s_gscMethods[s_gscMethodCount].name, RP_GSC_NAME_LEN, name))
    {
        Rp_Unlock();
        Com_PrintWarning(0, (char *)"[plugins] x86: cannot register GSC method '%s' (table full or name too long)\n", name);
        return 0;
    }
    s_gscMethods[s_gscMethodCount].fn = fn;
    ++s_gscMethodCount;
    Rp_Unlock();
    return 1;
}

extern "C" int RequiemPlugins_BridgeAddClientCommand_NotRetail(const char *name, void *fn)
{
    if (!name || name[0] == 0 || !fn) return 0;
    Rp_Lock();
    for (int i = 0; i < s_clientCommandCount; ++i)
    {
        if (Rp_EqualsCI(s_clientCommands[i].name, name)) { Rp_Unlock(); return 0; }
    }
    if (s_clientCommandCount >= RP_MAX_CLIENT_COMMANDS ||
        !Rp_Copy(s_clientCommands[s_clientCommandCount].name, RP_GSC_NAME_LEN, name))
    {
        Rp_Unlock();
        Com_PrintWarning(0, (char *)"[plugins] x86: cannot register client command '%s' (table full or name too long)\n", name);
        return 0;
    }
    s_clientCommands[s_clientCommandCount].callback = (rif::client_command::function_callback)fn;
    ++s_clientCommandCount;
    Rp_Unlock();
    return 1;
}

#if defined(RP_X86_HELPER)
// ---------------------------------------------------------------------------
// entry points called by the helper main loop (rqm_plugin_host_x86.exe)
// ---------------------------------------------------------------------------
extern "C" int RpX86H_LoadSession(void)
{
    return Rp_LoadSessionCore(0);
}

extern "C" void RpX86H_Tick(int thread)
{
    Rp_RunScheduler(thread == 1 ? 1 : 0);
}

extern "C" void RpX86H_Event(int evt, int a, int b)
{
    switch (evt)
    {
    case RPX_EVENT_GAME_INIT: RequiemPlugins_OnGameInit_NotRetail(a, b); break;
    case RPX_EVENT_GAME_SHUTDOWN: RequiemPlugins_OnGameShutdown_NotRetail(a); break;
    case RPX_EVENT_SCRIPTS_LOAD: RequiemPlugins_OnScriptsLoad_NotRetail(); break;
    case RPX_EVENT_SCRIPTS_EXECUTE: RequiemPlugins_OnScriptsExecute_NotRetail(); break;
    case RPX_EVENT_PLAYER_PRE_CONNECT: RequiemPlugins_OnPlayerPreConnect_NotRetail((unsigned int)a); break;
    case RPX_EVENT_PLAYER_CONNECT: RequiemPlugins_OnPlayerConnect_NotRetail((unsigned int)a); break;
    case RPX_EVENT_PLAYER_DISCONNECT: RequiemPlugins_OnPlayerDisconnect_NotRetail((unsigned int)a); break;
    default: break;
    }
}

extern "C" void RpX86H_Invoke(int kind, int idx, int arg)
{
    if (idx < 0 || !s_lockReady) return;
    Rp_Lock();
    if (kind == RPX_INVOKE_FN && idx < s_gscFunctionCount)
    {
        rif::gsc::function_callback cb = 0;
        memcpy(&cb, &s_gscFunctions[idx].fn, sizeof(cb));
        Rp_Unlock();
        if (cb) cb();
        return;
    }
    if (kind == RPX_INVOKE_METHOD && idx < s_gscMethodCount)
    {
        rif::gsc::method_callback cb = 0;
        memcpy(&cb, &s_gscMethods[idx].fn, sizeof(cb));
        rsdk::types::entref ent;
        ent.entnum = (unsigned short)((unsigned int)arg & 0xffffu);
        ent.classnum = (unsigned short)(((unsigned int)arg >> 16) & 0xffffu);
        Rp_Unlock();
        if (cb) cb(ent);
        return;
    }
    if (kind == RPX_INVOKE_CMD && idx < s_clientCommandCount)
    {
        rif::client_command::function_callback cb = s_clientCommands[idx].callback;
        Rp_Unlock();
        if (cb) cb(arg);
        return;
    }
    Rp_Unlock();
}

extern "C" void RpX86H_Shutdown(void)
{
    RequiemPlugins_EndSession_NotRetail();
    RequiemPlugins_Shutdown_NotRetail();
}
#endif // RP_X86_HELPER

#endif // REQUIEM_PLUGINS_ENABLED
