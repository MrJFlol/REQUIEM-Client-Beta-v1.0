// ============================================================================
// NOT RETAIL: rqm_plugin_host_x86.exe -- the 32-bit plugin host helper.
//
// Built as a standalone 32-bit executable (tools/plugin-host-x86) from this
// file plus Engine/src/requiem_plugins_notretail.cpp with RP_X86_HELPER
// defined. The x64 client starts it when <install>\plugins holds x86 DLLs and
// talks to it over two named pipes (requiem_plugins_x86_protocol.h).
//
// The helper owns the 32-bit side of the plugin host: it loads the x86 DLLs,
// hands them the requiem::sdk v1 interface and runs their start/stop, dvar,
// game, script and player callbacks and their scheduler. Its loop is driven by
// the client: every request carries the ticks / events the client produced and
// the reply carries an outbox (log lines, GSC / client command registrations).
// ============================================================================

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>

#define RP_X86_HELPER 1
#include "requiem_plugins_x86_shim.h"
#include "requiem_plugins_x86_protocol.h"

// ---------------------------------------------------------------------------
// outbox: everything the x86 plugins said or registered during a request
// ---------------------------------------------------------------------------
#define RPXH_MAX_ENTRIES 4096

struct RpXEntry
{
    int kind;
    int level;
    unsigned int idx;
    char *text;
};

static RpXEntry s_outbox[RPXH_MAX_ENTRIES];
static int s_outboxCount;
static char s_pluginDir[600];
static HANDLE s_pipeIn;
static HANDLE s_pipeOut;
static unsigned char s_req[RPX_FRAME_MAX];
static char s_reply[RPX_FRAME_MAX];

static void OutAdd(int kind, int level, unsigned int idx, const char *text)
{
    RpXEntry *e;
    if (s_outboxCount >= RPXH_MAX_ENTRIES) return;
    e = &s_outbox[s_outboxCount++];
    e->kind = kind;
    e->level = level;
    e->idx = idx;
    e->text = 0;
    if (text)
    {
        size_t n = strlen(text);
        e->text = (char *)malloc(n + 1);
        if (e->text) memcpy(e->text, text, n + 1);
    }
}

static void OutClear(void)
{
    for (int i = 0; i < s_outboxCount; ++i)
    {
        if (s_outbox[i].text) free(s_outbox[i].text);
        s_outbox[i].text = 0;
    }
    s_outboxCount = 0;
}

extern "C" void RpX86H_Log(int level, const char *text)
{
    OutAdd(RPX_OUT_LOG, level, 0, text);
}

extern "C" void RpX86H_FormatLog(int level, const char *fmt, ...)
{
    char buf[RPX_LOG_MAX];
    va_list ap;
    size_t n;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 2] = 0;
    n = strlen(buf);
    if (n == 0 || buf[n - 1] != '\n')
    {
        buf[n++] = '\n';
        buf[n] = 0;
    }
    OutAdd(RPX_OUT_LOG, level, 0, buf);
}

extern "C" const char *RpX86H_PluginDir(void)
{
    return s_pluginDir;
}

extern "C" void RpX86H_NotifyGscFunction(int idx, const char *name)
{
    OutAdd(RPX_OUT_GSC_FN, 0, (unsigned int)idx, name);
}

extern "C" void RpX86H_NotifyGscMethod(int idx, const char *name)
{
    OutAdd(RPX_OUT_GSC_METHOD, 0, (unsigned int)idx, name);
}

extern "C" void RpX86H_NotifyClientCommand(int idx, const char *name)
{
    OutAdd(RPX_OUT_CLIENTCMD, 0, (unsigned int)idx, name);
}

// ---------------------------------------------------------------------------
// pipe I/O
// ---------------------------------------------------------------------------
static int ReadAll(HANDLE h, void *buf, unsigned int len)
{
    char *p = (char *)buf;
    while (len > 0)
    {
        DWORD got = 0;
        if (!ReadFile(h, p, len, &got, 0) || got == 0) return 0;
        p += got;
        len -= got;
    }
    return 1;
}

static int WriteAll(HANDLE h, const void *buf, unsigned int len)
{
    const char *p = (const char *)buf;
    while (len > 0)
    {
        DWORD written = 0;
        if (!WriteFile(h, p, len, &written, 0) || written == 0) return 0;
        p += written;
        len -= written;
    }
    return 1;
}

static HANDLE OpenPipe(const char *name, DWORD access)
{
    for (int i = 0; i < 200; ++i)
    {
        HANDLE h = CreateFileA(name, access, 0, 0, OPEN_EXISTING, 0, 0);
        if (h != INVALID_HANDLE_VALUE) return h;
        Sleep(10);
    }
    return INVALID_HANDLE_VALUE;
}

// ---------------------------------------------------------------------------
// reply builder
// ---------------------------------------------------------------------------
static unsigned int s_replyLen;

static void RepU8(unsigned int v)
{
    if (s_replyLen < sizeof(s_reply)) s_reply[s_replyLen++] = (char)(v & 0xff);
}

static void RepU16(unsigned int v)
{
    RepU8(v);
    RepU8(v >> 8);
}

