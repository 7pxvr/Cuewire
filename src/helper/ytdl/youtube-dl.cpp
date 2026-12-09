#include "youtube-dl.hpp"
#include <QProcess>
#include <QStringList>
#include <QUrl>
#include <core/global/globals.hpp>
#include <fancy.hpp>
#include <filesystem>
#include <helper/misc/misc.hpp>
#include <optional>
#include <set>
#include <sstream>
#if defined(__linux__)
#include <csignal>
#include <unistd.h>
#endif

namespace Soundux::Objects
{
    namespace
    {
        bool isValidHttpUrl(const std::string &url)
        {
            const QUrl qurl = QUrl::fromUserInput(QString::fromStdString(url));
            if (!qurl.isValid() || qurl.host().isEmpty())
            {
                return false;
            }
            const QString scheme = qurl.scheme().toLower();
            return scheme == QLatin1String("http") || scheme == QLatin1String("https");
        }

        bool isValidTimestampSpec(const std::string &spec)
        {
            if (spec.empty())
            {
                return true;
            }
            static const std::regex tsRegex(R"(^([0-9]+:){0,2}[0-9]+(\.[0-9]+)?$)");
            return std::regex_match(spec, tsRegex);
        }
    } // namespace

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

        if (!isValidHttpUrl(url))
        {
            Fancy::fancy.logTime().warning() << "Bad url " >> url << std::endl;
            return std::nullopt;
        }

        auto [result, success] =
            Helpers::getResultCompact(downloaderBinary, {"--no-playlist", "-i", "-j", "--", url}, 25000);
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
            if (json.find("duration") != json.end() && json.at("duration").is_number())
            {
                j["duration"] = json.at("duration");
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
        auto currentTab = Globals::gData.getTab(Globals::gSettings.selectedTab);
        if (!currentTab)
        {
            if (Globals::gGui)
            {
                Globals::gGui->onError(Enums::ErrorCode::TabDoesNotExist);
            }
            return false;
        }
        DownloadOptions opts;
        opts.targetDir = currentTab->path;
        return download(url, opts, nullptr);
    }

