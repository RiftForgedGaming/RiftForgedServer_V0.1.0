#include "pch.h"
#include "Logger.hpp"

namespace RiftNet {
    namespace Logging {

        std::shared_ptr<spdlog::logger> Logger::coreLogger;
        std::shared_ptr<spdlog::sinks::stdout_color_sink_mt> Logger::consoleSink;
        std::shared_ptr<spdlog::sinks::basic_file_sink_mt>  Logger::fileSink;

        void Logger::Init(const char* logfile, bool truncate_file)
        {
            try {
                // Build sinks
                consoleSink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
                consoleSink->set_pattern("[%H:%M:%S] [%^%l%$] %v");

                if (logfile && *logfile) {
                    fileSink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(logfile, truncate_file);
                    fileSink->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
                }

                std::vector<spdlog::sink_ptr> sinks;
                if (consoleSink) sinks.push_back(consoleSink);
                if (fileSink)    sinks.push_back(fileSink);

                coreLogger = std::make_shared<spdlog::logger>("RFNet", sinks.begin(), sinks.end());
                spdlog::register_logger(coreLogger);
                SetLevel(spdlog::level::info);
                FlushOn(spdlog::level::err);
            }
            catch (...) {
                // As a last resort, create a fallback console logger
                coreLogger = spdlog::stdout_color_mt("RFNet_fallback");
                SetLevel(spdlog::level::info);
                FlushOn(spdlog::level::err);
            }
        }

        void Logger::RebuildSinks()
        {
            if (!coreLogger) return;
            std::vector<spdlog::sink_ptr> sinks;
            if (consoleSink) sinks.push_back(consoleSink);
            if (fileSink)    sinks.push_back(fileSink);
            coreLogger->sinks() = sinks;
        }

        void Logger::DisableConsole()
        {
            consoleSink.reset();
            RebuildSinks();
        }

        void Logger::EnableConsole()
        {
            if (!consoleSink) {
                consoleSink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
                consoleSink->set_pattern("[%H:%M:%S] [%^%l%$] %v");
                RebuildSinks();
            }
        }

        void Logger::EnableFile(const std::string& path, bool truncate_file)
        {
            fileSink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path, truncate_file);
            fileSink->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
            RebuildSinks();
        }

        void Logger::DisableFile()
        {
            fileSink.reset();
            RebuildSinks();
        }

        void Logger::SetLevel(spdlog::level::level_enum lvl)
        {
            if (coreLogger) coreLogger->set_level(lvl);
            spdlog::set_level(lvl);
        }

        void Logger::FlushOn(spdlog::level::level_enum lvl)
        {
            if (coreLogger) coreLogger->flush_on(lvl);
        }

        void Logger::SetPattern(const std::string& pat)
        {
            if (consoleSink) consoleSink->set_pattern(pat);
            if (fileSink)    fileSink->set_pattern(pat);
        }

    } // namespace Logging
} // namespace RiftNet
