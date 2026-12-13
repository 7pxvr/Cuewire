#if (defined(__linux__) && __has_include(<X11/Xlib.h>)) || defined(Q_MOC_RUN)
#include "../hotkeys.hpp"
#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QEventLoop>
#include <QKeySequence>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QThread>
#include <QTimer>
#include <Qt>
#include <QVariantMap>
#include <X11/X.h>
#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/extensions/XI2.h>
#include <X11/extensions/XInput2.h>
#include <X11/extensions/XTest.h>
#ifdef None
#undef None
#endif
#ifdef signals
#undef signals
#endif
#include <chrono>
#include <core/global/globals.hpp>
#include <cstdlib>
#include <fancy.hpp>
#include <helper/misc/misc.hpp>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <thread>

using namespace std::chrono_literals;

namespace
{
    using PortalShortcut = QPair<QString, QVariantMap>;
    using PortalShortcutList = QList<PortalShortcut>;

    QDBusArgument &operator<<(QDBusArgument &argument, const PortalShortcut &shortcut)
    {
        argument.beginStructure();
        argument << shortcut.first << shortcut.second;
        argument.endStructure();
        return argument;
    }

    const QDBusArgument &operator>>(const QDBusArgument &argument, PortalShortcut &shortcut)
    {
        argument.beginStructure();
        argument >> shortcut.first >> shortcut.second;
        argument.endStructure();
        return argument;
    }
} // namespace

Q_DECLARE_METATYPE(PortalShortcut)
Q_DECLARE_METATYPE(PortalShortcutList)

namespace Soundux
{
namespace Objects
{
    Display *display = nullptr;
    std::mutex displayMutex;

    constexpr auto portalService = "org.freedesktop.portal.Desktop";
    constexpr auto portalPath = "/org/freedesktop/portal/desktop";
    constexpr auto globalShortcutsInterface = "org.freedesktop.portal.GlobalShortcuts";
    constexpr auto requestInterface = "org.freedesktop.portal.Request";
    constexpr auto sessionInterface = "org.freedesktop.portal.Session";

    class PortalResponseWaiter : public QObject
    {
        Q_OBJECT

        bool completed = false;
        std::uint32_t responseCode = 1;
        QVariantMap responseResults;
        QString connectedPath;
        QEventLoop loop;

        void disconnectCurrent()
        {
            if (!connectedPath.isEmpty())
            {
                QDBusConnection::sessionBus().disconnect(portalService, connectedPath, requestInterface,
                                                         QStringLiteral("Response"), this,
                                                         SLOT(onResponse(uint, QVariantMap)));
                connectedPath.clear();
            }
        }

      public:
        ~PortalResponseWaiter() override
        {
            disconnectCurrent();
        }

        bool prepare(const QString &expectedRequestPath)
        {
            disconnectCurrent();
            completed = false;
            responseCode = 1;
            responseResults.clear();

            if (QDBusConnection::sessionBus().connect(portalService, expectedRequestPath, requestInterface,
                                                      QStringLiteral("Response"), this,
                                                      SLOT(onResponse(uint, QVariantMap))))
            {
                connectedPath = expectedRequestPath;
                return true;
            }
            return false;
        }

        std::optional<QVariantMap> wait(const QDBusObjectPath &requestPath, int timeoutMs = 120000)
        {
            if (requestPath.path() != connectedPath)
            {
                if (!prepare(requestPath.path()))
                {
                    return std::nullopt;
                }
            }

            if (!completed)
            {
                QMetaObject::Connection quitConn;
                if (auto *app = QCoreApplication::instance())
                {
                    quitConn = connect(app, &QCoreApplication::aboutToQuit, &loop, &QEventLoop::quit);
                }
                QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
                loop.exec();
                disconnect(quitConn);
            }

            disconnectCurrent();
            if (!completed || responseCode != 0)
            {
                return std::nullopt;
            }

            return responseResults;
        }

      public slots:
        void onResponse(uint response, const QVariantMap &results)
        {
            completed = true;
            responseCode = response;
            responseResults = results;
            loop.quit();
        }
    };

