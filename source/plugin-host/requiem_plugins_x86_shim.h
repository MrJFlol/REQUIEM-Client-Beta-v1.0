#pragma once

// NOT RETAIL: engine shim for rqm_plugin_host_x86.exe.
//
// The helper compiles Engine/src/requiem_plugins_notretail.cpp with
// RP_X86_HELPER defined and no engine dependency: this header supplies the few
// engine types and print helpers that file uses, routed to the helper's outbox
// (the x64 client prints them and applies the registrations when it reads the
// reply).

#if defined(RP_X86_HELPER)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char uchar;
typedef unsigned int uint;
typedef unsigned long ulong;
typedef HMODULE HMODULE__alt1;
typedef LPCSTR LPCSTR__alt1;
struct _RTL_CRITICAL_SECTION__alt1 { CRITICAL_SECTION cs; };
typedef LPCRITICAL_SECTION LPCRITICAL_SECTION__alt1;
typedef _WIN32_FIND_DATAA _WIN32_FIND_DATAA__alt1;
typedef FINDEX_INFO_LEVELS FINDEX_INFO_LEVELS__alt1;
typedef FINDEX_SEARCH_OPS FINDEX_SEARCH_OPS__alt1;
typedef LPSECURITY_ATTRIBUTES LPSECURITY_ATTRIBUTES__alt1;
typedef LPDWORD LPDWORD__alt1;
typedef LPOVERLAPPED LPOVERLAPPED__alt1;

extern "C" {
void RpX86H_FormatLog(int level, const char *fmt, ...);
const char *RpX86H_PluginDir(void);
void RpX86H_NotifyGscFunction(int idx, const char *name);
void RpX86H_NotifyGscMethod(int idx, const char *name);
void RpX86H_NotifyClientCommand(int idx, const char *name);
int RpX86H_LoadSession(void);
void RpX86H_Tick(int thread);
void RpX86H_Event(int evt, int a, int b);
void RpX86H_Invoke(int kind, int idx, int arg);
void RpX86H_Shutdown(void);
}

#define Sys_DefaultInstallPath RpX86H_PluginDir
#define Com_Printf(ch, fmt, ...) RpX86H_FormatLog(0, fmt, ##__VA_ARGS__)
#define Com_PrintWarning(ch, fmt, ...) RpX86H_FormatLog(1, fmt, ##__VA_ARGS__)
#define Com_PrintError(ch, fmt, ...) RpX86H_FormatLog(2, fmt, ##__VA_ARGS__)

#endif
