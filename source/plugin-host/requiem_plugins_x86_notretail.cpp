// ============================================================================
// NOT RETAIL: x86 plugin host bridge (x64 client side).
//
// The x64 client cannot load 32-bit DLLs. When <install>\plugins also holds
// x86 DLLs, the plugin host starts rqm_plugin_host_x86.exe (same folder as the
// client), a 32-bit copy of the plugin host that loads those DLLs and owns
// their SDK interface. The client talks to it over two named pipes with a
// request/reply protocol (requiem_plugins_x86_protocol.h):
//
//   - every request carries the ticks / events the client produces (main and
//     game frames, game init/shutdown, scripts load/execute, player events);
//   - the reply carries an outbox: log lines and the GSC function/method and
//     client command names the x86 plugins registered.
//
// The bridge turns each registered name into a small x64 stub (per-entry code:
// token in ECX, optional second argument moved from ECX to EDX, jump to
// RpX86_Dispatch_NotRetail) and registers it in the host tables; a GSC or
// client-command call then travels back to the helper as an INVOKE request,
// which runs the plugin callback on its side and returns its outbox.
// ============================================================================

#include "requiem_plugins_notretail.h"

#if REQUIEM_PLUGINS_ENABLED && !defined(RP_X86_HELPER) && defined(T6_X64)

#include "requiem_plugins_x86_protocol.h"

// Win32 entry points and constants the recovered prelude does not declare.
extern "C" {
__declspec(dllimport) HANDLE __stdcall CreateNamedPipeA(LPCSTR__alt1 lpName, DWORD dwOpenMode, DWORD dwPipeMode,
                                                         DWORD nMaxInstances, DWORD nOutBufferSize, DWORD nInBufferSize,
                                                         DWORD nDefaultTimeOut, LPSECURITY_ATTRIBUTES__alt1 lpSecurityAttributes);
__declspec(dllimport) BOOL __stdcall ConnectNamedPipe(HANDLE hNamedPipe, LPOVERLAPPED__alt1 lpOverlapped);
__declspec(dllimport) BOOL __stdcall FlushInstructionCache(HANDLE hProcess, LPCVOID lpBaseAddress, SIZE_T dwSize);
__declspec(dllimport) BOOL __stdcall GetOverlappedResult(HANDLE hFile, LPOVERLAPPED__alt1 lpOverlapped,
                                                         LPDWORD__alt1 lpNumberOfBytesTransferred, BOOL bWait);
__declspec(dllimport) BOOL __stdcall CancelIoEx(HANDLE hFile, LPOVERLAPPED__alt1 lpOverlapped);
__declspec(dllimport) BOOL __stdcall GetExitCodeProcess(HANDLE hProcess, LPDWORD__alt1 lpExitCode);
}

#define RPX_PIPE_OUTBOUND 0x00000002u
#define RPX_PIPE_INBOUND 0x00000001u
#define RPX_FILE_FLAG_OVERLAPPED 0x40000000u
#define RPX_CREATE_NO_WINDOW 0x08000000u
#define RPX_MEM_COMMIT 0x00001000u
#define RPX_MEM_RESERVE 0x00002000u
#define RPX_PAGE_EXECUTE_READWRITE 0x00000040u
#define RPX_INVALID_FILE_ATTRIBUTES 0xFFFFFFFFu
#define RPX_ERROR_PIPE_CONNECTED 535u
#define RPX_ERROR_IO_PENDING 997u
#define RPX_WAIT_OBJECT_0 0u
#define RPX_CONNECT_TIMEOUT_MS 5000u
#define RPX_IO_TIMEOUT_MS 30000u
#define RPX_STUB_PAGE_SIZE 0x10000
#define RPX_STUB_STRIDE 32
#define RPX_INVALID_HANDLE ((HANDLE)(intptr_t)-1)

static HANDLE s_pipeToHelper;
static HANDLE s_pipeFromHelper;
static HANDLE s_helperProcess;
static unsigned int s_connectStage;   // diagnostic of the last failed pipe connect (0 = ok)
static unsigned int s_connectErr;     // error code / wait result of that failure
static int s_bridgeActive;
static int s_bridgeLoaded;
static int s_rpcLockReady;
static struct _RTL_CRITICAL_SECTION__alt1 s_rpcLock;
static void *s_stubPage;
static int s_stubUsed;
static char s_send[RPX_FRAME_MAX];
static char s_recv[RPX_FRAME_MAX];
static char s_req[4096];
static unsigned int s_reqLen;