    static std::string getPortalKeyName(int key, bool shift)
    {
        if (key >= Qt::Key_A && key <= Qt::Key_Z)
        {
            return std::string(1, static_cast<char>('a' + (key - Qt::Key_A)));
        }
        if (key >= Qt::Key_0 && key <= Qt::Key_9)
        {
            return std::string(1, static_cast<char>('0' + (key - Qt::Key_0)));
        }
        if (key >= Qt::Key_F1 && key <= Qt::Key_F35)
        {
            return "F" + std::to_string((key - Qt::Key_F1) + 1);
        }

        switch (key)
        {
            case Qt::Key_Escape:
                return "Escape";
            case Qt::Key_Return:
                return "Return";
            case Qt::Key_Enter:
                return "KP_Enter";
            case Qt::Key_Backspace:
                return "BackSpace";
            case Qt::Key_Tab:
            case Qt::Key_Backtab:
                return "Tab";
            case Qt::Key_Space:
                return "space";
            case Qt::Key_Delete:
                return "Delete";
            case Qt::Key_Insert:
                return "Insert";
            case Qt::Key_Home:
                return "Home";
            case Qt::Key_End:
                return "End";
            case Qt::Key_PageUp:
                return "Page_Up";
            case Qt::Key_PageDown:
                return "Page_Down";
            case Qt::Key_Left:
                return "Left";
            case Qt::Key_Right:
                return "Right";
            case Qt::Key_Up:
                return "Up";
            case Qt::Key_Down:
                return "Down";
            case Qt::Key_Clear:
                return "KP_Begin";
            case Qt::Key_Minus:
            case Qt::Key_Underscore:
                return "minus";
            case Qt::Key_Plus:
                return shift ? "equal" : "KP_Add";
            case Qt::Key_Equal:
                return "equal";
            case Qt::Key_Asterisk:
                return shift ? "8" : "KP_Multiply";
            case Qt::Key_Exclam:
                return "1";
            case Qt::Key_At:
                return "2";
            case Qt::Key_NumberSign:
                return "3";
            case Qt::Key_Dollar:
                return "4";
            case Qt::Key_Percent:
                return "5";
            case Qt::Key_AsciiCircum:
                return "6";
            case Qt::Key_Ampersand:
                return "7";
            case Qt::Key_ParenLeft:
                return "9";
            case Qt::Key_ParenRight:
                return "0";
            case Qt::Key_Comma:
            case Qt::Key_Less:
                return "comma";
            case Qt::Key_Period:
            case Qt::Key_Greater:
                return "period";
            case Qt::Key_Slash:
            case Qt::Key_Question:
                return "slash";
            case Qt::Key_Backslash:
            case Qt::Key_Bar:
                return "backslash";
            case Qt::Key_Semicolon:
            case Qt::Key_Colon:
                return "semicolon";
            case Qt::Key_Apostrophe:
            case Qt::Key_QuoteDbl:
                return "apostrophe";
            case Qt::Key_BracketLeft:
            case Qt::Key_BraceLeft:
                return "bracketleft";
            case Qt::Key_BracketRight:
            case Qt::Key_BraceRight:
                return "bracketright";
            case Qt::Key_QuoteLeft:
            case Qt::Key_AsciiTilde:
                return "grave";
            default:
                return "";
        }
    }

    static std::optional<std::string> getPortalTrigger(const std::vector<int> &keys)
    {
        bool ctrl = false;
        bool alt = false;
        bool shift = false;
        bool logo = false;
        int mainKey = 0;

        for (const auto &key : keys)
        {
            switch (key)
            {
                case Qt::Key_Control:
                    ctrl = true;
                    break;
                case Qt::Key_Alt:
                    alt = true;
                    break;
                case Qt::Key_Shift:
                    shift = true;
                    break;
                case Qt::Key_Meta:
                    logo = true;
                    break;
                default:
                    mainKey = key;
                    break;
            }
        }

        const std::string keyName = mainKey != 0 ? getPortalKeyName(mainKey, shift) : std::string();
        if (keyName.empty())
        {
            return std::nullopt;
        }

        std::string trigger;
        if (ctrl)
        {
            trigger += "CTRL+";
        }
        if (alt)
        {
            trigger += "ALT+";
        }
        if (shift)
        {
            trigger += "SHIFT+";
        }
        if (logo)
        {
            trigger += "LOGO+";
        }

        trigger += keyName;
        return trigger;
    }

    class GlobalShortcutsPortal : public QObject
    {
        Q_OBJECT

