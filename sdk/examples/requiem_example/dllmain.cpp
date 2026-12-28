// Requiem SDK v1 example plugin (native Requiem plugin, x64).
//
// Build (from the repository root, x64 clang-cl or MSVC cl):
//   clang-cl /LD /O2 /std:c++17 /I sdk\requiem-sdk\include ^
//       sdk\examples\requiem_example\dllmain.cpp /Fe:requiem_example.dll
//
// Install: copy requiem_example.dll to storage\t6\plugins (or the runtime's
// plugins folder). The host loads it when a local server starts.

#include <windows.h>

#include <requiem_sdk.hpp>

namespace sdk = requiem::sdk;
using namespace sdk::interfaces;
using namespace sdk::types;

static sdk::iinterface* g_interface = nullptr;

static void log_line(const char* line)
{
    if (g_interface != nullptr)
    {
        g_interface->logging()->info(line);
    }
}

static void gsc_function_test()
{
    log_line("GSC Function Test");
}

static void gsc_method_test([[maybe_unused]] entref entity)
{
    log_line("GSC Method Test");
}

static void client_command_test([[maybe_unused]] int client_num)
{
    log_line("Client Command Test");
}

static void main_once_test()
{
    log_line("Main Thread Once Test");
}

static void main_delay_test()
{
    log_line("Main Thread Delayed Test");
}

static scheduler::evaluation game_every_test()
{
    log_line("Game Thread Every Test");
    return scheduler::reschedule;
}

static void on_dvar_init()
{
    log_line("Dvar System Ready");
}

static void on_after_dvar_init()
{
    log_line("Game Dvars Ready");
}

static void on_game_init([[maybe_unused]] int level_time, [[maybe_unused]] int restart)
{
    log_line("Game Initialized");
}

static void on_game_shutdown([[maybe_unused]] int freeing_scripts)
{
    log_line("Game Shutting Down");
}

static void on_player_pre_connect([[maybe_unused]] unsigned int client_num)
{
    log_line("Player Pre-Connect");
}

static void on_player_connect([[maybe_unused]] unsigned int client_num)
{
    log_line("Player Connected");
}

static void on_player_disconnect([[maybe_unused]] unsigned int client_num)
{
    log_line("Player Disconnected");
}

static void on_script_load()
{
    log_line("Scripts Loading");
}

static void on_script_execute()
{
    log_line("Scripts Executing");
}

class example_plugin final : public sdk::plugin
{
public:
    const char* plugin_name() override
    {
        return "Requiem SDK Example";
    }

    const char* plugin_author() override
    {
        return "Requiem";
    }

    bool is_game_supported(sdk::game game) override
    {
        return game == sdk::game::t6;
    }

    void on_startup(sdk::iinterface* interface_ptr, sdk::game game) override
    {
        g_interface = interface_ptr;
        interface_ptr->logging()->info("Requiem SDK Example startup");

        interface_ptr->gsc()->register_function("testPluginFunction", gsc_function_test);
        interface_ptr->gsc()->register_method("testPluginMethod", gsc_method_test);

        interface_ptr->client_command()->register_client_command("testClientCommand", client_command_test);

        interface_ptr->scheduler()->once(main_once_test);
        interface_ptr->scheduler()->delay(main_delay_test, 500);
        interface_ptr->scheduler()->every(game_every_test, 1000, scheduler::thread::game);

        callbacks* cb = interface_ptr->callbacks();
        cb->on_dvar_init(on_dvar_init);
        cb->on_after_dvar_init(on_after_dvar_init);
        cb->on_game_init(on_game_init);
        cb->on_game_shutdown(on_game_shutdown);
        cb->on_player_pre_connect(on_player_pre_connect);
        cb->on_player_connect(on_player_connect);
        cb->on_player_disconnect(on_player_disconnect);
        cb->on_scripts_load(on_script_load);
        cb->on_scripts_execute(on_script_execute);
    }

    void on_shutdown() override
    {
    }
};

static std::unique_ptr<example_plugin> g_plugin;

REQUIEM_API std::uint32_t requiem_sdk_version()
{
    return REQUIEM_SDK_VERSION;
}

REQUIEM_API sdk::plugin* on_initialize()
{
    g_plugin = std::make_unique<example_plugin>();
    return g_plugin.get();
}

BOOL APIENTRY DllMain(HMODULE, DWORD, LPVOID)
{
    return TRUE;
}
