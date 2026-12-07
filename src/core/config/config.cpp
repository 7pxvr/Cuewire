#include "config.hpp"
#include <chrono>
#include <fancy.hpp>
#include <filesystem>
#include <fstream>
#include <helper/json/bindings.hpp>
#include <string>

namespace Soundux::Objects
{
    const std::string Config::path = []() -> std::string {
#if defined(__linux__)
        const auto *configPath = std::getenv("XDG_CONFIG_HOME"); // NOLINT
        if (configPath && *configPath != '\0')
        {
            return std::string(configPath) + "/Soundux/config.json";
        }
        const auto *homePath = std::getenv("HOME"); // NOLINT
        if (homePath && *homePath != '\0')
        {
            return std::string(homePath) + "/.config/Soundux/config.json";
        }
        return "/tmp/soundux_config.json";
#elif defined(_WIN32)
        char *buffer = nullptr;
        std::size_t size = 0;
        if (_dupenv_s(&buffer, &size, "APPDATA") == 0 && buffer)
        {
            auto rtn = std::string(buffer) + "\\Soundux\\config.json";
            free(buffer);
            return rtn;
        }
        return "config.json";
#endif
    }();

    void Config::save()
    {
        try
        {
            const std::string serialized = nlohmann::json(*this).dump();
            const std::filesystem::path configFilePath(path);
            if (!configFilePath.parent_path().empty())
            {
                std::filesystem::create_directories(configFilePath.parent_path());
            }

            const std::filesystem::path tmpPath(path + ".tmp");
            std::ofstream configFile(tmpPath, std::ios::binary | std::ios::trunc);
            if (!configFile.is_open())
            {
                Fancy::fancy.logTime().failure() << "Failed to open config file for writing" << std::endl;
                return;
            }
            configFile.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
            configFile.flush();
            const bool writeOk = configFile.good();
            configFile.close();
            if (!writeOk)
            {
                std::error_code ec;
                std::filesystem::remove(tmpPath, ec);
                Fancy::fancy.logTime().failure() << "Failed to write config file cleanly" << std::endl;
                return;
            }

            std::error_code ec;
            std::filesystem::rename(tmpPath, configFilePath, ec);
            if (ec)
            {
                Fancy::fancy.logTime().failure() << "Failed to finalize config write: " << ec.message() << std::endl;
                return;
            }
            Fancy::fancy.logTime().success() << "Config written" << std::endl;
        }
        catch (const std::exception &e)
        {
            Fancy::fancy.logTime().failure() << "Failed to write config: " >> e.what() << std::endl;
        }
        catch (...)
        {
            Fancy::fancy.logTime().failure() << "Failed to write config" << std::endl;
        }
    }
    void Config::load()
    {
        try
        {
            if (!std::filesystem::exists(path))
            {
                Fancy::fancy.logTime().warning() << "Config not found" << std::endl;
                return;
            }

            std::ifstream configStream(path);
            std::string content((std::istreambuf_iterator<char>(configStream)), std::istreambuf_iterator<char>());
            configStream.close();

            auto json = nlohmann::json::parse(content, nullptr, false);
            if (json.is_discarded())
            {
                Fancy::fancy.logTime().failure() << "Config seems corrupted" << std::endl;
            }
            else
            {
                try
                {
                    auto conf = json.get<Config>();
                    data.set(conf.data);
                    settings = conf.settings;
                    Fancy::fancy.logTime().success() << "Config read" << std::endl;
                }
                catch (...)
                {
                    Fancy::fancy.logTime().warning()
                        << "Found possibly old config format, moving old config..." << std::endl;

                    std::filesystem::path configFile(path);
                    std::filesystem::rename(
                        path,
                        configFile.parent_path() /
                            ("config_old_" +
                             std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + ".json"));
                }
            }
        }
        catch (const std::exception &e)
        {
            Fancy::fancy.logTime().warning() << "Failed to read config: " << e.what() << std::endl;
        }
        catch (...)
        {
            Fancy::fancy.logTime().warning() << "Failed to read config" << std::endl;
        }
    }
} // namespace Soundux::Objects
