#pragma once
#include <atomic>
#include <json.hpp>
#include <mutex>
#include <optional>
#include <regex>
#include <string>

namespace Soundux
{
    namespace Objects
    {
        class YoutubeDl
        {
            bool isAvailable = false;
            std::string downloaderBinary = "youtube-dl";
            static const std::regex urlRegex;
            std::atomic<std::uint64_t> cancelGeneration{0};
            std::mutex downloadMutex;

          public:
            struct DownloadOptions
            {
                std::string targetDir;
                std::string customFilename;
                std::string startTime;
                std::string endTime;
            };

            void setup();
            void killDownload();
            bool available() const;
            bool download(const std::string &);
            bool download(const std::string &url, const DownloadOptions &options,
                          std::string *outSavedPath = nullptr);
            std::optional<nlohmann::json> getInfo(const std::string &) const;
        };
    } // namespace Objects
} // namespace Soundux