        Hotkeys *owner;
        QDBusObjectPath sessionHandle;
        std::map<QString, std::vector<int>> actionKeys;
        std::string lastSignature;
        bool activationConnected = false;
        bool refreshing = false;
        bool pendingRefresh = false;
        bool pendingForceRegister = false;

        static QString makeToken(const QString &prefix)
        {
            static std::uint32_t counter = 0;
            return prefix + QString::number(++counter);
        }

        static QString expectedRequestPath(const QString &token)
        {
            auto sender = QDBusConnection::sessionBus().baseService();
            if (sender.startsWith(QLatin1Char(':')))
            {
                sender.remove(0, 1);
            }
            sender.replace(QLatin1Char('.'), QLatin1Char('_'));
            return QStringLiteral("/org/freedesktop/portal/desktop/request/") + sender + QLatin1Char('/') + token;
        }

        static bool portalAvailable()
        {
            QDBusInterface portal(portalService, portalPath, globalShortcutsInterface, QDBusConnection::sessionBus());
            return portal.isValid();
        }

        void closeSession()
        {
            if (sessionHandle.path().isEmpty())
            {
                return;
            }

            if (QDBusConnection::sessionBus().isConnected())
            {
                QDBusInterface session(portalService, sessionHandle.path(), sessionInterface,
                                       QDBusConnection::sessionBus());
                session.call(QStringLiteral("Close"));
            }
            sessionHandle = {};
            actionKeys.clear();
        }

        std::optional<QDBusObjectPath> createSession()
        {
            QDBusInterface portal(portalService, portalPath, globalShortcutsInterface, QDBusConnection::sessionBus());
            const auto handleToken = makeToken(QStringLiteral("soundux_create_"));
            QVariantMap options;
            options.insert(QStringLiteral("handle_token"), handleToken);
            options.insert(QStringLiteral("session_handle_token"), makeToken(QStringLiteral("soundux_session_")));

            PortalResponseWaiter waiter;
            waiter.prepare(expectedRequestPath(handleToken));

            QDBusReply<QDBusObjectPath> reply = portal.call(QStringLiteral("CreateSession"), options);
            if (!reply.isValid())
            {
                Fancy::fancy.logTime().warning()
                    << "Failed to create Wayland global shortcuts session: "
                    << reply.error().message().toStdString() << std::endl;
                return std::nullopt;
            }

            auto result = waiter.wait(reply.value());
            if (!result)
            {
                Fancy::fancy.logTime().warning()
                    << "Wayland global shortcuts session was not approved by the portal" << std::endl;
                return std::nullopt;
            }

            auto rawSession = result->value(QStringLiteral("session_handle")).toString();
            if (rawSession.isEmpty())
            {
                Fancy::fancy.logTime().warning()
                    << "Wayland global shortcuts portal returned an empty session" << std::endl;
                return std::nullopt;
            }

            return QDBusObjectPath(rawSession);
        }

        bool bindShortcuts(const PortalShortcutList &shortcuts)
        {
            QDBusInterface portal(portalService, portalPath, globalShortcutsInterface, QDBusConnection::sessionBus());
            const auto handleToken = makeToken(QStringLiteral("soundux_bind_"));
            QVariantMap options;
            options.insert(QStringLiteral("handle_token"), handleToken);

            PortalResponseWaiter waiter;
            waiter.prepare(expectedRequestPath(handleToken));

            QDBusReply<QDBusObjectPath> reply =
                portal.call(QStringLiteral("BindShortcuts"), QVariant::fromValue(sessionHandle),
                            QVariant::fromValue(shortcuts), QString(), options);
            if (!reply.isValid())
            {
                Fancy::fancy.logTime().warning()
                    << "Failed to bind Wayland global shortcuts: " << reply.error().message().toStdString()
                    << std::endl;
                return false;
            }

            if (!waiter.wait(reply.value()))
            {
                Fancy::fancy.logTime().warning()
                    << "Wayland global shortcuts were not approved by the portal" << std::endl;
                return false;
            }

            return true;
        }

        void ensureActivationSignal()
        {
            if (activationConnected)
            {
                return;
            }

            activationConnected = QDBusConnection::sessionBus().connect(
                portalService, portalPath, globalShortcutsInterface, QStringLiteral("Activated"), this,
                SLOT(onActivated(QDBusObjectPath, QString, qulonglong, QVariantMap)));
            QDBusConnection::sessionBus().connect(portalService, portalPath, globalShortcutsInterface,
                                                 QStringLiteral("Deactivated"), this,
                                                 SLOT(onDeactivated(QDBusObjectPath, QString, qulonglong, QVariantMap)));
        }

