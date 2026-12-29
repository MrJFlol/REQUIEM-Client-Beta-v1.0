#pragma once

// NOT RETAIL: wire protocol between the x64 client and rqm_plugin_host_x86.exe
// (the 32-bit plugin host helper). Shared by requiem_plugins_x86_notretail.cpp
// (client side) and requiem_plugins_x86_helper.cpp (helper side).
//
// Every message is one frame: u32 length (little endian) + payload.
// Request payload:  u16 type + arguments.
// Reply payload:    u32 status (0 ok), u32 started plugins, u32 entry count,
//                   then the outbox entries produced while the request ran.
// Outbox entries:   u8 kind + fields:
//   RPX_OUT_LOG         u8 level (0 info, 1 warning, 2 error), u16 len, bytes
//   RPX_OUT_GSC_FN      u32 index in the helper table, u16 len, bytes name
//   RPX_OUT_GSC_METHOD  u32 index in the helper table, u16 len, bytes name
//   RPX_OUT_CLIENTCMD   u32 index in the helper table, u16 len, bytes name

#define RPX_PROTO_VERSION 1

enum
{
    RPX_REQ_LOAD = 1,      // u16 nameLen, name bytes (plugins dir)
    RPX_REQ_TICK = 2,      // u32 thread (0 main, 1 game)
    RPX_REQ_EVENT = 3,     // u32 event, i32 a, i32 b
    RPX_REQ_INVOKE = 4,    // u32 kind, u32 index, i32 arg
    RPX_REQ_SHUTDOWN = 5,  // no arguments
};

enum
{
    RPX_OUT_LOG = 1,
    RPX_OUT_GSC_FN = 2,
    RPX_OUT_GSC_METHOD = 3,
    RPX_OUT_CLIENTCMD = 4,
};

enum
{
    RPX_EVENT_GAME_INIT = 1,
    RPX_EVENT_GAME_SHUTDOWN = 2,
    RPX_EVENT_SCRIPTS_LOAD = 3,
    RPX_EVENT_SCRIPTS_EXECUTE = 4,
    RPX_EVENT_PLAYER_PRE_CONNECT = 5,
    RPX_EVENT_PLAYER_CONNECT = 6,
    RPX_EVENT_PLAYER_DISCONNECT = 7,
};

enum
{
    RPX_INVOKE_FN = 0,
    RPX_INVOKE_METHOD = 1,
    RPX_INVOKE_CMD = 2,
};

#define RPX_FRAME_MAX (1024 * 1024)
#define RPX_LOG_MAX 16384