extern "C" void RpX86_Dispatch_NotRetail(int token, int arg);

// ---------------------------------------------------------------------------
// small helpers
// ---------------------------------------------------------------------------
static void RpX_Lock(void)
{
    if (!s_rpcLockReady)
    {
        InitializeCriticalSection((LPCRITICAL_SECTION__alt1)&s_rpcLock);
        s_rpcLockReady = 1;
    }
    EnterCriticalSection((LPCRITICAL_SECTION__alt1)&s_rpcLock);
}

static void RpX_Unlock(void)
{
    LeaveCriticalSection((LPCRITICAL_SECTION__alt1)&s_rpcLock);
}

static int RpX_Copy(char *dst, int cap, const char *src)
{
    int i = 0;
    if (!src) src = "";
    while (src[i] && i < cap - 1) { dst[i] = src[i]; ++i; }
    dst[i] = 0;
    return src[i] == 0;
}

static void RpX_ReqStart(unsigned short type)
{
    s_reqLen = 4;   // room for the frame length
    s_req[s_reqLen++] = (char)(type & 0xff);
    s_req[s_reqLen++] = (char)((type >> 8) & 0xff);
}

static void RpX_PutU32(unsigned int v)
{
    s_req[s_reqLen++] = (char)(v & 0xff);
    s_req[s_reqLen++] = (char)((v >> 8) & 0xff);
    s_req[s_reqLen++] = (char)((v >> 16) & 0xff);
    s_req[s_reqLen++] = (char)((v >> 24) & 0xff);
}

static void RpX_PutStr(const char *text)
{
    unsigned int n = 0;
    if (!text) text = "";
    while (text[n]) ++n;
    if (s_reqLen + 2 + n > (unsigned int)sizeof(s_req) - 1) n = (unsigned int)sizeof(s_req) - 1 - s_reqLen - 2;
    s_req[s_reqLen++] = (char)(n & 0xff);
    s_req[s_reqLen++] = (char)((n >> 8) & 0xff);
    for (unsigned int i = 0; i < n; ++i) s_req[s_reqLen++] = text[i];
}

// Overlapped slots. The kernel owns an OVERLAPPED until its I/O completes, even
// after a cancel that did not finish, so a stuck slot is abandoned (its memory
// and event stay valid) instead of pointing at a dead stack frame.
#define RPX_OV_SLOTS 16
static struct _OVERLAPPED s_ovPool[RPX_OV_SLOTS];
static int s_ovBusy[RPX_OV_SLOTS];

static int RpX_OvAcquire(HANDLE *evOut)
{
    for (int i = 0; i < RPX_OV_SLOTS; ++i)
    {
        HANDLE ev;
        if (s_ovBusy[i]) continue;
        ev = CreateEventA((LPSECURITY_ATTRIBUTES__alt1)0, 1, 0, (LPCSTR__alt1)0);
        if (!ev) return -1;
        memset((uchar *)&s_ovPool[i], 0, sizeof(s_ovPool[i]));
        s_ovPool[i].hEvent = ev;
        s_ovBusy[i] = 1;
        *evOut = ev;
        return i;
    }
    return -1;
}

static void RpX_OvRelease(int slot)
{
    if (slot < 0 || slot >= RPX_OV_SLOTS) return;
    if (s_ovPool[slot].hEvent) CloseHandle(s_ovPool[slot].hEvent);
    s_ovPool[slot].hEvent = 0;
    s_ovBusy[slot] = 0;
}

// Ask the kernel to cancel a pending overlapped call and wait a short, bounded
// time for it to finish. Returns 1 when the slot may be released.
static int RpX_OvCancel(int slot, HANDLE h)
{
    if (slot < 0 || slot >= RPX_OV_SLOTS) return 0;
    CancelIoEx(h, (LPOVERLAPPED__alt1)&s_ovPool[slot]);
    return WaitForSingleObject(s_ovPool[slot].hEvent, 1500) == RPX_WAIT_OBJECT_0;
}

