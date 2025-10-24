#pragma once
#include <memory>
#include <string>
#include <vector>

#include <spdlog/spdlog.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

namespace RiftNet {
    namespace Logging {

        class Logger {
        public:
            // Create the logger with a console sink by default.
            // You may pass a logfile to also enable file logging immediately.
            static void Init(const char* logfile = nullptr, bool truncate_file = false);

            // Control sinks
            static void DisableConsole();
            static void EnableConsole(); // re-add console if removed
            static void EnableFile(const std::string& path, bool truncate_file = false);
            static void DisableFile();

            // Levels / formatting
            static void SetLevel(spdlog::level::level_enum lvl);
            static void FlushOn(spdlog::level::level_enum lvl);
            static void SetPattern(const std::string& pat);

            static std::shared_ptr<spdlog::logger>& GetCoreLogger() { return coreLogger; }

        private:
            static std::shared_ptr<spdlog::logger> coreLogger;
            static std::shared_ptr<spdlog::sinks::stdout_color_sink_mt> consoleSink;
            static std::shared_ptr<spdlog::sinks::basic_file_sink_mt>  fileSink;

            static void RebuildSinks(); // apply sink set to logger
        };

        // Convenience macros
#define RF_NETWORK_TRACE(...)    ::RiftNet::Logging::Logger::GetCoreLogger()->trace(__VA_ARGS__)
#define RF_NETWORK_DEBUG(...)    ::RiftNet::Logging::Logger::GetCoreLogger()->debug(__VA_ARGS__)
#define RF_NETWORK_INFO(...)     ::RiftNet::Logging::Logger::GetCoreLogger()->info(__VA_ARGS__)
#define RF_NETWORK_WARN(...)     ::RiftNet::Logging::Logger::GetCoreLogger()->warn(__VA_ARGS__)
#define RF_NETWORK_ERROR(...)    ::RiftNet::Logging::Logger::GetCoreLogger()->error(__VA_ARGS__)
#define RF_NETWORK_CRITICAL(...) ::RiftNet::Logging::Logger::GetCoreLogger()->critical(__VA_ARGS__)

    } // namespace Logging
} // namespace RiftNet