      public:
        explicit GlobalShortcutsPortal(Hotkeys *owner) : owner(owner)
        {
            qDBusRegisterMetaType<PortalShortcut>();
            qDBusRegisterMetaType<PortalShortcutList>();
        }

        ~GlobalShortcutsPortal() override
        {
            closeSession();
        }

        void refresh(bool forceRegisterDefaults = false)
        {
            if (!Helpers::isWaylandSession() || !QCoreApplication::instance() || !portalAvailable())
            {
                return;
            }

            if (refreshing)
            {
                pendingRefresh = true;
                pendingForceRegister = pendingForceRegister || forceRegisterDefaults;
                return;
            }

            refreshing = true;
            bool forceThisPass = forceRegisterDefaults;
            do
            {
                pendingRefresh = false;
                if (pendingForceRegister)
                {
                    forceThisPass = true;
                    pendingForceRegister = false;
                }

                PortalShortcutList shortcuts;
                std::map<QString, std::vector<int>> newActionKeys;
                std::string signature;

                auto addShortcut = [&](const QString &id, const std::string &description,
                                       const std::vector<int> &keys, bool allowUnbound = false) {
                    if (keys.empty() && !allowUnbound)
                    {
                        return;
                    }

                    QVariantMap properties;
                    properties.insert(QStringLiteral("description"), QString::fromStdString(description));
                    if (!keys.empty())
                    {
                        if (auto trigger = getPortalTrigger(keys))
                        {
                            properties.insert(QStringLiteral("preferred_trigger"), QString::fromStdString(*trigger));
                            signature += id.toStdString() + ":" + *trigger + ";";
                        }
                        else
                        {
                            signature += id.toStdString() + ":;";
                        }
                    }
                    else
                    {
                        signature += id.toStdString() + ":unbound;";
                    }

                    shortcuts.emplace_back(id, properties);
                    newActionKeys.emplace(id, keys);
                };

                addShortcut(QStringLiteral("stop"), "Stop all sounds", Globals::gSettings.stopHotkey, forceThisPass);
                addShortcut(QStringLiteral("random"), "Play random sound", Globals::gSettings.randomHotkey,
                            forceThisPass);

                {
                    auto scopedSounds = Globals::gSounds.scoped();
                    for (const auto &[id, soundRef] : *scopedSounds)
                    {
                        const auto &sound = soundRef.get();
                        addShortcut(QStringLiteral("sound_") + QString::number(id), "Play " + sound.name,
                                    sound.hotkeys);
                    }
                }

                if (!forceThisPass && signature == lastSignature)
                {
                    forceThisPass = false;
                    continue;
                }
                forceThisPass = false;

                if (shortcuts.empty())
                {
                    closeSession();
                    lastSignature = signature;
                    continue;
                }

                const bool reusedSession = !sessionHandle.path().isEmpty();
                if (!reusedSession)
                {
                    auto session = createSession();
                    if (!session)
                    {
                        continue;
                    }
                    sessionHandle = *session;
                    ensureActivationSignal();
                }

                bool bound = bindShortcuts(shortcuts);
                if (!bound && reusedSession)
                {
                    closeSession();
                    if (auto session = createSession())
                    {
                        sessionHandle = *session;
                        ensureActivationSignal();
                        bound = bindShortcuts(shortcuts);
                    }
                }

                if (bound)
                {
                    actionKeys = std::move(newActionKeys);
                    lastSignature = signature;
                    Fancy::fancy.logTime().success()
                        << "Registered " << shortcuts.size() << " Wayland global shortcut action(s)" << std::endl;
                }
                else
                {
                    closeSession();
                }
            } while (pendingRefresh);
            refreshing = false;
        }

        std::size_t registeredCount() const
        {
            return actionKeys.size();
        }

        static bool isPortalAvailable()
        {
            return portalAvailable();
        }

      public slots:
        void onActivated(const QDBusObjectPath &session, const QString &shortcutId, qulonglong,
                         const QVariantMap &)
        {
            if (session.path() != sessionHandle.path() || !actionKeys.count(shortcutId))
            {
                return;
            }

            if (shortcutId == QLatin1String("stop"))
            {
                owner->triggerStopHotkey();
            }
            else if (shortcutId == QLatin1String("random"))
            {
                owner->triggerRandomHotkey();
            }
            else if (shortcutId.startsWith(QLatin1String("sound_")))
            {
                bool ok = false;
                const auto soundId = shortcutId.mid(6).toUInt(&ok);
                if (ok)
                {
                    owner->triggerSoundHotkey(soundId);
                }
            }
        }