// Overlapped write/read with a timeout. The pipes are created with
// FILE_FLAG_OVERLAPPED, so a stuck or dead helper can never freeze the game
// thread: the wait expires, the pending I/O is cancelled and reaped with a
// bounded wait, and the pipe handles are closed when the helper is dropped.
static int RpX_Transfer(int write, HANDLE h, void *data, unsigned int len)
{
    char *p = (char *)data;
    while (len > 0)
    {
        DWORD done = 0;
        HANDLE ev;
        int slot = RpX_OvAcquire(&ev);
        int ok;
        if (slot < 0) return 0;
        if (write)
            ok = WriteFile(h, (LPCVOID)p, (DWORD)len, (LPDWORD__alt1)&done, (LPOVERLAPPED__alt1)&s_ovPool[slot]) ? 1 : 0;
        else
            ok = ReadFile(h, (LPVOID)p, (DWORD)len, (LPDWORD__alt1)&done, (LPOVERLAPPED__alt1)&s_ovPool[slot]) ? 1 : 0;
        if (!ok)
        {
            DWORD err = GetLastError();
            // The recovered runtime does not keep the last error across the overlapped
            // call (GetLastError reads 0). With err == 0 the OVERLAPPED status tells the
            // outcome: FALSE means still pending (or failed with an error status); TRUE
            // means the kernel already finished it (bytes in done; a zeroed, untouched
            // OVERLAPPED reads as completed with 0 bytes and fails below).
            if (err == RPX_ERROR_IO_PENDING ||
                (err == 0 && !GetOverlappedResult(h, (LPOVERLAPPED__alt1)&s_ovPool[slot], (LPDWORD__alt1)&done, 0)))
            {
                if (WaitForSingleObject(ev, (DWORD)RPX_IO_TIMEOUT_MS) == RPX_WAIT_OBJECT_0)
                {
                    ok = GetOverlappedResult(h, (LPOVERLAPPED__alt1)&s_ovPool[slot], (LPDWORD__alt1)&done, 0) ? 1 : 0;
                    RpX_OvRelease(slot);
                }
                else
                {
                    if (RpX_OvCancel(slot, h)) RpX_OvRelease(slot);
                    ok = 0;
                }
            }
            else if (err == 0)
            {
                ok = 1;   // completed between the call and the status check
                RpX_OvRelease(slot);
            }
            else
            {
                RpX_OvRelease(slot);
                ok = 0;
            }
        }
        else
        {
            RpX_OvRelease(slot);
        }
        if (!ok || done == 0) return 0;
        p += done;
        len -= done;
    }
    return 1;
}

static int RpX_WriteAll(HANDLE h, const void *data, unsigned int len)
{
    return RpX_Transfer(1, h, (void *)data, len);
}

static int RpX_ReadAll(HANDLE h, void *data, unsigned int len)
{
    return RpX_Transfer(0, h, data, len);
}

// ---------------------------------------------------------------------------
// x64 entry stubs for the names registered by the x86 plugins
// ---------------------------------------------------------------------------
static void *RpX_MakeStub(int kind, int index)
{
    unsigned char *p;
    unsigned char *q;
    int token = ((kind & 0xff) << 16) | (index & 0xffff);
    unsigned long long target = (unsigned long long)(void *)&RpX86_Dispatch_NotRetail;

    if (!s_stubPage)
    {
        s_stubPage = VirtualAlloc((LPVOID)0, RPX_STUB_PAGE_SIZE, RPX_MEM_COMMIT | RPX_MEM_RESERVE, RPX_PAGE_EXECUTE_READWRITE);
        s_stubUsed = 0;
        if (!s_stubPage) return (void *)0;
    }
    if (s_stubUsed + RPX_STUB_STRIDE > RPX_STUB_PAGE_SIZE) return (void *)0;
    p = (unsigned char *)s_stubPage + s_stubUsed;
    q = p;
    if (kind != 0)
    {
        // mov edx, ecx: keep the second argument (entref / client number) while
        // the token takes ECX as the first argument.
        *q++ = 0x89;
        *q++ = 0xCA;
    }
    *q++ = 0xB9;   // mov ecx, token
    *(unsigned int *)q = (unsigned int)token;
    q += 4;
    *q++ = 0x48;   // mov rax, target
    *q++ = 0xB8;
    *(unsigned long long *)q = target;
    q += 8;
    *q++ = 0xFF;   // jmp rax
    *q++ = 0xE0;
    s_stubUsed += RPX_STUB_STRIDE;
    FlushInstructionCache(GetCurrentProcess(), (LPCVOID)p, (DWORD)RPX_STUB_STRIDE);
    return (void *)p;
}

