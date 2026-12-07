#include "youtube-dl.hpp"
#include <QProcess>
#include <QStringList>
#include <core/global/globals.hpp>
#include <fancy.hpp>
#include <filesystem>
#include <helper/misc/misc.hpp>
#include <optional>
#include <sstream>

namespace Soundux::Objects
{
    const std::regex YoutubeDl::urlRegex(
        R"(https?:\/\/(www\.)?[-a-zA-Z0-9@:%._\+~#=]{1,256}\.[a-zA-Z0-9()]{1,6}\b([-a-zA-Z0-9()@:%_\+.~#?&\/\/=]*))");

    void YoutubeDl::setup()
    {
        bool downloaderAvailable = false;
        for (const auto &candidate : {"yt-dlp", "youtube-dl"})
        {
            if (Helpers::run(candidate, {"--version"}))
            {
                downloaderBinary = candidate;
                downloaderAvailable = true;
                break;
            }
        }

        isAvailable = downloaderAvailable && Helpers::run("ffmpeg", {"-version"});
        if (!isAvailable)
        {
            Fancy::fancy.logTime().warning() << "yt-dlp/youtube-dl or ffmpeg is not available!" << std::endl;
        }
    }
    std::optional<nlohmann::json> YoutubeDl::getInfo(const std::string &url) const
    {
        if (!isAvailable)
        {
            return std::nullopt;
        }

        if (!std::regex_match(url, urlRegex))
        {
            Fancy::fancy.logTime().warning() << "Bad url " >> url << std::endl;
            return std::nullopt;
        }

        auto [result, success] = Helpers::getResultCompact(downloaderBinary, {"--no-playlist", "-i", "-j", "--", url});
        if (success)
        {
            auto json = nlohmann::json::parse(result, nullptr, false);
            if (json.is_discarded())
            {
                Fancy::fancy.logTime().warning() << "Failed to parse youtube-dl information" << std::endl;
                if (Globals::gGui)
                {
                    Globals::gGui->onError(Enums::ErrorCode::YtdlInvalidJson);
                }
                return std::nullopt;
            }

            nlohmann::json j;
            if (json.find("thumbnails") != json.end())
            {
                j["thumbnails"] = json.at("thumbnails");
            }
            if (json.find("title") != json.end())
            {
                j["title"] = json.at("title");
            }
            if (json.find("uploader") != json.end())
            {
                j["uploader"] = json.at("uploader");
            }

            return j;
        }

        Fancy::fancy.logTime().warning() << "Failed to get info from " << downloaderBinary << std::endl;
        if (Globals::gGui)
        {
            Globals::gGui->onError(Enums::ErrorCode::YtdlInformationUnknown);
        }
        return std::nullopt;
    }
    bool YoutubeDl::download(const std::string &url)
    {
        if (!isAvailable)
        {
            if (Globals::gGui)
            {
                Globals::gGui->onError(Enums::ErrorCode::YtdlNotFound);
            }
            return false;
        }

        if (!std::regex_match(url, urlRegex))
        {
            Fancy::fancy.logTime().warning() << "Bad url " >> url << std::endl;
            if (Globals::gGui)
            {
                Globals::gGui->onError(Enums::ErrorCode::YtdlInvalidUrl);
            }
            return false;
        }

        auto currentTab = Globals::gData.getTab(Globals::gSettings.selectedTab);

        if (currentTab)
        {
            const std::uint64_t myGen = cancelGeneration.load();
            killDownload();
            std::lock_guard<std::mutex> lock(downloadMutex);
            const std::uint64_t activeGen = cancelGeneration.load();
            if (activeGen > myGen + 1)
            {
                return false;
            }

            const auto outputTemplate = (std::filesystem::path(currentTab->path) / "%(title)s.%(ext)s").string();

            QProcess process;
            process.setProcessChannelMode(QProcess::MergedChannels);
            const QStringList args = {
                QStringLiteral("--no-playlist"),
                QStringLiteral("--extract-audio"),
                QStringLiteral("--audio-format"),
                QStringLiteral("mp3"),
                QStringLiteral("--no-mtime"),
                QStringLiteral("--newline"),
                QStringLiteral("--"),
                QString::fromStdString(url),
                QStringLiteral("-o"),
                QString::fromStdString(outputTemplate),
            };

            process.start(QString::fromStdString(downloaderBinary), args);
            if (!process.waitForStarted(5000))
            {
                Fancy::fancy.logTime().warning() << "Failed to start " << downloaderBinary << std::endl;
                return false;
            }

            Fancy::fancy.logTime().success() << "Started download of " >> url << std::endl;

            auto parseProgressChunk = [](const std::string &chunk) {
                if (chunk.empty())
                {
                    return;
                }
                static const std::regex progressRegex(R"(([0-9.,]+)%.*(ETA\s+([^\r\n]+)))");
                std::stringstream ss(chunk);
                for (std::string line; std::getline(ss, line, '\n');)
                {
                    if (!line.empty() && line.back() == '\r')
                    {
                        line.pop_back();
                    }
                    std::smatch match;
                    if (std::regex_search(line, match, progressRegex) && match[1].matched && match[3].matched)
                    {
                        try
                        {
                            auto eta = match[3].str();
                            while (!eta.empty() && (eta.back() == '\r' || eta.back() == '\n'))
                            {
                                eta.pop_back();
                            }
                            if (Globals::gGui)
                            {
                                Globals::gGui->onDownloadProgressed(std::stof(match[1].str()), eta);
                            }
                        }
                        catch (const std::exception &)
                        {
                        }
                    }
                }
            };

            while (process.state() != QProcess::NotRunning)
            {
                if (cancelGeneration.load() != activeGen)
                {
                    process.terminate();
                    if (!process.waitForFinished(1000))
                    {
                        process.kill();
                        process.waitForFinished(2000);
                    }
                    Fancy::fancy.logTime().success() << "Killing download, process exited with "
                                                     >> process.exitCode() << std::endl;
                    return false;
                }

                process.waitForReadyRead(100);
                parseProgressChunk(process.readAllStandardOutput().toStdString());
            }

            parseProgressChunk(process.readAllStandardOutput().toStdString());

            return cancelGeneration.load() == activeGen && process.exitStatus() == QProcess::NormalExit &&
                   process.exitCode() == 0;
        }

        if (Globals::gGui)
        {
            Globals::gGui->onError(Enums::ErrorCode::TabDoesNotExist);
        }
        return false;
    }
    void YoutubeDl::killDownload()
    {
        ++cancelGeneration;
    }
    bool YoutubeDl::available() const
    {
        return isAvailable;
    }
} // namespace Soundux::Objects