        void onDeactivated(const QDBusObjectPath &, const QString &, qulonglong, const QVariantMap &)
        {
        }
    };

    std::unique_ptr<GlobalShortcutsPortal> globalShortcutsPortal;

    static std::string getQtKeyName(int key)
    {
        switch (key)
        {
            case Qt::Key_Control:
                return "Ctrl";
            case Qt::Key_Shift:
                return "Shift";
            case Qt::Key_Alt:
                return "Alt";
            case Qt::Key_Meta:
                return "Meta";
            case Qt::Key_Escape:
                return "Esc";
            case Qt::Key_Return:
            case Qt::Key_Enter:
                return "Enter";
            case Qt::Key_Backspace:
                return "Backspace";
            case Qt::Key_Tab:
                return "Tab";
            case Qt::Key_Space:
                return "Space";
            case Qt::Key_Delete:
                return "Delete";
            case Qt::Key_Insert:
                return "Insert";
            case Qt::Key_Home:
                return "Home";
            case Qt::Key_End:
                return "End";
            case Qt::Key_PageUp:
                return "PageUp";
            case Qt::Key_PageDown:
                return "PageDown";
            case Qt::Key_Left:
                return "Left";
            case Qt::Key_Right:
                return "Right";
            case Qt::Key_Up:
                return "Up";
            case Qt::Key_Down:
                return "Down";
            default:
                break;
        }

        auto name = QKeySequence(key).toString(QKeySequence::NativeText).toStdString();
        if (!name.empty())
        {
            return name;
        }

        return "KEY_" + std::to_string(key);
    }

    void Hotkeys::listen()
    {
        if (Helpers::isWaylandSession())
        {
            if (GlobalShortcutsPortal::isPortalAvailable())
            {
                Fancy::fancy.logTime().message()
                    << "Wayland session detected - using XDG GlobalShortcuts portal" << std::endl;
            }
            else
            {
                Fancy::fancy.logTime().warning()
                    << "Wayland session detected - XDG GlobalShortcuts portal is unavailable on this compositor"
                    << std::endl;
            }
            return;
        }

        static std::once_flag xThreadsOnce;
        std::call_once(xThreadsOnce, []() { XInitThreads(); });

        auto *displayenv = std::getenv("DISPLAY"); // NOLINT
        auto *x11Display = XOpenDisplay(displayenv);

        if (!x11Display)
        {
            Fancy::fancy.logTime().warning() << "DISPLAY is not set, defaulting to :0" << std::endl;
            if (!(x11Display = XOpenDisplay(":0")))
            {
                Fancy::fancy.logTime().failure() << "Could not open X11 Display" << std::endl;
                return;
            }
        }
        else
        {
            Fancy::fancy.logTime().message() << "Using DISPLAY " << displayenv << std::endl;
        }
        {
            std::lock_guard dlock(displayMutex);
            display = x11Display;
        }

        int major_op = 0, event_rtn = 0, ext_rtn = 0;
        if (!XQueryExtension(x11Display, "XInputExtension", &major_op, &event_rtn, &ext_rtn))
        {
            Fancy::fancy.logTime().failure() << "Failed to find XInputExtension" << std::endl;
            {
                std::lock_guard dlock(displayMutex);
                display = nullptr;
            }
            XCloseDisplay(x11Display);
            return;
        }

        ::Window root = DefaultRootWindow(x11Display); // NOLINT

        XIEventMask mask;
        mask.deviceid = XIAllMasterDevices;
        mask.mask_len = XIMaskLen(XI_LASTEVENT);
        mask.mask = static_cast<unsigned char *>(calloc(mask.mask_len, sizeof(char)));

        XISetMask(mask.mask, XI_RawKeyPress);
        XISetMask(mask.mask, XI_RawKeyRelease);
        XISetMask(mask.mask, XI_RawButtonPress);
        XISetMask(mask.mask, XI_RawButtonRelease);
        XISelectEvents(x11Display, root, &mask, 1);

        XSync(x11Display, 0);
        free(mask.mask);

        while (!kill)
        {
            if (XPending(x11Display) != 0)
            {
                XEvent event;
                XNextEvent(x11Display, &event);
                auto *cookie = reinterpret_cast<XGenericEventCookie *>(&event.xcookie);

                if (XGetEventData(x11Display, cookie))
                {
                    if (cookie->type == GenericEvent && cookie->extension == major_op &&
                        (cookie->evtype == XI_RawKeyPress || cookie->evtype == XI_RawKeyRelease ||
                         cookie->evtype == XI_RawButtonPress || cookie->evtype == XI_RawButtonRelease))
                    {
                        auto *data = reinterpret_cast<XIRawEvent *>(cookie->data);
                        auto key = data->detail;

                        if (key != 1)
                        {
                            if (cookie->evtype == XI_RawKeyPress || cookie->evtype == XI_RawButtonPress)
                            {
                                onKeyDown(key);
                            }
                            else if (cookie->evtype == XI_RawKeyRelease || cookie->evtype == XI_RawButtonRelease)
                            {
                                onKeyUp(key);
                            }
                        }
                    }
                    XFreeEventData(x11Display, cookie);
                }
            }
            else
            {
                std::this_thread::sleep_for(50ms);
            }
        }

        {
            std::lock_guard dlock(displayMutex);
            display = nullptr;
        }
        XCloseDisplay(x11Display);
    }