// ---------------------------------------------------------------------------
// reply (outbox) handling
// ---------------------------------------------------------------------------
static unsigned int RpX_GetU32(const unsigned char **pp, const unsigned char *end)
{
    const unsigned char *p = *pp;
    unsigned int v = 0;
    if (p + 4 > end) { *pp = end; return 0; }
    v = (unsigned int)p[0] | ((unsigned int)p[1] << 8) | ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
    *pp = p + 4;
    return v;
}

static unsigned int RpX_GetU16(const unsigned char **pp, const unsigned char *end)
{
    const unsigned char *p = *pp;
    unsigned int v = 0;
    if (p + 2 > end) { *pp = end; return 0; }
    v = (unsigned int)p[0] | ((unsigned int)p[1] << 8);
    *pp = p + 2;
    return v;
}

static void RpX_ApplyReply(const char *buf, unsigned int len, int *startedOut)
{
    const unsigned char *p = (const unsigned char *)buf;
    const unsigned char *end = p + len;
    unsigned int status;
    unsigned int started;
    unsigned int count;
    static char text[RPX_LOG_MAX + 1];
    static char name[128];

    if (len < 12) return;
    status = RpX_GetU32(&p, end);
    started = RpX_GetU32(&p, end);
    count = RpX_GetU32(&p, end);
    (void)status;
    if (startedOut) *startedOut = (int)started;
    for (unsigned int i = 0; i < count; ++i)
    {
        unsigned int kind;
        if (p >= end) break;
        kind = *p++;
        if (kind == RPX_OUT_LOG)
        {
            unsigned int level;
            unsigned int n;
            unsigned int copy;
            if (p + 1 > end) break;
            level = *p++;
            n = RpX_GetU16(&p, end);
            if (p + n > end) break;
            copy = n > RPX_LOG_MAX ? RPX_LOG_MAX : n;
            for (unsigned int k = 0; k < copy; ++k) text[k] = (char)p[k];
            text[copy] = 0;
            p += n;
            RequiemPlugins_EmitLine_NotRetail((int)level, text);
        }
        else if (kind == RPX_OUT_GSC_FN || kind == RPX_OUT_GSC_METHOD || kind == RPX_OUT_CLIENTCMD)
        {
            unsigned int index;
            unsigned int n;
            unsigned int copy;
            void *stub;
            int stubKind = (int)kind - (int)RPX_OUT_GSC_FN;   // 0 function, 1 method, 2 client command
            index = RpX_GetU32(&p, end);
            n = RpX_GetU16(&p, end);
            if (p + n > end) break;
            copy = n > sizeof(name) - 1 ? (unsigned int)sizeof(name) - 1 : n;
            for (unsigned int k = 0; k < copy; ++k) name[k] = (char)p[k];
            name[copy] = 0;
            p += n;
            stub = RpX_MakeStub(stubKind, (int)index);
            if (!stub) continue;
            if (kind == RPX_OUT_GSC_FN) RequiemPlugins_BridgeAddGscFunction_NotRetail(name, stub);
            else if (kind == RPX_OUT_GSC_METHOD) RequiemPlugins_BridgeAddGscMethod_NotRetail(name, stub);
            else RequiemPlugins_BridgeAddClientCommand_NotRetail(name, stub);
        }
        else
        {
            break;
        }
    }
}

// Sends s_req and waits for the reply. Caller holds the RPC lock.
static int RpX_Exchange(int *startedOut)
{
    unsigned int rlen = 0;
    unsigned int reqPayload = s_reqLen - 4;
    s_send[0] = (char)(reqPayload & 0xff);
    s_send[1] = (char)((reqPayload >> 8) & 0xff);
    s_send[2] = (char)((reqPayload >> 16) & 0xff);
    s_send[3] = (char)((reqPayload >> 24) & 0xff);
    for (unsigned int i = 4; i < s_reqLen; ++i) s_send[i] = s_req[i];
    if (!RpX_WriteAll(s_pipeToHelper, s_send, s_reqLen)) return 0;
    if (!RpX_ReadAll(s_pipeFromHelper, &rlen, 4)) return 0;
    if (rlen > RPX_FRAME_MAX) return 0;
    if (rlen > 0 && !RpX_ReadAll(s_pipeFromHelper, s_recv, rlen)) return 0;
    RpX_ApplyReply(s_recv, rlen, startedOut);
    return 1;
}

