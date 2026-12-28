// Other clients v1 SDK compatibility example: a plugin source written against
// the v1 SDK API of other clients, built as x64 with Requiem's compatibility
// header.
//
// Build (from the repository root, x64 clang-cl or MSVC cl):
//   clang-cl /LD /O2 /std:c++17 /I sdk\otherclients-sdk ^
//       sdk\examples\otherclients_compat_example\dllmain.cpp /Fe:otherclients_example.dll
//
// The host detects a compatibility plugin by the absence of the
// requiem_sdk_version export and calls the same v1 virtual methods.

#include <windows.h>

#include <otherclients_sdk.hpp>

otherclients::sdk::iinterface* otherclients_ = nullptr;
using namespace otherclients::sdk::interfaces;
using namespace otherclients::sdk::types;

void gsc_method_test([[maybe_unused]] entref entity)
{
    otherclients_->logging()->info("GSC Method Test");
}

void gsc_function_test()
{
    otherclients_->logging()->info("GSC Function Test");
}

void client_command_function_test([[maybe_unused]] int client_num)
{
    otherclients_->logging()->info("Client Command Function Test");
}

void main_scheduler_test()
{
    otherclients_->logging()->info("Main Frame Test!");
}

scheduler::evaluation game_scheduler_test()
{
    otherclients_->logging()->info("Game Frame Test!");
    return scheduler::reschedule;
}

void on_game_init([[maybe_unused]] int level_time, [[maybe_unused]] int restart)
{
    otherclients_->logging()->info("Game Initialized!");
}

void on_game_shutdown([[maybe_unused]] int freeing_scripts)
{
    otherclients_->logging()->info("Game Shutting Down!");
}

class plugin_impl final : public otherclients::sdk::plugin
{
public:
    const char* plugin_name() override
    {
        return "Other Clients SDK v1 Compat Example";
    }

    bool is_game_supported(otherclients::sdk::game game) override
    {
        return game == otherclients::sdk::game::t6;
    }

    void on_startup(otherclients::sdk::iinterface* interface_ptr, otherclients::sdk::game game) override
    {
        otherclients_ = interface_ptr;
        otherclients_->logging()->info("Plugin Startup Called");

        otherclients_->gsc()->register_function("testPluginFunction", gsc_function_test);
        otherclients_->gsc()->register_method("testPluginMethod", gsc_method_test);
        otherclients_->client_command()->register_client_command("testClientCommand", client_command_function_test);

        otherclients_->scheduler()->once(main_scheduler_test);
        otherclients_->scheduler()->every(game_scheduler_test, 1000, scheduler::thread::game);

        otherclients_->callbacks()->on_game_init(on_game_init);
        otherclients_->callbacks()->on_game_shutdown(on_game_shutdown);
    }

    void on_shutdown() override
    {
    }
};

static std::unique_ptr<plugin_impl> plugin_;

OTHERCLIENTS_API otherclients::sdk::plugin* on_initialize()
{
    plugin_ = std::make_unique<plugin_impl>();
    return plugin_.get();
}

BOOL APIENTRY DllMain(HMODULE, DWORD, LPVOID)
{
    return TRUE;
}