    std::string Hotkeys::getKeyName(const int &key)
    {
        if (Helpers::isWaylandSession())
        {
            return getQtKeyName(key);
        }

        std::lock_guard dlock(displayMutex);
        if (!display)
        {
            return "KEY_" + std::to_string(key);
        }

        // TODO(curve): There is no Keysym for the mouse buttons and I couldn't find any way to get the name for the
        // mouse buttons so they'll just be named KEY_1 (1 is the Keycode). Maybe someone will be able to help me but I
        // just can't figure it out

        KeySym s = XkbKeycodeToKeysym(display, key, 0, 0);

        if (s == NoSymbol)
        {
            return "KEY_" + std::to_string(key);
        }

        auto *str = XKeysymToString(s);
        if (str == nullptr)
        {
            return "KEY_" + std::to_string(key);
        }

        return str;
    }

    void Hotkeys::stop()
    {
        kill = true;
        globalShortcutsPortal.reset();
        if (listener.joinable())
        {
            listener.join();
        }
    }

    void Hotkeys::pressKeys(const std::vector<int> &keys)
    {
        std::lock_guard dlock(displayMutex);
        if (!display)
        {
            return;
        }

        {
            std::lock_guard klock(keysMutex);
            keysToPress = keys;
        }
        for (const auto &key : keys)
        {
            XTestFakeKeyEvent(display, key, True, 0);
        }
        XFlush(display);
    }

    void Hotkeys::releaseKeys(const std::vector<int> &keys)
    {
        std::lock_guard dlock(displayMutex);
        if (!display)
        {
            return;
        }

        {
            std::lock_guard klock(keysMutex);
            keysToPress.clear();
        }
        for (const auto &key : keys)
        {
            XTestFakeKeyEvent(display, key, False, 0);
        }
        XFlush(display);
    }

    void Hotkeys::refreshWaylandGlobalShortcuts(bool forceRegisterDefaults)
    {
        auto *app = QCoreApplication::instance();
        if (!Helpers::isWaylandSession() || !app)
        {
            return;
        }

        if (QThread::currentThread() != app->thread())
        {
            QMetaObject::invokeMethod(
                app, [this, forceRegisterDefaults] { refreshWaylandGlobalShortcuts(forceRegisterDefaults); },
                Qt::QueuedConnection);
            return;
        }

        if (!globalShortcutsPortal)
        {
            globalShortcutsPortal = std::make_unique<GlobalShortcutsPortal>(this);
        }

        globalShortcutsPortal->refresh(forceRegisterDefaults);
    }

    bool Hotkeys::isWaylandPortalAvailable() const
    {
        return Helpers::isWaylandSession() && GlobalShortcutsPortal::isPortalAvailable();
    }

    std::size_t Hotkeys::waylandRegisteredShortcutCount() const
    {
        return globalShortcutsPortal ? globalShortcutsPortal->registeredCount() : 0;
    }
} // namespace Objects
} // namespace Soundux

#include "x11.moc"

#endif