// Drops the helper connection (after a pipe error or at session end).
static void RpX_DropHelper(void)
{
    s_bridgeActive = 0;
    if (s_helperProcess)
    {
        WaitForSingleObject(s_helperProcess, 2000);
        TerminateProcess(s_helperProcess, 0);
        CloseHandle(s_helperProcess);
        s_helperProcess = 0;
    }
    if (s_pipeToHelper)
    {
        CloseHandle(s_pipeToHelper);
        s_pipeToHelper = 0;
    }
    if (s_pipeFromHelper)
    {
        CloseHandle(s_pipeFromHelper);
        s_pipeFromHelper = 0;
    }
    s_bridgeLoaded = 0;
}

static void RpX_SimpleRequest(unsigned int type, unsigned int w1, unsigned int w2, unsigned int w3)
{
    int ok;
    if (!s_bridgeActive) return;
    RpX_Lock();
    if (s_bridgeActive)
    {
        RpX_ReqStart((unsigned short)type);
        RpX_PutU32(w1);
        RpX_PutU32(w2);
        RpX_PutU32(w3);
        ok = RpX_Exchange(0);
        if (!ok)
            RpX_DropHelper();
    }
    RpX_Unlock();
}

// ---------------------------------------------------------------------------
// entry points used by the plugin host
// ---------------------------------------------------------------------------
extern "C" void RpX86_Dispatch_NotRetail(int token, int arg)
{
    unsigned int kind = ((unsigned int)token >> 16) & 0xffu;
    unsigned int index = (unsigned int)token & 0xffffu;
    int ok;
    if (!s_bridgeActive) return;
    RpX_Lock();
    if (s_bridgeActive)
    {
        RpX_ReqStart(RPX_REQ_INVOKE);
        RpX_PutU32(kind);
        RpX_PutU32(index);
        RpX_PutU32((unsigned int)arg);
        ok = RpX_Exchange(0);
        if (!ok) RpX_DropHelper();
    }
    RpX_Unlock();
}

// Post an overlapped ConnectNamedPipe and return at once; the waits happen after the
// helper process is created. A client that connects BEFORE ConnectNamedPipe makes the
// call fail with ERROR_PIPE_CONNECTED without signalling the event, and the recovered
// runtime does not expose the last error reliably, so posting both connects before
// the helper starts is the only order that does not depend on the error code.
// Returns 1 with *slotOut = slot to wait on (-1 when already connected), 0 on error.
static int RpX_PostConnect(HANDLE pipe, int *slotOut)
{
    HANDLE ev;
    int slot;
    s_connectStage = 0;
    s_connectErr = 0;
    *slotOut = -1;
    slot = RpX_OvAcquire(&ev);
    if (slot < 0) { s_connectStage = 1; return 0; }
    if (ConnectNamedPipe(pipe, (LPOVERLAPPED__alt1)&s_ovPool[slot]))
    {
        RpX_OvRelease(slot);
        return 1;
    }
    *slotOut = slot;
    return 1;
}

// Wait for a posted connect to complete. Releases the slot (or abandons it when the
// cancel after a timeout does not finish in time).
static int RpX_WaitConnect(HANDLE pipe, int slot, int timeoutMs)
{
    DWORD w, dummy = 0;
    int ok;
    if (slot < 0) return 1;
    w = WaitForSingleObject(s_ovPool[slot].hEvent, (DWORD)timeoutMs);
    if (w == RPX_WAIT_OBJECT_0)
    {
        ok = GetOverlappedResult(pipe, (LPOVERLAPPED__alt1)&s_ovPool[slot], (LPDWORD__alt1)&dummy, 0) ? 1 : 0;
        if (!ok) { s_connectStage = 4; s_connectErr = GetLastError(); }
        RpX_OvRelease(slot);
        return ok;
    }
    s_connectStage = 3;
    s_connectErr = w;
    if (RpX_OvCancel(slot, pipe)) RpX_OvRelease(slot);
    return 0;
}