static void RepU32(unsigned int v)
{
    RepU8(v);
    RepU8(v >> 8);
    RepU8(v >> 16);
    RepU8(v >> 24);
}

static void RepBytes(const char *data, unsigned int len)
{
    if (s_replyLen + len > sizeof(s_reply)) len = (unsigned int)sizeof(s_reply) - s_replyLen;
    memcpy(s_reply + s_replyLen, data, len);
    s_replyLen += len;
}

static int SendReply(unsigned int status, unsigned int started)
{
    s_replyLen = 4;
    RepU32(status);
    RepU32(started);
    RepU32((unsigned int)s_outboxCount);
    for (int i = 0; i < s_outboxCount; ++i)
    {
        const RpXEntry *e = &s_outbox[i];
        unsigned int n = e->text ? (unsigned int)strlen(e->text) : 0;
        if (n > RPX_LOG_MAX) n = RPX_LOG_MAX;
        RepU8((unsigned int)e->kind);
        if (e->kind == RPX_OUT_LOG) RepU8((unsigned int)e->level);
        else RepU32(e->idx);
        RepU16(n);
        if (n) RepBytes(e->text, n);
    }
    s_reply[0] = (char)((s_replyLen - 4) & 0xff);
    s_reply[1] = (char)(((s_replyLen - 4) >> 8) & 0xff);
    s_reply[2] = (char)(((s_replyLen - 4) >> 16) & 0xff);
    s_reply[3] = (char)(((s_replyLen - 4) >> 24) & 0xff);
    return WriteAll(s_pipeOut, s_reply, s_replyLen);
}

// ---------------------------------------------------------------------------
// request parsing
// ---------------------------------------------------------------------------
static unsigned int s_pos;
static unsigned int s_len;

static unsigned int ReqU8(void)
{
    if (s_pos >= s_len) return 0;
    return s_req[s_pos++];
}

static unsigned int ReqU32(void)
{
    unsigned int v = 0;
    if (s_pos + 4 <= s_len)
        v = (unsigned int)s_req[s_pos] | ((unsigned int)s_req[s_pos + 1] << 8) |
            ((unsigned int)s_req[s_pos + 2] << 16) | ((unsigned int)s_req[s_pos + 3] << 24);
    s_pos += 4;
    return v;
}

int main(int argc, char **argv)
{
    int done = 0;

    if (argc < 3) return 2;
    s_pipeIn = OpenPipe(argv[1], GENERIC_READ);    // helper reads requests from the client's outbound pipe
    s_pipeOut = OpenPipe(argv[2], GENERIC_WRITE);  // helper writes replies to the client's inbound pipe
    if (s_pipeIn == INVALID_HANDLE_VALUE || s_pipeOut == INVALID_HANDLE_VALUE) return 3;

    while (!done)
    {
        unsigned char hdr[4];
        unsigned int len;
        unsigned int type;
        unsigned int status = 0;
        unsigned int started = 0;

        if (!ReadAll(s_pipeIn, hdr, 4)) break;
        len = (unsigned int)hdr[0] | ((unsigned int)hdr[1] << 8) | ((unsigned int)hdr[2] << 16) | ((unsigned int)hdr[3] << 24);
        if (len < 2 || len > sizeof(s_req)) break;
        if (!ReadAll(s_pipeIn, s_req, len)) break;
        s_pos = 0;
        s_len = len;
        type = ReqU8() | (ReqU8() << 8);
        switch (type)
        {
        case RPX_REQ_LOAD:
        {
            unsigned int n = ReqU8() | (ReqU8() << 8);
            unsigned int copy = n;
            if (copy > sizeof(s_pluginDir) - 1) copy = (unsigned int)sizeof(s_pluginDir) - 1;
            if (s_pos + copy <= s_len)
            {
                memcpy(s_pluginDir, s_req + s_pos, copy);
                s_pluginDir[copy] = 0;
            }
            else
            {
                s_pluginDir[0] = 0;
            }
            started = (unsigned int)RpX86H_LoadSession();
            status = started > 0 ? 0 : 4;
            break;
        }
        case RPX_REQ_TICK:
        {
            unsigned int thread = ReqU32();
            RpX86H_Tick(thread == 1 ? 1 : 0);
            break;
        }
        case RPX_REQ_EVENT:
        {
            unsigned int evt = ReqU32();
            int a = (int)ReqU32();
            int b = (int)ReqU32();
            RpX86H_Event((int)evt, a, b);
            break;
        }
        case RPX_REQ_INVOKE:
        {
            unsigned int kind = ReqU32();
            unsigned int idx = ReqU32();
            int arg = (int)ReqU32();
            RpX86H_Invoke((int)kind, (int)idx, arg);
            break;
        }
        case RPX_REQ_SHUTDOWN:
        {
            RpX86H_Shutdown();
            done = 1;
            break;
        }
        default:
            status = 1;
            break;
        }
        if (!SendReply(status, started)) break;
        OutClear();
    }
    OutClear();
    if (s_pipeIn != INVALID_HANDLE_VALUE) CloseHandle(s_pipeIn);
    if (s_pipeOut != INVALID_HANDLE_VALUE) CloseHandle(s_pipeOut);
    return 0;
}
