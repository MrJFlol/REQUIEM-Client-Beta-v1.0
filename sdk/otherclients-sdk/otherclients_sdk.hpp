#pragma once

// ============================================================================
// Other clients v1 SDK compatibility layer for Requiem.
//
// This header defines the public v1 SDK API (otherclients::sdk) of other
// clients with the exact interface layout the Requiem host calls through. It
// lets a plugin source written for that v1 API compile unchanged as a Windows
// x64 DLL that the Requiem plugin host loads through its compatible v1 ABI:
//
//   #include <otherclients_sdk.hpp>   (add sdk/otherclients-sdk to the include path)
//   OTHERCLIENTS_API otherclients::sdk::plugin* on_initialize();
//
// x86 DLLs cannot be loaded by an x64 process: rebuild the DLL as x64.
// For new plugins prefer the native Requiem SDK (sdk/requiem-sdk).
// ============================================================================

#ifndef OTHERCLIENTS_SDK
#define OTHERCLIENTS_SDK

#pragma warning(push)
#pragma warning(disable: 4229)
#define OTHERCLIENTS_CALLBACK __cdecl

#ifdef OTHERCLIENTS_LIB
#define OTHERCLIENTS_API extern "C" __declspec(dllimport)
#else
#define OTHERCLIENTS_API extern "C" __declspec(dllexport)
#endif

#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <string>

#ifndef OTHERCLIENTS_SDK_VERSION
#define OTHERCLIENTS_SDK_VERSION 1u
#endif

namespace otherclients::sdk
{
    class exception : public std::exception
    {
    public:
        using std::exception::exception;
    };

    template <typename T>
    using unique_ptr_deleter = std::function<void(T*)>;

    template <typename T>
    using unique_ptr = std::unique_ptr<T, unique_ptr_deleter<T>>;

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
                std::uint16_t entnum;
                std::uint16_t classnum;
            };
        }

        namespace interfaces
        {
            class callbacks
            {
            public:
                using on_dvar_init_callback = void(*OTHERCLIENTS_CALLBACK)();
                using on_after_dvar_init_callback = void(*OTHERCLIENTS_CALLBACK)();
                using on_game_init_callback = void(*OTHERCLIENTS_CALLBACK)(int, int);
                using on_game_shutdown_callback = void(*OTHERCLIENTS_CALLBACK)(int);
                using on_player_pre_connect_callback = void(*OTHERCLIENTS_CALLBACK)(unsigned int);
                using on_player_connect_callback = void(*OTHERCLIENTS_CALLBACK)(unsigned int);
                using on_player_disconnect_callback = void(*OTHERCLIENTS_CALLBACK)(unsigned int);
                using on_scripts_load_callback = void(*OTHERCLIENTS_CALLBACK)();
                using on_scripts_execute_callback = void(*OTHERCLIENTS_CALLBACK)();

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
                using function_callback = void(*OTHERCLIENTS_CALLBACK)(int client_num);

            private:
                virtual void register_client_command_internal(const char* function, function_callback callback) = 0;

            public:
                void register_client_command(const std::string& function, function_callback callback)
                {
                    this->register_client_command_internal(function.c_str(), callback);
                }
            };

            class gsc
            {
            public:
                using method_callback = void(*OTHERCLIENTS_CALLBACK)(types::entref);
                using function_callback = void(*OTHERCLIENTS_CALLBACK)();

            private:
                virtual void register_method_internal(const char* method, method_callback callback) = 0;
                virtual void register_function_internal(const char* function, function_callback callback) = 0;

            public:
                void register_method(const std::string& message, method_callback callback)
                {
                    this->register_method_internal(message.c_str(), callback);
                }

                void register_function(const std::string& function, function_callback callback)
                {
                    this->register_function_internal(function.c_str(), callback);
                }
            };

            class logging
            {
            private:
                virtual void info_internal(const char* message) = 0;
                virtual void warn_internal(const char* message) = 0;
                virtual void error_internal(const char* message) = 0;

            public:
                void info(const std::string& message)
                {
                    this->info_internal(message.c_str());
                }

                void warn(const std::string& message)
                {
                    this->warn_internal(message.c_str());
                }

                void error(const std::string& message)
                {
                    this->error_internal(message.c_str());
                }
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

                using scheduled_callback = void(*OTHERCLIENTS_CALLBACK)();
                using reschedulable_callback = evaluation(*OTHERCLIENTS_CALLBACK)();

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

            virtual interfaces::callbacks* callbacks() = 0;
            virtual interfaces::client_command* client_command() = 0;
            virtual interfaces::gsc* gsc() = 0;
            virtual interfaces::logging* logging() = 0;
            virtual interfaces::scheduler* scheduler() = 0;
        };
    }

    using iinterface = v1::iinterface;
    namespace interfaces = v1::interfaces;
    namespace types = v1::types;

    class plugin
    {
    public:
        virtual ~plugin() = default;

        //
        // plugin information
        //
        virtual std::uint32_t plugin_version()
        {
            return OTHERCLIENTS_SDK_VERSION;
        }
        virtual const char* plugin_name() = 0;
        virtual bool is_game_supported([[maybe_unused]] game game)
        {
            return true;
        }

        //
        // plugin initialization & shutdown
        //
        virtual void on_startup(iinterface* interface_ptr, game game) = 0;
        virtual void on_shutdown() = 0;
    };
}

#pragma warning(pop)

#endif