static void RpX_AbortConnect(HANDLE pipe, int slot)
{
    if (slot < 0) return;
    if (RpX_OvCancel(slot, pipe)) RpX_OvRelease(slot);
}

static void RpX_InstallPathJoin(char *out, int cap, const char *sub)
{
    const char *install = Sys_DefaultInstallPath();
    int n;
    if (!install) install = "";
    n = 0;
    while (install[n]) ++n;
    if (n > 0 && (install[n - 1] == '\\' || install[n - 1] == '/'))
        _snprintf(out, (uint)cap, (char *)"%s%s", install, sub);
    else
        _snprintf(out, (uint)cap, (char *)"%s\\%s", install, sub);
    out[cap - 1] = 0;
}

extern "C" int RequiemPluginsX86_StartSession_NotRetail(const char *pluginDir)
{
    char helperPath[620];
    char cmd[1400];
    char pipeIn[128];
    char pipeOut[128];
    HANDLE inW;
    HANDLE outR;
    struct _STARTUPINFOA si;
    struct _PROCESS_INFORMATION pi;
    unsigned int pid;
    unsigned int tick;
    int started = 0;
    int ok;

    if (!pluginDir || !pluginDir[0]) return 0;
    RpX_Lock();
    if (s_bridgeActive)
    {
        int n = s_bridgeLoaded;
        RpX_Unlock();
        return n;
    }
    RpX_InstallPathJoin(helperPath, (int)sizeof(helperPath), "rqm_plugin_host_x86.exe");
    if (GetFileAttributesA((LPCSTR__alt1)helperPath) == (DWORD)RPX_INVALID_FILE_ATTRIBUTES)
    {
        RpX_Unlock();
        Com_Printf(0, (char *)"[plugins] x86 plugin host helper (rqm_plugin_host_x86.exe) not found; x86 DLLs are skipped\n");
        return 0;
    }
    pid = (unsigned int)GetCurrentProcessId();
    tick = (unsigned int)GetTickCount();
    _snprintf(pipeIn, (uint)sizeof(pipeIn), (char *)"\\\\.\\pipe\\rqm_x86plug_%u_%u_in", pid, tick);
    _snprintf(pipeOut, (uint)sizeof(pipeOut), (char *)"\\\\.\\pipe\\rqm_x86plug_%u_%u_out", pid, tick);
    inW = CreateNamedPipeA((LPCSTR__alt1)pipeIn, RPX_PIPE_OUTBOUND | RPX_FILE_FLAG_OVERLAPPED, 0, 1, 65536, 65536, 0, (LPSECURITY_ATTRIBUTES__alt1)0);
    outR = CreateNamedPipeA((LPCSTR__alt1)pipeOut, RPX_PIPE_INBOUND | RPX_FILE_FLAG_OVERLAPPED, 0, 1, 65536, 65536, 0, (LPSECURITY_ATTRIBUTES__alt1)0);
    if (inW == RPX_INVALID_HANDLE || inW == 0 || outR == RPX_INVALID_HANDLE || outR == 0)
    {
        if (inW != RPX_INVALID_HANDLE && inW != 0) CloseHandle(inW);
        if (outR != RPX_INVALID_HANDLE && outR != 0) CloseHandle(outR);
        RpX_Unlock();
        Com_Printf(0, (char *)"[plugins] x86 plugin host: could not create the local pipes; x86 DLLs are skipped\n");
        return 0;
    }
    _snprintf(cmd, (uint)sizeof(cmd), (char *)"\"%s\" %s %s", helperPath, pipeIn, pipeOut);
    cmd[sizeof(cmd) - 1] = 0;
    {
        int slotIn = -1;
        int slotOut = -1;
        int cin = RpX_PostConnect(inW, &slotIn);
        unsigned int inStage = s_connectStage;
        unsigned int inErr = s_connectErr;
        int cout = cin ? RpX_PostConnect(outR, &slotOut) : 0;
        unsigned int outStage = s_connectStage;
        unsigned int outErr = s_connectErr;
        int spawned = 0;
        memset((uchar *)&si, 0, sizeof(si));
        si.cb = (ulong)sizeof(si);
        memset((uchar *)&pi, 0, sizeof(pi));
        if (cin && cout)
        {
            spawned = CreateProcessA((LPCSTR__alt1)helperPath, (LPSTR__alt1)cmd, (LPSECURITY_ATTRIBUTES__alt1)0,
                                     (LPSECURITY_ATTRIBUTES__alt1)0, 0, RPX_CREATE_NO_WINDOW, (LPVOID)0, (LPCSTR__alt1)0,
                                     (LPSTARTUPINFOA__alt1)&si, (LPPROCESS_INFORMATION__alt1)&pi) ? 1 : 0;
        }
        if (!spawned)
        {
            RpX_AbortConnect(inW, slotIn);
            RpX_AbortConnect(outR, slotOut);
            CloseHandle(inW);
            CloseHandle(outR);
            RpX_Unlock();
            Com_Printf(0, (char *)"[plugins] x86 plugin host: could not start rqm_plugin_host_x86.exe; x86 DLLs are skipped\n");
            return 0;
        }
        s_pipeToHelper = inW;
        s_pipeFromHelper = outR;
        s_helperProcess = pi.hProcess;
        if (pi.hThread) CloseHandle(pi.hThread);
        cin = RpX_WaitConnect(inW, slotIn, (int)RPX_CONNECT_TIMEOUT_MS);
        if (cin)
        {
            cout = RpX_WaitConnect(outR, slotOut, (int)RPX_CONNECT_TIMEOUT_MS);
            if (!cout) { outStage = s_connectStage; outErr = s_connectErr; }
        }
        else
        {
            cout = 0;
            inStage = s_connectStage;
            inErr = s_connectErr;
            RpX_AbortConnect(outR, slotOut);
        }
        if (!cin || !cout)
        {
            DWORD exitCode = 0;
            GetExitCodeProcess(s_helperProcess, (LPDWORD__alt1)&exitCode);
            Com_Printf(0, (char *)"[plugins] x86 plugin host: rqm_plugin_host_x86.exe did not connect (in=%d stage=%u err=%u, out=%d stage=%u err=%u, exit %u, pid %u); x86 DLLs are skipped\n",
                       cin, inStage, inErr, cout, outStage, outErr, (unsigned)exitCode, (unsigned)pi.dwProcessId);
            RpX_DropHelper();
            RpX_Unlock();
            return 0;
        }
    }
    RpX_ReqStart(RPX_REQ_LOAD);
    RpX_PutStr(pluginDir);
    ok = RpX_Exchange(&started);
    if (!ok || started <= 0)
    {
        RpX_DropHelper();
        RpX_Unlock();
        return 0;
    }
    s_bridgeActive = 1;
    s_bridgeLoaded = started;
    if (s_bridgeActive)
        Com_Printf(0, (char *)"[plugins] x86 plugin host: %d plugin(s) active in rqm_plugin_host_x86.exe\n", started);
    RpX_Unlock();
    return started;
}

extern "C" void RequiemPluginsX86_EndSession_NotRetail(void)
{
    int ok = 1;
    if (!s_rpcLockReady) return;
    RpX_Lock();
    if (s_bridgeActive)
    {
        RpX_ReqStart(RPX_REQ_SHUTDOWN);
        ok = RpX_Exchange(0);
    }
    (void)ok;
    RpX_DropHelper();
    RpX_Unlock();
}

extern "C" void RequiemPluginsX86_FrameMain_NotRetail(void)
{
    if (s_bridgeActive) RpX_SimpleRequest(RPX_REQ_TICK, 0, 0, 0);
}

extern "C" void RequiemPluginsX86_FrameGame_NotRetail(void)
{
    if (s_bridgeActive) RpX_SimpleRequest(RPX_REQ_TICK, 1, 0, 0);
}

extern "C" void RequiemPluginsX86_Event_NotRetail(int event, int a, int b)
{
    if (s_bridgeActive) RpX_SimpleRequest(RPX_REQ_EVENT, (unsigned int)event, (unsigned int)a, (unsigned int)b);
}

#endif // REQUIEM_PLUGINS_ENABLED && !RP_X86_HELPER && T6_X64
