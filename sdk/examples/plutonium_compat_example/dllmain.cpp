// Plutonium SDK v1 compatibility example: a plugin source written against the
// Plutonium SDK v1 API, built as x64 with Requiem's compatibility header.
//
// Build (from the repository root, x64 clang-cl or MSVC cl):
//   clang-cl /LD /O2 /std:c++17 /I sdk\plutonium-sdk ^
//       sdk\examples\plutonium_compat_example\dllmain.cpp /Fe:plutonium_example.dll
//
// The host detects a Plutonium-compatible plugin by the absence of the
// requiem_sdk_version export and calls the same v1 virtual methods.

#include <windows.h>

#include <plutonium_sdk.hpp>

plutonium::sdk::iinterface* plutonium_ = nullptr;
using namespace plutonium::sdk::interfaces;
using namespace plutonium::sdk::types;

void gsc_method_test([[maybe_unused]] entref entity)
{
    plutonium_->logging()->info("GSC Method Test");
}

void gsc_function_test()
{
    plutonium_->logging()->info("GSC Function Test");
}

void client_command_function_test([[maybe_unused]] int client_num)
{
    plutonium_->logging()->info("Client Command Function Test");
}

void main_scheduler_test()
{
    plutonium_->logging()->info("Main Frame Test!");
}

scheduler::evaluation game_scheduler_test()
{
    plutonium_->logging()->info("Game Frame Test!");
    return scheduler::reschedule;
}

void on_game_init([[maybe_unused]] int level_time, [[maybe_unused]] int restart)
{
    plutonium_->logging()->info("Game Initialized!");
}

void on_game_shutdown([[maybe_unused]] int freeing_scripts)
{
    plutonium_->logging()->info("Game Shutting Down!");
}

class plugin_impl final : public plutonium::sdk::plugin
{
public:
    const char* plugin_name() override
    {
        return "Plutonium SDK v1 Compat Example";
    }

    bool is_game_supported(plutonium::sdk::game game) override
    {
        return game == plutonium::sdk::game::t6;
    }

    void on_startup(plutonium::sdk::iinterface* interface_ptr, plutonium::sdk::game game) override
    {
        plutonium_ = interface_ptr;
        plutonium_->logging()->info("Plugin Startup Called");

        plutonium_->gsc()->register_function("testPluginFunction", gsc_function_test);
        plutonium_->gsc()->register_method("testPluginMethod", gsc_method_test);
        plutonium_->client_command()->register_client_command("testClientCommand", client_command_function_test);

        plutonium_->scheduler()->once(main_scheduler_test);
        plutonium_->scheduler()->every(game_scheduler_test, 1000, scheduler::thread::game);

        plutonium_->callbacks()->on_game_init(on_game_init);
        plutonium_->callbacks()->on_game_shutdown(on_game_shutdown);
    }

    void on_shutdown() override
    {
    }
};

static std::unique_ptr<plugin_impl> plugin_;

PLUTONIUM_API plutonium::sdk::plugin* on_initialize()
{
    plugin_ = std::make_unique<plugin_impl>();
    return plugin_.get();
}

BOOL APIENTRY DllMain(HMODULE, DWORD, LPVOID)
{
    return TRUE;
}
