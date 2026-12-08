#include <backward.hpp>
#include <core/enums/enums.hpp>
#include <core/global/globals.hpp>
#include <cstdlib>
#include <fancy.hpp>
#include <string>
#include <ui/impl/qt/qt_window.hpp>

#if defined(__linux__)
#include <helper/audio/linux/backend.hpp>
#endif

#if defined(_WIN32)
#include "../assets/icon.h"
#include <Windows.h>
#include <helper/misc/misc.hpp>
#include <shellapi.h>

int __stdcall WinMain([[maybe_unused]] HINSTANCE hInstrance, [[maybe_unused]] HINSTANCE prevInstance,
                      [[maybe_unused]] LPSTR winArgs, [[maybe_unused]] int argc)
#else
int main(int argc, char **arguments)
#endif
{
    using namespace Soundux::Globals; // NOLINT
    using namespace Soundux::Objects; // NOLINT
    using namespace Soundux::Enums;   // NOLINT

#if defined(_WIN32)
    auto **arguments = CommandLineToArgvW(GetCommandLineW(), &argc);

    std::vector<std::string> args;
    if (arguments)
    {
        for (int i = 0; argc > i; i++)
        {
            args.emplace_back(Soundux::Helpers::narrow(arguments[i]));
        }
        LocalFree(arguments);
    }
#else
    std::vector<std::string> args(reinterpret_cast<char **>(arguments), reinterpret_cast<char **>(arguments) + argc);
#endif

#if defined(_WIN32)
    if (std::getenv("SOUNDUX_DEBUG")) // NOLINT
    {
        AllocConsole();
        FILE *fp = nullptr;
        freopen_s(&fp, "CONIN$", "r", stdin);
        freopen_s(&fp, "CONOUT$", "w", stderr);
        freopen_s(&fp, "CONOUT$", "w", stdout);

        DWORD lMode = 0;
        HANDLE hStdout = GetStdHandle(STD_OUTPUT_HANDLE);
        GetConsoleMode(hStdout, &lMode);
        SetConsoleMode(hStdout, lMode | ENABLE_VIRTUAL_TERMINAL_PROCESSING | DISABLE_NEWLINE_AUTO_RETURN);
    }
#endif
    if (std::getenv("SOUNDUX_DEBUG") != nullptr) // NOLINT
    {
        Fancy::fancy.logTime().success() << "Enabling debug features" << std::endl;
    }

    backward::SignalHandling crashHandler;

    if (std::find(args.begin(), args.end(), "--help") != args.end() ||
        std::find(args.begin(), args.end(), "-h") != args.end())
    {
        Fancy::fancy.message() << "Cuewire usage" << std::endl;
        Fancy::fancy.message() << "  -h --help        description of launch arguments" << std::endl;
        Fancy::fancy.message() << "  --hidden         start application hidden to taskbar" << std::endl;
        Fancy::fancy.message() << "  --reset-mutex    reset stale single-instance socket" << std::endl;
        return 0;
    }

#if defined(__linux__)
    const bool resetInstance = std::find(args.begin(), args.end(), "--reset-mutex") != args.end();
    gSingleInstance = std::make_unique<Soundux::Helpers::SingleInstance>();
    if (!gSingleInstance->acquire(resetInstance))
    {
        Fancy::fancy.logTime().message() << "Cuewire is already running - focusing existing window" << std::endl;
        return 0;
    }
#endif

    gConfig.load();
    gData.set(gConfig.data);
    gSettings = gConfig.settings;

#if defined(__linux__)
    gIcons = IconFetcher::createInstance();
    gAudioBackend = AudioBackend::createInstance(gSettings.audioBackend);
#elif defined(_WIN32)
    gWinSound = WinSound::createInstance();
#endif

    gAudio.setup();
    gYtdl.setup();

#if defined(__linux__)
    if (gAudioBackend &&
        (gSettings.audioBackend == BackendType::PulseAudio || gSettings.audioBackend == BackendType::PipeWire) &&
        gConfig.settings.useAsDefaultDevice)
    {
        gAudioBackend->useAsDefault();
    }
#endif

    gGui = std::make_unique<Soundux::Objects::QtWindow>();
    gGui->setup();

    if (std::find(args.begin(), args.end(), "--hidden") == args.end())
    {
        gGui->show();
    }
    else
    {
        Fancy::fancy.logTime().message() << "Starting window hidden" << std::endl;
    }

#if defined(_WIN32)
    HICON hIcon = LoadIcon(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDI_ICON1)); // NOLINT
    SendMessage(GetActiveWindow(), WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hIcon));
    SendMessage(GetActiveWindow(), WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hIcon));
#endif

    gGui->mainLoop();

    gHotKeys.stop();
    gYtdl.killDownload();
    gQueue.shutdown();
    gAudio.destroy();
#if defined(__linux__)
    if (gAudioBackend)
    {
        gAudioBackend->destroy();
    }
#endif
    gConfig.data.set(gData);
    gConfig.settings = gSettings;
    if (!gConfig.settings.rememberApplications)
    {
        gConfig.settings.outputs.clear();
        gConfig.settings.disabledApplications.clear();
        gConfig.settings.rememberedApplications.clear();
    }
    gConfig.save();
    gGui.reset();
#if defined(__linux__)
    gSingleInstance.reset();
#endif

    return 0;
}
