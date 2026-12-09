#include "misc.hpp"
#include <QProcess>
#include <QProcessEnvironment>
#include <QStringList>
#include <chrono>
#include <exception>
#include <fancy.hpp>
#include <filesystem>
#include <fstream>
#include <optional>
#include <regex>
#include <sstream>
#include <system_error>

#if defined(_WIN32)
#include <Windows.h>
#include <shellapi.h>
#include <stringapiset.h>
#endif

namespace Soundux
{
    namespace
    {
        bool runProcess(const std::string &program, const std::vector<std::string> &args,
                        std::string *stdOut = nullptr, int timeoutMs = 15000)
        {
            QProcess process;
            if (program == "pactl")
            {
                QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
                env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
                env.insert(QStringLiteral("LC_MESSAGES"), QStringLiteral("C"));
                process.setProcessEnvironment(env);
            }
            QStringList qArgs;
            qArgs.reserve(static_cast<qsizetype>(args.size()));
            for (const auto &arg : args)
            {
                qArgs.append(QString::fromStdString(arg));
            }

            process.start(QString::fromStdString(program), qArgs);
            if (!process.waitForStarted(5000))
            {
                return false;
            }
            process.closeWriteChannel();
            if (!process.waitForFinished(timeoutMs))
            {
                process.terminate();
                if (!process.waitForFinished(1000))
                {
                    process.kill();
                    process.waitForFinished(1000);
                }
                return false;
            }

            if (stdOut)
            {
                *stdOut = process.readAllStandardOutput().toStdString();
            }
            return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
        }
    } // namespace

    bool Helpers::run(const std::string &program, const std::vector<std::string> &args, int timeoutMs)
    {
        return runProcess(program, args, nullptr, timeoutMs);
    }
    std::pair<std::string, bool> Helpers::getResultCompact(const std::string &program,
                                                           const std::vector<std::string> &args, int timeoutMs)
    {
        std::string result;
        const bool ok = runProcess(program, args, &result, timeoutMs);
        return std::make_pair(result, ok);
    }
    std::pair<std::vector<std::string>, bool> Helpers::getResult(const std::string &program,
                                                                 const std::vector<std::string> &args, int timeoutMs)
    {
        std::string output;
        const bool success = runProcess(program, args, &output, timeoutMs);
        std::stringstream result(output);

        std::vector<std::string> rtn;
        for (std::string line; std::getline(result, line, '\n');)
            rtn.emplace_back(line);

        return std::make_pair(rtn, success);
    }
#if defined(_WIN32)
    std::wstring Helpers::widen(const std::string &s)
    {
        int wsz = MultiByteToWideChar(65001, 0, s.c_str(), -1, nullptr, 0);
        if (!wsz)
            return {};

        std::wstring out(wsz, 0);
        out.resize(wsz - 1);

        MultiByteToWideChar(65001, 0, s.c_str(), -1, &out[0], wsz);
        return out;
    }
    std::string Helpers::narrow(const std::wstring &s)
    {
        int wsz = WideCharToMultiByte(65001, 0, s.c_str(), -1, nullptr, 0, nullptr, nullptr);

        if (!wsz)
            return {};

        std::string out(wsz, 0);
        out.resize(wsz - 1);

        WideCharToMultiByte(65001, 0, s.c_str(), -1, &out[0], wsz, nullptr, nullptr);
        return out;
    }
#endif
    bool Helpers::deleteFile(const std::string &path, bool trash)
    {
        if (!trash)
        {
            std::error_code ec;
            std::filesystem::remove(path, ec);

            if (ec)
            {
                Fancy::fancy.logTime().failure() << "Failed to delete file " << path << " error: " << ec.message()
                                                 << "(" << ec.value() << ")" << std::endl;
                return false;
            }
            return true;
        }
#if defined(__linux__)
        const auto *homeEnv = std::getenv("HOME"); // NOLINT
        if (!homeEnv || *homeEnv == '\0')
        {
            Fancy::fancy.logTime().warning() << "HOME environment variable is not set!" << std::endl;
            return false;
        }
        std::error_code ec;
        const std::filesystem::path homePath(homeEnv);
        const auto trashRoot = homePath / ".local" / "share" / "Trash";
        if (std::filesystem::exists(trashRoot, ec) && std::filesystem::exists(trashRoot / "files", ec) &&
            std::filesystem::exists(trashRoot / "info", ec))
        {
            auto trashFolder = std::filesystem::weakly_canonical(trashRoot, ec);
            if (ec)
            {
                trashFolder = trashRoot;
            }

            std::filesystem::path filePath(path);
            if (filePath.is_relative())
            {
                filePath = std::filesystem::absolute(filePath, ec);
            }
            const auto status = std::filesystem::symlink_status(filePath, ec);
            if (ec || status.type() == std::filesystem::file_type::not_found ||
                status.type() == std::filesystem::file_type::none)
            {
                Fancy::fancy.logTime().failure() << "File to delete does not exist: " << path << std::endl;
                return false;
            }

            auto trashFileName = filePath.filename().u8string() +
                                 std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
            const auto destFile = trashFolder / "files" / trashFileName;

            std::filesystem::rename(filePath, destFile, ec);
            if (ec == std::errc::cross_device_link)
            {
                ec.clear();
                std::filesystem::copy_file(filePath, destFile, ec);
                if (!ec)
                {
                    std::filesystem::remove(filePath, ec);
                    if (ec)
                    {
                        std::error_code cleanupEc;
                        std::filesystem::remove(destFile, cleanupEc);
                    }
                }
            }

            if (ec)
            {
                Fancy::fancy.logTime().failure()
                    << "Failed to move file to trash: " << ec.message() << std::endl;
                return false;
            }
            try
            {
                auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
                std::tm tm{};
                if (localtime_r(&now, &tm) == nullptr)
                {
                    return false;
                }

                std::stringstream ss;
                ss << std::put_time(&tm, "%Y-%m-%dT%H:%M:%S");

                std::ofstream stream(trashFolder / "info" / (trashFileName + ".trashinfo"));
                stream << "[Trash Info]" << std::endl
                       << "Path=" << filePath.u8string() << std::endl
                       << "DeletionDate=" << ss.str() << std::endl;
                stream.close();
            }
            catch (const std::exception &e)
            {
                Fancy::fancy.logTime().failure() << "Failed to create .trashinfo file: " << e.what() << std::endl;
                return false;
            }

            return true;
        }

        Fancy::fancy.logTime().warning() << "Trash folder not found!" << std::endl;
        return false;
#else
        std::error_code ec;
        auto filePath = std::filesystem::weakly_canonical(widen(path), ec);
        if (ec)
        {
            Fancy::fancy.logTime().failure() << "Failed to resolve file for trash: " << ec.message() << std::endl;
            return false;
        }

        SHFILEOPSTRUCTW operation{};
        operation.pTo = nullptr;
        operation.hwnd = nullptr;
        operation.wFunc = FO_DELETE;

        auto temp = (filePath.wstring() + L'\0');
        operation.pFrom = temp.c_str();

        operation.fFlags = FOF_ALLOWUNDO | FOF_NOERRORUI | FOF_NOCONFIRMATION | FOF_SILENT;

        auto res = SHFileOperationW(&operation);
        if (res != 0)
        {
            Fancy::fancy.logTime().failure() << "Failed to move file to trash (" << res << ")" << std::endl;
            return false;
        }

        return true;
#endif
    }
} // namespace Soundux