    bool YoutubeDl::download(const std::string &url, const DownloadOptions &options, std::string *outSavedPath)
    {
        if (outSavedPath)
        {
            outSavedPath->clear();
        }
        if (!isAvailable)
        {
            if (Globals::gGui)
            {
                Globals::gGui->onError(Enums::ErrorCode::YtdlNotFound);
            }
            return false;
        }

        if (!isValidHttpUrl(url))
        {
            Fancy::fancy.logTime().warning() << "Bad url " >> url << std::endl;
            if (Globals::gGui)
            {
                Globals::gGui->onError(Enums::ErrorCode::YtdlInvalidUrl);
            }
            return false;
        }

        if (options.targetDir.empty())
        {
            if (Globals::gGui)
            {
                Globals::gGui->onError(Enums::ErrorCode::TabDoesNotExist);
            }
            return false;
        }

        const std::uint64_t myGen = cancelGeneration.load();
        killDownload();
        std::lock_guard<std::mutex> lock(downloadMutex);
        const std::uint64_t activeGen = cancelGeneration.load();
        if (activeGen > myGen + 1)
        {
            return false;
        }

        std::string sanitizedBase = options.customFilename;
        for (char &ch : sanitizedBase)
        {
            if (ch == '/' || ch == '\\')
            {
                ch = '_';
            }
        }
        while (!sanitizedBase.empty() && (sanitizedBase.back() == ' ' || sanitizedBase.back() == '\t'))
        {
            sanitizedBase.pop_back();
        }
        if (sanitizedBase == "." || sanitizedBase == "..")
        {
            sanitizedBase.clear();
        }

        const std::filesystem::path dirPath(options.targetDir);
        if (!sanitizedBase.empty())
        {
            std::error_code existEc;
            if (std::filesystem::exists(dirPath / (sanitizedBase + ".mp3"), existEc))
            {
                for (int suffix = 2; suffix < 1000; ++suffix)
                {
                    const std::string candidate = sanitizedBase + "_" + std::to_string(suffix);
                    existEc.clear();
                    if (!std::filesystem::exists(dirPath / (candidate + ".mp3"), existEc))
                    {
                        sanitizedBase = candidate;
                        break;
                    }
                }
            }
        }

        std::set<std::string> existingFiles;
        std::error_code ec;
        for (const auto &entry : std::filesystem::directory_iterator(dirPath, ec))
        {
            std::error_code entryEc;
            if (entry.is_regular_file(entryEc) && !entryEc)
            {
                existingFiles.insert(entry.path().u8string());
            }
        }

        std::string escapedBase;
        escapedBase.reserve(sanitizedBase.size());
        for (char ch : sanitizedBase)
        {
            if (ch == '%')
            {
                escapedBase += "%%";
            }
            else
            {
                escapedBase += ch;
            }
        }

        const std::string namePattern = sanitizedBase.empty() ? "%(title)s.%(ext)s" : (escapedBase + ".%(ext)s");
        const auto outputTemplate = (dirPath / namePattern).u8string();

        QProcess process;
        process.setProcessChannelMode(QProcess::MergedChannels);
#if defined(__linux__)
        process.setChildProcessModifier([] { ::setpgid(0, 0); });
#endif
        QStringList args = {
            QStringLiteral("--no-playlist"),
            QStringLiteral("--extract-audio"),
            QStringLiteral("--audio-format"),
            QStringLiteral("mp3"),
            QStringLiteral("--no-mtime"),
            QStringLiteral("--newline"),
        };

        if ((!options.startTime.empty() || !options.endTime.empty()) && downloaderBinary == "yt-dlp")
        {
            if (!isValidTimestampSpec(options.startTime) || !isValidTimestampSpec(options.endTime))
            {
                Fancy::fancy.logTime().warning() << "Invalid clip range timestamp" << std::endl;
                return false;
            }
            const std::string startSpec = options.startTime.empty() ? "0" : options.startTime;
            const std::string endSpec = options.endTime.empty() ? "inf" : options.endTime;
            args << QStringLiteral("--download-sections")
                 << QStringLiteral("*%1-%2").arg(QString::fromStdString(startSpec), QString::fromStdString(endSpec));
        }

        args << QStringLiteral("-o") << QString::fromStdString(outputTemplate) << QStringLiteral("--")
             << QString::fromStdString(url);

        process.start(QString::fromStdString(downloaderBinary), args);
        if (!process.waitForStarted(5000))
        {
            Fancy::fancy.logTime().warning() << "Failed to start " << downloaderBinary << std::endl;
            return false;
        }
        process.closeWriteChannel();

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
#if defined(__linux__)
                const qint64 pid = process.processId();
                if (pid > 0)
                {
                    ::kill(-static_cast<pid_t>(pid), SIGTERM);
                }
                else
                {
                    process.terminate();
                }
                if (!process.waitForFinished(1000))
                {
                    if (pid > 0)
                    {
                        ::kill(-static_cast<pid_t>(pid), SIGKILL);
                    }
                    else
                    {
                        process.kill();
                    }
                    process.waitForFinished(2000);
                }
#else
                process.terminate();
                if (!process.waitForFinished(1000))
                {
                    process.kill();
                    process.waitForFinished(2000);
                }
#endif
                Fancy::fancy.logTime().success()
                    << "Killing download, process exited with " >> process.exitCode() << std::endl;
                return false;
            }

            process.waitForReadyRead(100);
            parseProgressChunk(process.readAllStandardOutput().toStdString());
        }

        parseProgressChunk(process.readAllStandardOutput().toStdString());

        const bool ok = cancelGeneration.load() == activeGen && process.exitStatus() == QProcess::NormalExit &&
                        process.exitCode() == 0;
        if (ok && outSavedPath)
        {
            if (!sanitizedBase.empty())
            {
                const auto expected = dirPath / (sanitizedBase + ".mp3");
                if (std::filesystem::exists(expected, ec))
                {
                    *outSavedPath = expected.u8string();
                }
            }
            if (outSavedPath->empty())
            {
                std::filesystem::file_time_type newestTime{};
                std::string newestPath;
                ec.clear();
                for (const auto &entry : std::filesystem::directory_iterator(dirPath, ec))
                {
                    std::error_code entryEc;
                    if (entry.is_regular_file(entryEc) && !entryEc)
                    {
                        const auto pStr = entry.path().u8string();
                        if (existingFiles.find(pStr) == existingFiles.end())
                        {
                            const auto wt = entry.last_write_time(entryEc);
                            if (newestPath.empty() || (!entryEc && wt > newestTime))
                            {
                                newestTime = wt;
                                newestPath = pStr;
                            }
                        }
                    }
                }
                *outSavedPath = newestPath;
            }
        }
        return ok;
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
