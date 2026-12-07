#if defined(SOUNDUX_UI_QT)
#include "qt_window.hpp"
#include "dialogs.hpp"
#include "soundpad_dialogs.hpp"
#include <QAbstractSpinBox>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFileSystemWatcher>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMetaObject>
#include <QMimeData>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QShortcut>
#include <QSlider>
#include <QSocketNotifier>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QStyleHints>
#include <QSystemTrayIcon>
#include <QTabBar>
#include <QTextEdit>
#include <QThread>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cctype>
#include <core/global/globals.hpp>
#include <csignal>
#include <fancy.hpp>
#include <fcntl.h>
#include <filesystem>
#include <helper/audio/linux/pulseaudio/pulseaudio.hpp>
#include <helper/misc/misc.hpp>
#include <helper/version/check.hpp>
#include <sstream>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

namespace Soundux::Objects
{
    namespace
    {
        QString errorCodeMessage(Enums::ErrorCode error)
        {
            switch (error)
            {
                case Enums::ErrorCode::FailedToPlay:
                    return QStringLiteral("Failed to play sound");
                case Enums::ErrorCode::FailedToSeek:
                    return QStringLiteral("Failed to seek sound");
                case Enums::ErrorCode::FailedToPause:
                    return QStringLiteral("Failed to pause sound");
                case Enums::ErrorCode::FailedToRepeat:
                    return QStringLiteral("Failed to toggle repeat");
                case Enums::ErrorCode::FailedToResume:
                    return QStringLiteral("Failed to resume sound");
                case Enums::ErrorCode::FailedToMoveToSink:
                    return QStringLiteral("Failed to route audio to output application");
                case Enums::ErrorCode::SoundNotFound:
                    return QStringLiteral("Sound not found");
                case Enums::ErrorCode::FolderDoesNotExist:
                    return QStringLiteral("Folder does not exist");
                case Enums::ErrorCode::TabDoesNotExist:
                    return QStringLiteral("Tab does not exist");
                case Enums::ErrorCode::FailedToSetHotkey:
                    return QStringLiteral("Failed to set hotkey");
                case Enums::ErrorCode::FailedToStartPassthrough:
                    return QStringLiteral("Failed to start app passthrough");
                case Enums::ErrorCode::FailedToMoveBack:
                    return QStringLiteral("Failed to restore audio routing");
                case Enums::ErrorCode::FailedToMoveBackPassthrough:
                    return QStringLiteral("Failed to stop app passthrough");
                case Enums::ErrorCode::FailedToRevertDefaultSource:
                    return QStringLiteral("Failed to restore default microphone");
                case Enums::ErrorCode::FailedToSetDefaultSource:
                    return QStringLiteral("Failed to set Soundux as default device");
                case Enums::ErrorCode::YtdlNotFound:
                    return QStringLiteral("yt-dlp/youtube-dl or ffmpeg is not installed");
                case Enums::ErrorCode::YtdlInvalidUrl:
                    return QStringLiteral("Invalid URL");
                case Enums::ErrorCode::YtdlInvalidJson:
                    return QStringLiteral("Failed to parse downloader response");
                case Enums::ErrorCode::YtdlInformationUnknown:
                    return QStringLiteral("Failed to fetch media info");
                case Enums::ErrorCode::FailedToDelete:
                    return QStringLiteral("Failed to delete file");
                case Enums::ErrorCode::FailedToMute:
                    return QStringLiteral("Failed to mute/unmute microphone");
                case Enums::ErrorCode::FailedToSetCustomVolume:
                    return QStringLiteral("Failed to set custom volume");
            }
            return QStringLiteral("Unknown error");
        }

        QString formatMs(std::uint64_t ms)
        {
            const auto secsTotal = ms / 1000;
            const auto mins = secsTotal / 60;
            const auto secs = secsTotal % 60;
            return QStringLiteral("%1:%2").arg(mins).arg(secs, 2, 10, QLatin1Char('0'));
        }

        QIcon loadAppIcon()
        {
            std::error_code ec;
            auto exeDir = std::filesystem::canonical("/proc/self/exe", ec).parent_path();
            const std::vector<std::filesystem::path> candidates = {
                "/usr/share/pixmaps/soundux.png",
                "/app/share/icons/hicolor/256x256/apps/io.github.Soundux.png",
                exeDir / "assets" / "soundux.png",
                exeDir.parent_path() / "assets" / "soundux.png",
            };
            for (const auto &candidate : candidates)
            {
                if (std::filesystem::is_regular_file(candidate, ec))
                {
                    return QIcon(QString::fromStdString(candidate.string()));
                }
            }
            QIcon embedded(QStringLiteral(":/assets/soundux.png"));
            if (!embedded.isNull())
            {
                return embedded;
            }
            return QIcon::fromTheme(QStringLiteral("soundux"));
        }

        QIcon themeOrStandardIcon(const QString &themeName, QStyle::StandardPixmap fallback, QWidget *widget)
        {
            QIcon icon = QIcon::fromTheme(themeName);
            if (!icon.isNull())
            {
                return icon;
            }
            return widget ? widget->style()->standardIcon(fallback) : QIcon();
        }

        int unixSignalPipe[2] = {-1, -1};

        void handleUnixSignal(int)
        {
            if (unixSignalPipe[1] >= 0)
            {
                const char byte = 1;
                [[maybe_unused]] const auto written = ::write(unixSignalPipe[1], &byte, sizeof(byte));
            }
        }

        void closeUnixSignalPipe()
        {
            std::signal(SIGINT, SIG_DFL);
            std::signal(SIGTERM, SIG_DFL);
            for (int &fd : unixSignalPipe)
            {
                if (fd >= 0)
                {
                    ::close(fd);
                    fd = -1;
                }
            }
        }

        bool isSupportedAudioPath(const std::filesystem::path &path)
        {
            auto ext = path.extension().u8string();
            std::transform(ext.begin(), ext.end(), ext.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return ext == ".mp3" || ext == ".wav" || ext == ".flac" || ext == ".ogg";
        }

        bool isConvertibleAudioPath(const std::filesystem::path &path)
        {
            auto ext = path.extension().u8string();
            std::transform(ext.begin(), ext.end(), ext.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return ext == ".opus" || ext == ".m4a" || ext == ".aac" || ext == ".webm";
        }

        class MiddleClickPlayFilter : public QObject
        {
            std::function<void(const QPoint &)> handler;

          public:
            MiddleClickPlayFilter(std::function<void(const QPoint &)> onMiddleClick, QObject *parent = nullptr)
                : QObject(parent), handler(std::move(onMiddleClick))
            {
            }

          protected:
            bool eventFilter(QObject *watched, QEvent *event) override
            {
                if (event->type() == QEvent::MouseButtonPress)
                {
                    auto *me = static_cast<QMouseEvent *>(event);
                    if (me->button() == Qt::MiddleButton && handler)
                    {
                        handler(me->pos());
                        return true;
                    }
                }
                return QObject::eventFilter(watched, event);
            }
        };

        bool isTextInputWidget(QWidget *widget)
        {
            if (!widget)
            {
                return false;
            }
            if (qobject_cast<QLineEdit *>(widget) || qobject_cast<QPlainTextEdit *>(widget) ||
                qobject_cast<QTextEdit *>(widget) || qobject_cast<QAbstractSpinBox *>(widget))
            {
                return true;
            }
            if (auto *combo = qobject_cast<QComboBox *>(widget); combo && combo->isEditable())
            {
                return true;
            }
            return false;
        }

        class AppKeyFilter : public QObject
        {
            QMainWindow *mainWindow;

          public:
            explicit AppKeyFilter(QMainWindow *mainWindow, QObject *parent = nullptr)
                : QObject(parent), mainWindow(mainWindow)
            {
            }

          protected:
            bool eventFilter(QObject *watched, QEvent *event) override
            {
                if (!Helpers::isWaylandSession())
                {
                    return false;
                }
                if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease)
                {
                    return QObject::eventFilter(watched, event);
                }

                if (!mainWindow || !mainWindow->isActiveWindow() || QApplication::activeModalWidget() != nullptr ||
                    QApplication::activePopupWidget() != nullptr)
                {
                    return false;
                }

                auto *focus = QApplication::focusWidget();
                if ((focus && watched != focus) || (!focus && watched != mainWindow))
                {
                    return false;
                }

                if (isTextInputWidget(focus))
                {
                    return false;
                }

                auto *keyEvent = static_cast<QKeyEvent *>(event);
                if (keyEvent->isAutoRepeat())
                {
                    return false;
                }

                const int key = keyEvent->key();
                if (key == 0 || key == Qt::Key_unknown)
                {
                    return false;
                }

                if (event->type() == QEvent::KeyPress)
                {
                    Globals::gHotKeys.onKeyDown(key);
                }
                else
                {
                    Globals::gHotKeys.onKeyUp(key);
                }

                return false;
            }
        };

        class SounduxMainWindow : public QMainWindow
        {
            std::function<bool()> closeHandler;
            std::function<void(int, int)> resizeHandler;
            std::function<void(bool)> visibilityHandler;
            std::function<void(const QList<QUrl> &)> dropHandler;

          public:
            SounduxMainWindow(std::function<bool()> onClose, std::function<void(int, int)> onResize,
                              std::function<void(bool)> onVisibility,
                              std::function<void(const QList<QUrl> &)> onDrop)
                : closeHandler(std::move(onClose)), resizeHandler(std::move(onResize)),
                  visibilityHandler(std::move(onVisibility)), dropHandler(std::move(onDrop))
            {
                setAcceptDrops(true);
            }

          protected:
            void closeEvent(QCloseEvent *event) override
            {
                if (closeHandler && !closeHandler())
                {
                    event->ignore();
                    hide();
                    return;
                }
                event->accept();
                QApplication::quit();
            }

            void resizeEvent(QResizeEvent *event) override
            {
                QMainWindow::resizeEvent(event);
                if (resizeHandler)
                {
                    resizeHandler(width(), height());
                }
            }

            void showEvent(QShowEvent *event) override
            {
                QMainWindow::showEvent(event);
                if (visibilityHandler)
                {
                    visibilityHandler(true);
                }
            }

            void hideEvent(QHideEvent *event) override
            {
                QMainWindow::hideEvent(event);
                if (visibilityHandler)
                {
                    visibilityHandler(false);
                }
            }

            void dragEnterEvent(QDragEnterEvent *event) override
            {
                if (!event->mimeData() || !event->mimeData()->hasUrls())
                {
                    return;
                }

                std::error_code ec;
                for (const auto &url : event->mimeData()->urls())
                {
                    if (!url.isLocalFile())
                    {
                        continue;
                    }
                    const std::filesystem::path path(url.toLocalFile().toStdString());
                    if (std::filesystem::is_directory(path, ec) ||
                        (std::filesystem::is_regular_file(path, ec) &&
                         (isSupportedAudioPath(path) || isConvertibleAudioPath(path))))
                    {
                        event->acceptProposedAction();
                        return;
                    }
                }
            }

            void dropEvent(QDropEvent *event) override
            {
                if (event->mimeData() && event->mimeData()->hasUrls() && dropHandler)
                {
                    dropHandler(event->mimeData()->urls());
                    event->acceptProposedAction();
                }
            }
        };
    } // namespace

    QtWindow::QtWindow() = default;

    QtWindow::~QtWindow()
    {
        shuttingDown = true;
        if (app)
        {
            stopAudioRefresh();
        }
        closeUnixSignalPipe();
    }

    void QtWindow::invokeOnMainThread(std::function<void()> fn)
    {
        std::unique_lock<std::mutex> lock(appMutex);
        if (shuttingDown || !app)
        {
            return;
        }
        if (QThread::currentThread() == app->thread())
        {
            lock.unlock();
            fn();
        }
        else
        {
            auto alive = aliveToken;
            QMetaObject::invokeMethod(
                app.get(),
                [this, alive, fn = std::move(fn)]() {
                    if (alive && alive->load() && !shuttingDown)
                    {
                        fn();
                    }
                },
                Qt::QueuedConnection);
        }
    }

    void QtWindow::setup()
    {
        Window::setup();

        app = std::make_unique<QApplication>(fakeArgc, fakeArgv);
        QGuiApplication::setApplicationName(QStringLiteral("Soundux"));
        QGuiApplication::setApplicationDisplayName(QStringLiteral("Soundux"));
        QGuiApplication::setApplicationVersion(QStringLiteral(SOUNDUX_VERSION));
        QGuiApplication::setDesktopFileName(QStringLiteral("soundux"));
        app->setWindowIcon(loadAppIcon());

        applyTheme();
        buildUi();
        setupTray();

        appKeyFilter = new AppKeyFilter(mainWindow.get(), app.get());
        app->installEventFilter(appKeyFilter);

        if (::pipe2(unixSignalPipe, O_NONBLOCK | O_CLOEXEC) == 0)
        {
            unixSignalNotifier = new QSocketNotifier(unixSignalPipe[0], QSocketNotifier::Read, app.get());
            QObject::connect(unixSignalNotifier, &QSocketNotifier::activated, app.get(), [this] {
                if (unixSignalNotifier)
                {
                    unixSignalNotifier->setEnabled(false);
                }
                char buf[16];
                while (::read(unixSignalPipe[0], buf, sizeof(buf)) > 0)
                {
                }
                if (app)
                {
                    app->quit();
                }
            });
            std::signal(SIGINT, handleUnixSignal);
            std::signal(SIGTERM, handleUnixSignal);
        }

        if (Globals::gSingleInstance && Globals::gSingleInstance->fd() >= 0)
        {
            const int listenFd = Globals::gSingleInstance->fd();
            instanceNotifier = new QSocketNotifier(listenFd, QSocketNotifier::Read, app.get());
            QObject::connect(instanceNotifier, &QSocketNotifier::activated, app.get(), [this, listenFd] {
                while (true)
                {
                    const int clientFd = ::accept4(listenFd, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
                    if (clientFd < 0)
                    {
                        break;
                    }
                    char buf[64];
                    [[maybe_unused]] const auto n = ::read(clientFd, buf, sizeof(buf));
                    ::close(clientFd);
                }
                show();
            });
        }

        if (auto pulseBackend = std::dynamic_pointer_cast<PulseAudio>(Globals::gAudioBackend))
        {
            switchOnConnectBanner->setVisible(pulseBackend->switchOnConnectPresent());
        }

        rebuildTabs();
        syncControlsFromSettings();
        rebuildSounds();

        if (Helpers::isWaylandSession())
        {
            Fancy::fancy.logTime().message() << "Native Qt6 Widgets Wayland UI initialized" << std::endl;
        }

        tabFolderWatcher = new QFileSystemWatcher(app.get());
        tabWatchDebounce = new QTimer(app.get());
        tabWatchDebounce->setSingleShot(true);
        tabWatchDebounce->setInterval(400);
        QObject::connect(tabFolderWatcher, &QFileSystemWatcher::directoryChanged, app.get(),
                         [this](const QString &changedDir) {
                             dirtyWatchedPaths.insert(changedDir.toStdString());
                             if (!dirtyWatchedPaths.empty() && tabWatchDebounce)
                             {
                                 tabWatchDebounce->start();
                             }
                         });
        QObject::connect(tabWatchDebounce, &QTimer::timeout, app.get(), [this] {
            if (shuttingDown)
            {
                return;
            }
            const auto dirty = std::move(dirtyWatchedPaths);
            dirtyWatchedPaths.clear();
            bool refreshed = false;
            for (const auto &tab : Globals::gData.getTabs())
            {
                for (const auto &p : dirty)
                {
                    std::error_code ec;
                    if (tab.path == p || std::filesystem::equivalent(tab.path, p, ec))
                    {
                        refreshTab(tab.id);
                        refreshed = true;
                        break;
                    }
                }
            }
            if (refreshed)
            {
                rebuildTabs();
                rebuildSounds();
            }
        });
        syncTabFolderWatcher();

        Globals::gHotKeys.refreshWaylandGlobalShortcuts();
        refreshAudioApps(true);
        setupAudioRefresh();
        checkVersionAsync();
    }

    void QtWindow::applyTheme()
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        if (auto *hints = QGuiApplication::styleHints())
        {
            switch (Globals::gSettings.theme)
            {
                case Enums::Theme::Dark:
                    hints->setColorScheme(Qt::ColorScheme::Dark);
                    break;
                case Enums::Theme::Light:
                    hints->setColorScheme(Qt::ColorScheme::Light);
                    break;
                case Enums::Theme::System:
                default:
                    hints->unsetColorScheme();
                    break;
            }
        }
#endif
    }

    void QtWindow::buildMenuBar()
    {
        auto *mb = mainWindow->menuBar();

        auto *fileMenu = mb->addMenu(QObject::tr("&File"));
        fileMenu->addAction(themeOrStandardIcon(QStringLiteral("folder-new"), QStyle::SP_DirIcon, mainWindow.get()),
                            QObject::tr("&Add Folder Tab..."), QKeySequence::AddTab,
                            [this] { handleAddTabResult(addTab()); });
        fileMenu->addAction(
            themeOrStandardIcon(QStringLiteral("view-refresh"), QStyle::SP_BrowserReload, mainWindow.get()),
            QObject::tr("&Refresh Current Tab"), QKeySequence::Refresh, [this] {
                if (!Globals::gData.isOnFavorites && !Globals::gData.getTabs().empty())
                {
                    refreshTabById(Globals::gSettings.selectedTab);
                }
            });
        fileMenu->addAction(
            themeOrStandardIcon(QStringLiteral("document-open-folder"), QStyle::SP_DirOpenIcon, mainWindow.get()),
            QObject::tr("&Open Current Folder"), [this] {
                if (auto tab = Globals::gData.getTab(Globals::gSettings.selectedTab))
                {
                    QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(tab->path)));
                }
            });
        fileMenu->addSeparator();
        fileMenu->addAction(
            themeOrStandardIcon(QStringLiteral("configure"), QStyle::SP_FileDialogDetailedView, mainWindow.get()),
            QObject::tr("&Preferences..."), QKeySequence::Preferences, [this] {
                if (!settingsDialog)
                {
                    settingsDialog = new SettingsDialog(this, trayAvailable, mainWindow.get());
                }
                settingsDialog->refreshValues();
                settingsDialog->show();
                settingsDialog->raise();
                settingsDialog->activateWindow();
            });
        fileMenu->addSeparator();
        fileMenu->addAction(themeOrStandardIcon(QStringLiteral("application-exit"), QStyle::SP_DialogCloseButton,
                                                mainWindow.get()),
                            QObject::tr("&Quit"), QKeySequence::Quit, [this] { app->quit(); });

        auto *audioMenu = mb->addMenu(QObject::tr("&Audio"));
        audioMenu->addAction(
            themeOrStandardIcon(QStringLiteral("media-playlist-shuffle"), QStyle::SP_MediaSeekForward,
                                mainWindow.get()),
            QObject::tr("Play &Random Sound"), QKeySequence(QStringLiteral("Ctrl+R")), [this] {
                if (auto ps = playRandomSound())
                {
                    addOrUpdatePlayingRow(*ps);
                }
            });
        audioMenu->addAction(
            themeOrStandardIcon(QStringLiteral("media-playback-stop"), QStyle::SP_MediaStop, mainWindow.get()),
            QObject::tr("&Stop All Sounds"), [this] {
                stopSounds();
                clearPlayingRows();
            });
        audioMenu->addAction(
            themeOrStandardIcon(QStringLiteral("audio-card"), QStyle::SP_MediaVolume, mainWindow.get()),
            QObject::tr("App &Passthrough..."), QKeySequence(QStringLiteral("Ctrl+G")), [this] {
                if (!passthroughDialog)
                {
                    passthroughDialog = new PassthroughDialog(this, mainWindow.get());
                }
                passthroughDialog->refreshList();
                passthroughDialog->show();
                passthroughDialog->raise();
                passthroughDialog->activateWindow();
            });
        audioMenu->addAction(
            themeOrStandardIcon(QStringLiteral("view-refresh"), QStyle::SP_BrowserReload, mainWindow.get()),
            QObject::tr("&Refresh Audio Applications"), [this] { refreshAudioApps(true); });

        auto *toolsMenu = mb->addMenu(QObject::tr("&Tools"));
        toolsMenu->addAction(
            themeOrStandardIcon(QStringLiteral("media-record"), QStyle::SP_DialogNoButton, mainWindow.get()),
            QObject::tr("&Audio Recorder..."), [this] { openRecorderDialog(); });
        toolsMenu->addAction(QObject::tr("&Hotkey Overview..."), QKeySequence(QStringLiteral("Ctrl+K")),
                             [this] { openHotkeyOverview(); });
        toolsMenu->addAction(
            themeOrStandardIcon(QStringLiteral("download"), QStyle::SP_ArrowDown, mainWindow.get()),
            QObject::tr("&Downloader (yt-dlp / youtube-dl)..."), [this] {
                if (!downloaderDialog)
                {
                    downloaderDialog = new DownloaderDialog(this, mainWindow.get());
                }
                downloaderDialog->show();
                downloaderDialog->raise();
                downloaderDialog->activateWindow();
            });

        auto *helpMenu = mb->addMenu(QObject::tr("&Help"));
        helpMenu->addAction(QObject::tr("Releases Page"), [] {
            QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/7pxvr/Soundux-mod/releases")));
        });
        helpMenu->addAction(QObject::tr("About & Soundux Info..."), [this] {
            if (!settingsDialog)
            {
                settingsDialog = new SettingsDialog(this, trayAvailable, mainWindow.get());
            }
            settingsDialog->refreshValues();
            settingsDialog->show();
            settingsDialog->raise();
            settingsDialog->activateWindow();
        });
    }

    void QtWindow::buildUi()
    {
        mainWindow = std::make_unique<SounduxMainWindow>(
            [this]() -> bool {
                // Return false to minimize to tray instead of quitting
                return !(trayAvailable && Globals::gSettings.minimizeToTray);
            },
            [](int w, int h) {
                if (w >= 400 && h >= 300)
                {
                    Globals::gData.width = w;
                    Globals::gData.height = h;
                }
            },
            [this](bool visible) {
                if (trayShowHideAction)
                {
                    trayShowHideAction->setText(visible ? QObject::tr("Hide Soundux") : QObject::tr("Show Soundux"));
                }
            },
            [this](const QList<QUrl> &urls) { handleDroppedUrls(urls); });

        mainWindow->setWindowTitle(QStringLiteral("Soundux"));
        mainWindow->setWindowIcon(loadAppIcon());
        mainWindow->setMinimumSize(680, 460);
        mainWindow->resize(std::max(720, Globals::gData.width), std::max(480, Globals::gData.height));

        buildMenuBar();

        // ---- Toolbar ----
        auto *toolbar = mainWindow->addToolBar(QObject::tr("Main"));
        toolbar->setMovable(false);
        toolbar->setFloatable(false);
        toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

        searchEdit = new QLineEdit(toolbar);
        searchEdit->setPlaceholderText(QObject::tr("Search sounds... (Ctrl+F)"));
        searchEdit->setClearButtonEnabled(true);
        searchEdit->setMinimumWidth(180);
        searchEdit->setMaximumWidth(280);
        searchEdit->addAction(QIcon::fromTheme(QStringLiteral("edit-find")), QLineEdit::LeadingPosition);
        toolbar->addWidget(searchEdit);

        searchAllTabsBtn = new QToolButton(toolbar);
        searchAllTabsBtn->setText(QObject::tr("All Tabs"));
        searchAllTabsBtn->setCheckable(true);
        searchAllTabsBtn->setChecked(true);
        searchAllTabsBtn->setAutoRaise(true);
        searchAllTabsBtn->setToolTip(QObject::tr("Search across all folder tabs instead of only the current tab"));
        toolbar->addWidget(searchAllTabsBtn);

        auto *spacer = new QWidget(toolbar);
        spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        toolbar->addWidget(spacer);

        sequenceModeCombo = new QComboBox(toolbar);
        sequenceModeCombo->addItems(
            {QObject::tr("Single"), QObject::tr("Play Next"), QObject::tr("Loop Tab")});
        sequenceModeCombo->setToolTip(QObject::tr("Playback sequence mode"));
        toolbar->addWidget(sequenceModeCombo);

        sortModeCombo = new QComboBox(toolbar);
        sortModeCombo->addItems(
            {QObject::tr("Newest first"), QObject::tr("Oldest first"), QObject::tr("A → Z"), QObject::tr("Z → A")});
        sortModeCombo->setToolTip(QObject::tr("Sort sounds"));
        toolbar->addWidget(sortModeCombo);

        viewModeCombo = new QComboBox(toolbar);
        viewModeCombo->addItems({QObject::tr("List"), QObject::tr("Grid"), QObject::tr("Launchpad")});
        viewModeCombo->setToolTip(QObject::tr("View mode"));
        toolbar->addWidget(viewModeCombo);

        toolbar->addSeparator();

        auto *randomAct = toolbar->addAction(
            themeOrStandardIcon(QStringLiteral("media-playlist-shuffle"), QStyle::SP_MediaSeekForward, mainWindow.get()),
            QObject::tr("Random"));
        randomAct->setToolTip(QObject::tr("Play a random sound from the active tab (Ctrl+R)"));
        auto *recordAct = toolbar->addAction(
            themeOrStandardIcon(QStringLiteral("media-record"), QStyle::SP_MediaPlay, mainWindow.get()),
            QObject::tr("Record"));
        recordAct->setToolTip(QObject::tr("Record audio clip into active tab"));
        auto *passthroughAct =
            toolbar->addAction(themeOrStandardIcon(QStringLiteral("audio-card"), QStyle::SP_MediaVolume, mainWindow.get()),
                               QObject::tr("Passthrough"));
        auto *downloadAct =
            toolbar->addAction(themeOrStandardIcon(QStringLiteral("download"), QStyle::SP_ArrowDown, mainWindow.get()),
                               QObject::tr("Download"));
        auto *settingsAct = toolbar->addAction(
            themeOrStandardIcon(QStringLiteral("configure"), QStyle::SP_FileDialogDetailedView, mainWindow.get()),
            QObject::tr("Settings"));

        QObject::connect(randomAct, &QAction::triggered, mainWindow.get(), [this] {
            if (auto ps = playRandomSound())
            {
                addOrUpdatePlayingRow(*ps);
            }
        });
        QObject::connect(recordAct, &QAction::triggered, mainWindow.get(), [this] { openRecorderDialog(); });

        QObject::connect(passthroughAct, &QAction::triggered, mainWindow.get(), [this] {
            if (!passthroughDialog)
            {
                passthroughDialog = new PassthroughDialog(this, mainWindow.get());
            }
            passthroughDialog->refreshList();
            passthroughDialog->show();
            passthroughDialog->raise();
            passthroughDialog->activateWindow();
        });
        QObject::connect(downloadAct, &QAction::triggered, mainWindow.get(), [this] {
            if (!downloaderDialog)
            {
                downloaderDialog = new DownloaderDialog(this, mainWindow.get());
            }
            downloaderDialog->show();
            downloaderDialog->raise();
            downloaderDialog->activateWindow();
        });
        QObject::connect(settingsAct, &QAction::triggered, mainWindow.get(), [this] {
            if (!settingsDialog)
            {
                settingsDialog = new SettingsDialog(this, trayAvailable, mainWindow.get());
            }
            settingsDialog->refreshValues();
            settingsDialog->show();
            settingsDialog->raise();
            settingsDialog->activateWindow();
        });

        // ---- Central Widget ----
        auto *central = new QWidget(mainWindow.get());
        auto *mainLayout = new QVBoxLayout(central);
        mainLayout->setContentsMargins(6, 6, 6, 6);
        mainLayout->setSpacing(6);

        // Update Banner
        updateBanner = new QFrame(central);
        updateBanner->setFrameShape(QFrame::StyledPanel);
        updateBanner->setVisible(false);
        auto *updLayout = new QHBoxLayout(updateBanner);
        updLayout->setContentsMargins(8, 4, 8, 4);
        updateBannerLabel = new QLabel(updateBanner);
        auto *updBtn = new QPushButton(QObject::tr("Update Now"), updateBanner);
        auto *updDismiss = new QToolButton(updateBanner);
        updDismiss->setIcon(mainWindow->style()->standardIcon(QStyle::SP_TitleBarCloseButton));
        updDismiss->setAutoRaise(true);
        updLayout->addWidget(updateBannerLabel, 1);
        updLayout->addWidget(updBtn);
        updLayout->addWidget(updDismiss);
        mainLayout->addWidget(updateBanner);

        QObject::connect(updBtn, &QPushButton::clicked, mainWindow.get(), [] {
            QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/7pxvr/Soundux-mod/releases")));
        });
        QObject::connect(updDismiss, &QToolButton::clicked, updateBanner, &QWidget::hide);

        // PulseAudio switch-on-connect banner
        switchOnConnectBanner = new QFrame(central);
        switchOnConnectBanner->setFrameShape(QFrame::StyledPanel);
        switchOnConnectBanner->setVisible(false);
        auto *socLayout = new QHBoxLayout(switchOnConnectBanner);
        socLayout->setContentsMargins(8, 4, 8, 4);
        auto *socLabel = new QLabel(
            QObject::tr("PulseAudio module-switch-on-connect is loaded and may interfere with Soundux routing."),
            switchOnConnectBanner);
        socLabel->setWordWrap(true);
        auto *socBtn = new QPushButton(QObject::tr("Unload Module"), switchOnConnectBanner);
        socLayout->addWidget(socLabel, 1);
        socLayout->addWidget(socBtn);
        mainLayout->addWidget(switchOnConnectBanner);

        QObject::connect(socBtn, &QPushButton::clicked, mainWindow.get(), [this] {
            if (auto pulseBackend = std::dynamic_pointer_cast<PulseAudio>(Globals::gAudioBackend))
            {
                pulseBackend->unloadSwitchOnConnect();
                switchOnConnectBanner->setVisible(false);
            }
        });

        // ---- Tab Bar Row ----
        auto *tabRow = new QHBoxLayout();
        tabRow->setContentsMargins(0, 0, 0, 0);
        tabRow->setSpacing(4);

        favoritesBtn = new QToolButton(central);
        favoritesBtn->setText(QObject::tr("Favorites"));
        favoritesBtn->setIcon(QIcon::fromTheme(QStringLiteral("starred")));
        favoritesBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        favoritesBtn->setCheckable(true);
        favoritesBtn->setAutoRaise(true);
        tabRow->addWidget(favoritesBtn);

        tabBar = new QTabBar(central);
        tabBar->setExpanding(false);
        tabBar->setMovable(true);
        tabBar->setUsesScrollButtons(true);
        tabBar->setDrawBase(false);
        tabBar->setContextMenuPolicy(Qt::CustomContextMenu);
        tabRow->addWidget(tabBar);

        auto *addTabBtn = new QToolButton(central);
        addTabBtn->setIcon(themeOrStandardIcon(QStringLiteral("list-add"), QStyle::SP_FileDialogNewFolder, central));
        addTabBtn->setToolTip(QObject::tr("Add folder tab"));
        addTabBtn->setAutoRaise(true);
        tabRow->addWidget(addTabBtn);
        tabRow->addStretch(1);

        mainLayout->addLayout(tabRow);

        // ---- Sound Views Stack ----
        viewStack = new QStackedWidget(central);

        // List View (QTreeWidget)
        listTree = new QTreeWidget(viewStack);
        listTree->setColumnCount(4);
        listTree->setHeaderLabels({QObject::tr("Sound"), QObject::tr("Hotkey"), QObject::tr("Volume"), QStringLiteral("★")});
        listTree->setRootIsDecorated(false);
        listTree->setAlternatingRowColors(true);
        listTree->setSelectionMode(QAbstractItemView::SingleSelection);
        listTree->setUniformRowHeights(true);
        listTree->setContextMenuPolicy(Qt::CustomContextMenu);
        listTree->header()->setStretchLastSection(false);
        listTree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        listTree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        listTree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        listTree->header()->setSectionResizeMode(3, QHeaderView::Fixed);
        listTree->header()->resizeSection(3, 34);
        viewStack->addWidget(listTree);

        // Grid / Launchpad View (QListWidget)
        gridList = new QListWidget(viewStack);
        gridList->setViewMode(QListView::IconMode);
        gridList->setResizeMode(QListView::Adjust);
        gridList->setMovement(QListView::Static);
        gridList->setWrapping(true);
        gridList->setWordWrap(true);
        gridList->setSpacing(6);
        gridList->setSelectionMode(QAbstractItemView::SingleSelection);
        gridList->setContextMenuPolicy(Qt::CustomContextMenu);
        viewStack->addWidget(gridList);

        // Empty State Page (index 2)
        emptyStatePage = new QWidget(viewStack);
        auto *emptyLayout = new QVBoxLayout(emptyStatePage);
        emptyLayout->addStretch(1);
        emptyStateLabel = new QLabel(emptyStatePage);
        emptyStateLabel->setAlignment(Qt::AlignCenter);
        emptyStateLabel->setWordWrap(true);
        emptyLayout->addWidget(emptyStateLabel);

        emptyStateAddBtn = new QPushButton(
            themeOrStandardIcon(QStringLiteral("list-add"), QStyle::SP_FileDialogNewFolder, emptyStatePage),
            QObject::tr("Add Folder Tab..."), emptyStatePage);
        emptyLayout->addWidget(emptyStateAddBtn, 0, Qt::AlignCenter);
        emptyLayout->addStretch(1);
        viewStack->addWidget(emptyStatePage);

        mainLayout->addWidget(viewStack, 1);

        // ---- Currently Playing Strip ----
        playingFrame = new QFrame(central);
        playingFrame->setFrameShape(QFrame::StyledPanel);
        playingFrame->setVisible(false);
        playingLayout = new QVBoxLayout(playingFrame);
        playingLayout->setContentsMargins(8, 6, 8, 6);
        playingLayout->setSpacing(4);
        mainLayout->addWidget(playingFrame);

        // ---- Bottom Controls (Two-Column Split: Outputs | Stacked Mixer) ----
        auto *bottomFrame = new QFrame(central);
        bottomFrame->setFrameShape(QFrame::StyledPanel);
        auto *bottomLayout = new QHBoxLayout(bottomFrame);
        bottomLayout->setContentsMargins(10, 8, 10, 8);
        bottomLayout->setSpacing(12);

        // Left: Output Applications
        auto *outputCol = new QVBoxLayout();
        outputCol->setContentsMargins(0, 0, 0, 0);
        outputCol->setSpacing(4);

        auto *outputHeaderRow = new QHBoxLayout();
        outputHeaderRow->setContentsMargins(0, 0, 0, 0);
        outputHeaderRow->setSpacing(6);
        outputsHeaderLabel = new QLabel(QObject::tr("Output:"), bottomFrame);
        outputHeaderRow->addWidget(outputsHeaderLabel);

        auto *refreshOutputsBtn = new QToolButton(bottomFrame);
        refreshOutputsBtn->setIcon(
            themeOrStandardIcon(QStringLiteral("view-refresh"), QStyle::SP_BrowserReload, bottomFrame));
        refreshOutputsBtn->setToolTip(QObject::tr("Refresh audio applications"));
        refreshOutputsBtn->setAutoRaise(true);
        refreshOutputsBtn->setIconSize(QSize(14, 14));
        outputHeaderRow->addWidget(refreshOutputsBtn);

        defaultMicBtn = new QToolButton(bottomFrame);
        defaultMicBtn->setText(QObject::tr("Default Mic"));
        defaultMicBtn->setCheckable(true);
        defaultMicBtn->setToolTip(
            QObject::tr("Route audio through Soundux as default microphone (all voice apps). Uncheck to select "
                        "individual apps."));
        outputHeaderRow->addWidget(defaultMicBtn);

        routingModeCombo = new QComboBox(bottomFrame);
        routingModeCombo->addItems(
            {QObject::tr("Speakers + Mic"), QObject::tr("Speakers Only"), QObject::tr("Mic Only")});
        routingModeCombo->setToolTip(QObject::tr("Where sounds are routed (Shift+Click or Middle-Click previews locally)"));
        outputHeaderRow->addWidget(routingModeCombo);

        liveStatusLabel = new QLabel(QObject::tr("Idle"), bottomFrame);
        liveStatusLabel->setAlignment(Qt::AlignCenter);
        liveStatusLabel->setMinimumWidth(68);
        outputHeaderRow->addWidget(liveStatusLabel);

        outputHeaderRow->addStretch(1);
        outputCol->addLayout(outputHeaderRow);

        auto *outputsScroll = new QScrollArea(bottomFrame);
        outputsScroll->setFrameShape(QFrame::NoFrame);
        outputsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        outputsScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        outputsScroll->setWidgetResizable(true);
        outputsScroll->setFixedHeight(32);
        outputsScroll->viewport()->setAutoFillBackground(false);

        outputsContainer = new QWidget(outputsScroll);
        outputsContainer->setAutoFillBackground(false);
        outputsLayout = new QHBoxLayout(outputsContainer);
        outputsLayout->setContentsMargins(0, 0, 0, 0);
        outputsLayout->setSpacing(6);
        outputsLayout->addStretch();
        outputsScroll->setWidget(outputsContainer);
        outputCol->addWidget(outputsScroll);

        bottomLayout->addLayout(outputCol, 3);

        // Vertical Divider
        auto *divider = new QFrame(bottomFrame);
        divider->setFrameShape(QFrame::VLine);
        divider->setFrameShadow(QFrame::Sunken);
        bottomLayout->addWidget(divider);

        // Right: Stacked Local / Remote Sliders + Aligned Sync / Stop All
        auto *mixerGrid = new QGridLayout();
        mixerGrid->setContentsMargins(0, 0, 0, 0);
        mixerGrid->setHorizontalSpacing(8);
        mixerGrid->setVerticalSpacing(4);
        mixerGrid->setColumnStretch(1, 1);

        localMuteBtn = new QToolButton(bottomFrame);
        localMuteBtn->setText(QObject::tr("Local:"));
        localMuteBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        localMuteBtn->setCheckable(true);
        localMuteBtn->setAutoRaise(true);
        localMuteBtn->setToolTip(QObject::tr("Click to mute/unmute local playback"));
        localVolSlider = new QSlider(Qt::Horizontal, bottomFrame);
        localVolSlider->setRange(0, 100);
        localVolSlider->setMinimumWidth(130);
        localVolLabel = new QLabel(QStringLiteral("50%"), bottomFrame);
        localVolLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        localVolLabel->setMinimumWidth(36);

        syncVolBtn = new QPushButton(QObject::tr("Sync"), bottomFrame);
        syncVolBtn->setCheckable(true);
        syncVolBtn->setToolTip(QObject::tr("Sync local and remote volumes"));

        remoteMuteBtn = new QToolButton(bottomFrame);
        remoteMuteBtn->setText(QObject::tr("Remote:"));
        remoteMuteBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        remoteMuteBtn->setCheckable(true);
        remoteMuteBtn->setAutoRaise(true);
        remoteMuteBtn->setToolTip(QObject::tr("Click to mute/unmute remote (call) playback"));
        remoteVolSlider = new QSlider(Qt::Horizontal, bottomFrame);
        remoteVolSlider->setRange(0, 100);
        remoteVolSlider->setMinimumWidth(130);
        remoteVolLabel = new QLabel(QStringLiteral("100%"), bottomFrame);
        remoteVolLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        remoteVolLabel->setMinimumWidth(36);

        auto *playbackBtnsRow = new QHBoxLayout();
        playbackBtnsRow->setContentsMargins(0, 0, 0, 0);
        playbackBtnsRow->setSpacing(4);

        pauseAllBtn = new QPushButton(
            themeOrStandardIcon(QStringLiteral("media-playback-pause"), QStyle::SP_MediaPause, bottomFrame),
            QObject::tr("Pause"), bottomFrame);
        pauseAllBtn->setEnabled(false);
        pauseAllBtn->setToolTip(QObject::tr("Pause / resume all playing sounds (Space)"));

        stopAllBtn = new QPushButton(
            themeOrStandardIcon(QStringLiteral("media-playback-stop"), QStyle::SP_MediaStop, bottomFrame),
            QObject::tr("Stop"), bottomFrame);
        stopAllBtn->setEnabled(false);
        stopAllBtn->setToolTip(QObject::tr("Stop all playing sounds"));

        playbackBtnsRow->addWidget(pauseAllBtn);
        playbackBtnsRow->addWidget(stopAllBtn);

        mixerGrid->addWidget(localMuteBtn, 0, 0);
        mixerGrid->addWidget(localVolSlider, 0, 1);
        mixerGrid->addWidget(localVolLabel, 0, 2);
        mixerGrid->addWidget(syncVolBtn, 0, 3);

        mixerGrid->addWidget(remoteMuteBtn, 1, 0);
        mixerGrid->addWidget(remoteVolSlider, 1, 1);
        mixerGrid->addWidget(remoteVolLabel, 1, 2);
        mixerGrid->addLayout(playbackBtnsRow, 1, 3);

        bottomLayout->addLayout(mixerGrid, 2);
        mainLayout->addWidget(bottomFrame);

        mainWindow->setCentralWidget(central);

        // ---- Status Bar ----
        backendStatusLabel = new QLabel(mainWindow.get());
        mainWindow->statusBar()->addPermanentWidget(backendStatusLabel);

        // ---- Shortcuts ----
        auto *findShortcut = new QShortcut(QKeySequence::Find, mainWindow.get());
        QObject::connect(findShortcut, &QShortcut::activated, mainWindow.get(), [this] {
            searchEdit->setFocus();
            searchEdit->selectAll();
        });
        auto *spaceShortcut = new QShortcut(QKeySequence(Qt::Key_Space), mainWindow.get());
        QObject::connect(spaceShortcut, &QShortcut::activated, mainWindow.get(), [this] {
            if (!searchEdit->hasFocus())
            {
                toggleSoundPlayback();
                for (const auto &ps : Globals::gAudio.getPlayingSounds())
                {
                    if (!isGroupedRemoteSound(ps.id))
                    {
                        updatePlayingRowProgress(ps);
                    }
                }
                updateLiveAndPlaybackControls();
            }
        });

        // ---- Signal Wiring ----
        QObject::connect(searchEdit, &QLineEdit::textChanged, mainWindow.get(), [this] { rebuildSounds(); });
        QObject::connect(searchAllTabsBtn, &QToolButton::toggled, mainWindow.get(), [this] { rebuildSounds(); });

        QObject::connect(sequenceModeCombo, qOverload<int>(&QComboBox::activated), mainWindow.get(), [this](int idx) {
            auto next = Globals::gSettings;
            next.sequenceMode = static_cast<Enums::SequenceMode>(idx);
            applySettingsFromUi(next);
        });

        QObject::connect(defaultMicBtn, &QToolButton::toggled, mainWindow.get(), [this](bool checked) {
            auto next = Globals::gSettings;
            next.useAsDefaultDevice = checked;
            applySettingsFromUi(next);
        });

        QObject::connect(routingModeCombo, qOverload<int>(&QComboBox::activated), mainWindow.get(), [this](int idx) {
            auto next = Globals::gSettings;
            next.playbackMode = static_cast<Enums::PlaybackMode>(idx);
            applySettingsFromUi(next);
        });

        QObject::connect(localMuteBtn, &QToolButton::toggled, mainWindow.get(), [this](bool muted) {
            auto next = Globals::gSettings;
            next.localMuted = muted;
            applySettingsFromUi(next);
        });
        QObject::connect(remoteMuteBtn, &QToolButton::toggled, mainWindow.get(), [this](bool muted) {
            auto next = Globals::gSettings;
            next.remoteMuted = muted;
            applySettingsFromUi(next);
        });
        QObject::connect(pauseAllBtn, &QPushButton::clicked, mainWindow.get(), [this] {
            toggleSoundPlayback();
            for (const auto &ps : Globals::gAudio.getPlayingSounds())
            {
                if (!isGroupedRemoteSound(ps.id))
                {
                    updatePlayingRowProgress(ps);
                }
            }
            updateLiveAndPlaybackControls();
        });
        QObject::connect(searchEdit, &QLineEdit::returnPressed, mainWindow.get(), [this] {
            if (listTree->topLevelItemCount() > 0)
            {
                const auto id = listTree->topLevelItem(0)->data(0, Qt::UserRole).toUInt();
                if (auto ps = playSound(id))
                {
                    addOrUpdatePlayingRow(*ps);
                }
            }
        });

        QObject::connect(viewModeCombo, qOverload<int>(&QComboBox::activated), mainWindow.get(), [this](int idx) {
            auto next = Globals::gSettings;
            next.viewMode = static_cast<Enums::ViewMode>(idx);
            applySettingsFromUi(next);
        });

        QObject::connect(favoritesBtn, &QToolButton::clicked, mainWindow.get(), [this] {
            setIsOnFavorites(true);
            favoritesBtn->setChecked(true);
            sortModeCombo->setEnabled(false);
            rebuildSounds();
        });

        auto activateTabIndex = [this](int idx) {
            if (idx < 0)
            {
                return;
            }
            setIsOnFavorites(false);
            favoritesBtn->setChecked(false);
            sortModeCombo->setEnabled(true);
            if (Globals::gSettings.selectedTab != static_cast<std::uint32_t>(idx))
            {
                auto next = Globals::gSettings;
                next.selectedTab = static_cast<std::uint32_t>(idx);
                applySettingsFromUi(next);
                syncControlsFromSettings();
            }
            rebuildSounds();
        };

        QObject::connect(tabBar, &QTabBar::tabBarClicked, mainWindow.get(), activateTabIndex);
        QObject::connect(tabBar, &QTabBar::currentChanged, mainWindow.get(), activateTabIndex);

        QObject::connect(tabBar, &QTabBar::tabMoved, mainWindow.get(), [this](int from, int to) {
            auto tabs = Globals::gData.getTabs();
            if (from < 0 || to < 0 || from >= static_cast<int>(tabs.size()) || to >= static_cast<int>(tabs.size()))
            {
                return;
            }
            std::vector<int> order;
            order.reserve(tabs.size());
            for (const auto &t : tabs)
            {
                order.emplace_back(static_cast<int>(t.id));
            }
            const int moved = order[from];
            order.erase(order.begin() + from);
            order.insert(order.begin() + to, moved);
            changeTabOrder(order);
            Globals::gSettings.selectedTab = static_cast<std::uint32_t>(to);
            QTimer::singleShot(0, tabBar, [this] {
                if (!shuttingDown)
                {
                    rebuildTabs();
                    rebuildSounds();
                }
            });
        });

        QObject::connect(tabBar, &QWidget::customContextMenuRequested, mainWindow.get(), [this](const QPoint &pos) {
            const int idx = tabBar->tabAt(pos);
            if (idx < 0)
            {
                return;
            }
            QMenu menu(tabBar);
            menu.addAction(QObject::tr("Refresh Tab"), [this, idx] { refreshTabById(static_cast<std::uint32_t>(idx)); });
            menu.addAction(QObject::tr("Open Folder"), [idx] {
                if (auto tab = Globals::gData.getTab(static_cast<std::uint32_t>(idx)))
                {
                    QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(tab->path)));
                }
            });
            menu.addSeparator();
            menu.addAction(QObject::tr("Remove Tab"), [this, idx] {
                removeTab(static_cast<std::uint32_t>(idx));
                auto remaining = Globals::gData.getTabs();
                if (remaining.empty())
                {
                    Globals::gSettings.selectedTab = 0;
                }
                else
                {
                    if (static_cast<std::uint32_t>(idx) < Globals::gSettings.selectedTab &&
                        Globals::gSettings.selectedTab > 0)
                    {
                        --Globals::gSettings.selectedTab;
                    }
                    if (Globals::gSettings.selectedTab >= remaining.size())
                    {
                        Globals::gSettings.selectedTab = static_cast<std::uint32_t>(remaining.size() - 1);
                    }
                }
                rebuildTabs();
                syncControlsFromSettings();
                rebuildSounds();
            });
            menu.exec(tabBar->mapToGlobal(pos));
        });

        QObject::connect(addTabBtn, &QToolButton::clicked, mainWindow.get(),
                         [this] { handleAddTabResult(addTab()); });
        QObject::connect(emptyStateAddBtn, &QPushButton::clicked, mainWindow.get(),
                         [this] { handleAddTabResult(addTab()); });

        QObject::connect(sortModeCombo, qOverload<int>(&QComboBox::activated), mainWindow.get(), [this](int idx) {
            if (Globals::gData.isOnFavorites || Globals::gData.getTabs().empty())
            {
                return;
            }
            static constexpr Enums::SortMode mapModes[4] = {
                Enums::SortMode::ModifiedDate_Descending,
                Enums::SortMode::ModifiedDate_Ascending,
                Enums::SortMode::Alphabetical_Ascending,
                Enums::SortMode::Alphabetical_Descending,
            };
            if (idx >= 0 && idx < 4)
            {
                setSortMode(Globals::gSettings.selectedTab, mapModes[idx]);
                rebuildSounds();
            }
        });

        QObject::connect(listTree, &QTreeWidget::itemClicked, mainWindow.get(),
                         [this](QTreeWidgetItem *item, int column) {
                             if (!item)
                             {
                                 return;
                             }
                             const auto id = item->data(0, Qt::UserRole).toUInt();
                             if (column == 3)
                             {
                                 if (auto sound = Globals::gData.getSound(id))
                                 {
                                     Globals::gData.markFavorite(id, !sound->get().isFavorite);
                                     rebuildSounds();
                                 }
                                 return;
                             }
                             const auto modeOverride = (QApplication::keyboardModifiers() & Qt::ShiftModifier)
                                                           ? std::optional<Enums::PlaybackMode>(Enums::PlaybackMode::LocalOnly)
                                                           : std::nullopt;
                             if (auto ps = playSound(id, modeOverride))
                             {
                                 addOrUpdatePlayingRow(*ps);
                             }
                         });

        listTree->viewport()->installEventFilter(new MiddleClickPlayFilter(
            [this](const QPoint &pos) {
                if (auto *item = listTree->itemAt(pos))
                {
                    const auto id = item->data(0, Qt::UserRole).toUInt();
                    if (auto ps = playSound(id, Enums::PlaybackMode::LocalOnly))
                    {
                        addOrUpdatePlayingRow(*ps);
                    }
                }
            },
            listTree));

        QObject::connect(listTree, &QWidget::customContextMenuRequested, mainWindow.get(), [this](const QPoint &pos) {
            if (auto *item = listTree->itemAt(pos))
            {
                openSoundContextMenu(item->data(0, Qt::UserRole).toUInt(), listTree->viewport()->mapToGlobal(pos));
            }
        });

        auto playSelectedTreeItem = [this] {
            if (auto *item = listTree->currentItem())
            {
                if (auto ps = playSound(item->data(0, Qt::UserRole).toUInt()))
                {
                    addOrUpdatePlayingRow(*ps);
                }
            }
        };
        auto *treeReturnShortcut = new QShortcut(QKeySequence(Qt::Key_Return), listTree, nullptr, nullptr,
                                                 Qt::WidgetShortcut);
        auto *treeEnterShortcut = new QShortcut(QKeySequence(Qt::Key_Enter), listTree, nullptr, nullptr,
                                                Qt::WidgetShortcut);
        QObject::connect(treeReturnShortcut, &QShortcut::activated, listTree, playSelectedTreeItem);
        QObject::connect(treeEnterShortcut, &QShortcut::activated, listTree, playSelectedTreeItem);

        QObject::connect(gridList, &QListWidget::itemClicked, mainWindow.get(), [this](QListWidgetItem *item) {
            if (!item)
            {
                return;
            }
            const auto id = item->data(Qt::UserRole).toUInt();
            const auto modeOverride = (QApplication::keyboardModifiers() & Qt::ShiftModifier)
                                          ? std::optional<Enums::PlaybackMode>(Enums::PlaybackMode::LocalOnly)
                                          : std::nullopt;
            if (auto ps = playSound(id, modeOverride))
            {
                addOrUpdatePlayingRow(*ps);
            }
        });

        gridList->viewport()->installEventFilter(new MiddleClickPlayFilter(
            [this](const QPoint &pos) {
                if (auto *item = gridList->itemAt(pos))
                {
                    const auto id = item->data(Qt::UserRole).toUInt();
                    if (auto ps = playSound(id, Enums::PlaybackMode::LocalOnly))
                    {
                        addOrUpdatePlayingRow(*ps);
                    }
                }
            },
            gridList));

        auto playSelectedGridItem = [this] {
            if (auto *item = gridList->currentItem())
            {
                if (auto ps = playSound(item->data(Qt::UserRole).toUInt()))
                {
                    addOrUpdatePlayingRow(*ps);
                }
            }
        };
        auto *gridReturnShortcut = new QShortcut(QKeySequence(Qt::Key_Return), gridList, nullptr, nullptr,
                                                 Qt::WidgetShortcut);
        auto *gridEnterShortcut = new QShortcut(QKeySequence(Qt::Key_Enter), gridList, nullptr, nullptr,
                                                Qt::WidgetShortcut);
        QObject::connect(gridReturnShortcut, &QShortcut::activated, gridList, playSelectedGridItem);
        QObject::connect(gridEnterShortcut, &QShortcut::activated, gridList, playSelectedGridItem);

        QObject::connect(gridList, &QWidget::customContextMenuRequested, mainWindow.get(), [this](const QPoint &pos) {
            if (auto *item = gridList->itemAt(pos))
            {
                openSoundContextMenu(item->data(Qt::UserRole).toUInt(), gridList->viewport()->mapToGlobal(pos));
            }
        });

        QObject::connect(refreshOutputsBtn, &QToolButton::clicked, mainWindow.get(),
                         [this] { refreshAudioApps(true); });

        QObject::connect(localVolSlider, &QSlider::valueChanged, mainWindow.get(), [this](int val) {
            localVolLabel->setText(QString::number(val) + QLatin1Char('%'));
            auto next = Globals::gSettings;
            next.localVolume = val;
            if (next.syncVolumes)
            {
                next.remoteVolume = val;
                const bool old = remoteVolSlider->blockSignals(true);
                remoteVolSlider->setValue(val);
                remoteVolSlider->blockSignals(old);
                remoteVolLabel->setText(QString::number(val) + QLatin1Char('%'));
            }
            changeSettings(next);
        });

        QObject::connect(remoteVolSlider, &QSlider::valueChanged, mainWindow.get(), [this](int val) {
            remoteVolLabel->setText(QString::number(val) + QLatin1Char('%'));
            auto next = Globals::gSettings;
            next.remoteVolume = val;
            if (next.syncVolumes)
            {
                next.localVolume = val;
                const bool old = localVolSlider->blockSignals(true);
                localVolSlider->setValue(val);
                localVolSlider->blockSignals(old);
                localVolLabel->setText(QString::number(val) + QLatin1Char('%'));
            }
            changeSettings(next);
        });

        QObject::connect(syncVolBtn, &QPushButton::toggled, mainWindow.get(), [this](bool checked) {
            auto next = Globals::gSettings;
            next.syncVolumes = checked;
            if (checked)
            {
                next.remoteVolume = next.localVolume;
            }
            applySettingsFromUi(next);
        });

        QObject::connect(stopAllBtn, &QPushButton::clicked, mainWindow.get(), [this] {
            stopSounds();
            clearPlayingRows();
        });
    }

    void QtWindow::setupTray()
    {
        trayAvailable = QSystemTrayIcon::isSystemTrayAvailable();
        if (!trayAvailable)
        {
            app->setQuitOnLastWindowClosed(true);
            Fancy::fancy.logTime().message() << "System tray is not available in this desktop session" << std::endl;
            return;
        }

        app->setQuitOnLastWindowClosed(false);
        trayMenu = new QMenu(mainWindow.get());
        trayShowHideAction = trayMenu->addAction(QObject::tr("Show Soundux"), [this] {
            if (!mainWindow)
            {
                return;
            }
            if (mainWindow->isVisible())
            {
                mainWindow->hide();
            }
            else
            {
                mainWindow->show();
                mainWindow->raise();
                mainWindow->activateWindow();
            }
        });
        trayMenu->addAction(QObject::tr("Stop all sounds"), [this] {
            stopSounds();
            clearPlayingRows();
        });
        trayMenu->addSeparator();

        trayMuteAction = trayMenu->addAction(QObject::tr("Mute during playback"));
        trayMuteAction->setCheckable(true);
        QObject::connect(trayMuteAction, &QAction::triggered, mainWindow.get(), [this](bool checked) {
            auto next = Globals::gSettings;
            next.muteDuringPlayback = checked;
            applySettingsFromUi(next);
        });

        trayTabHotkeysAction = trayMenu->addAction(QObject::tr("Tab hotkeys only"));
        trayTabHotkeysAction->setCheckable(true);
        QObject::connect(trayTabHotkeysAction, &QAction::triggered, mainWindow.get(), [this](bool checked) {
            auto next = Globals::gSettings;
            next.tabHotkeysOnly = checked;
            applySettingsFromUi(next);
        });

        trayMenu->addSeparator();
        trayMenu->addAction(QObject::tr("Quit"), [this] { app->quit(); });

        trayIcon = new QSystemTrayIcon(loadAppIcon(), mainWindow.get());
        trayIcon->setToolTip(QStringLiteral("Soundux"));
        trayIcon->setContextMenu(trayMenu);
        QObject::connect(trayIcon, &QSystemTrayIcon::activated, mainWindow.get(),
                         [this](QSystemTrayIcon::ActivationReason reason) {
                             if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
                             {
                                 if (trayShowHideAction)
                                 {
                                     trayShowHideAction->trigger();
                                 }
                             }
                         });

        updateTrayState();
        trayIcon->show();
    }

    void QtWindow::updateTrayState()
    {
        if (trayMuteAction)
        {
            trayMuteAction->setChecked(Globals::gSettings.muteDuringPlayback);
        }
        if (trayTabHotkeysAction)
        {
            trayTabHotkeysAction->setChecked(Globals::gSettings.tabHotkeysOnly);
        }
    }

    void QtWindow::setupAudioRefresh()
    {
        stopAudioRefresh();
        if (!app || !Globals::gSettings.autoRefreshAudioDevices)
        {
            return;
        }

        if (!audioDebounceTimer)
        {
            audioDebounceTimer = new QTimer(app.get());
            audioDebounceTimer->setSingleShot(true);
            audioDebounceTimer->setInterval(150);
            QObject::connect(audioDebounceTimer, &QTimer::timeout, app.get(), [this] { refreshAudioApps(false); });
        }

        const int fd = Globals::gAudioBackend ? Globals::gAudioBackend->getEventFd() : -1;
        if (fd >= 0)
        {
            pipewireNotifier = new QSocketNotifier(fd, QSocketNotifier::Read, app.get());
            QObject::connect(pipewireNotifier, &QSocketNotifier::activated, app.get(), [this] {
                if (Globals::gAudioBackend && Globals::gAudioBackend->processEvents())
                {
                    if (audioDebounceTimer)
                    {
                        audioDebounceTimer->start();
                    }
                }
            });
            Fancy::fancy.logTime().message() << "Event-driven PipeWire device monitoring enabled" << std::endl;
        }
        else
        {
            audioFallbackTimer = new QTimer(app.get());
            audioFallbackTimer->setInterval(2000);
            QObject::connect(audioFallbackTimer, &QTimer::timeout, app.get(), [this] { refreshAudioApps(false); });
            audioFallbackTimer->start();
        }
    }

    void QtWindow::stopAudioRefresh()
    {
        if (pipewireNotifier)
        {
            pipewireNotifier->setEnabled(false);
            delete pipewireNotifier;
            pipewireNotifier = nullptr;
        }
        if (audioDebounceTimer)
        {
            audioDebounceTimer->stop();
            delete audioDebounceTimer;
            audioDebounceTimer = nullptr;
        }
        if (audioFallbackTimer)
        {
            audioFallbackTimer->stop();
            delete audioFallbackTimer;
            audioFallbackTimer = nullptr;
        }
    }

    void QtWindow::refreshAudioApps(bool force)
    {
        if (shuttingDown || !outputsLayout)
        {
            return;
        }

        auto outputs = getOutputs();

        std::ostringstream signature;
        for (const auto &output : outputs)
        {
            signature << "o:" << output->application << ':' << output->name << ':' << output->isActive << ';';
        }
        for (const auto &sel : Globals::gSettings.outputs)
        {
            signature << "s:" << sel << ';';
        }
        signature << "d:" << Globals::gSettings.useAsDefaultDevice << ';';

        auto nextSig = signature.str();
        if (!force && nextSig == audioAppSignature)
        {
            return;
        }
        audioAppSignature = std::move(nextSig);

        if (!userDeselectedAllOutputs && !Globals::gSettings.useAsDefaultDevice &&
            Globals::gSettings.outputs.empty() && !outputs.empty())
        {
            auto defaultOutput = std::find_if(outputs.begin(), outputs.end(), [](const auto &output) {
                return output->isActive &&
                       std::find(Globals::gSettings.disabledApplications.begin(),
                                 Globals::gSettings.disabledApplications.end(),
                                 output->application) == Globals::gSettings.disabledApplications.end();
            });
            if (defaultOutput != outputs.end())
            {
                Globals::gSettings.outputs.emplace_back((*defaultOutput)->application);
            }
        }

        if (const auto playing = Globals::gAudio.getPlayingSounds();
            Globals::gAudioBackend &&
            std::any_of(playing.begin(), playing.end(), [](const PlayingSound &s) { return !s.playbackDevice.isDefault; }))
        {
            if (Globals::gSettings.useAsDefaultDevice)
            {
                for (const auto &output : outputs)
                {
                    if (output->isActive && output->application.find("soundux") == std::string::npos)
                    {
                        if (auto recApp = Globals::gAudioBackend->getRecordingApp(output->application))
                        {
                            Globals::gAudioBackend->inputSoundTo(recApp);
                        }
                    }
                }
            }
            else
            {
                for (const auto &selected : Globals::gSettings.outputs)
                {
                    if (auto recApp = Globals::gAudioBackend->getRecordingApp(selected))
                    {
                        Globals::gAudioBackend->inputSoundTo(recApp);
                    }
                }
            }
        }

        // Clear existing output buttons
        while (QLayoutItem *child = outputsLayout->takeAt(0))
        {
            if (auto *w = child->widget())
            {
                w->deleteLater();
            }
            delete child;
        }

        outputsHeaderLabel->setText(QObject::tr("Output:"));

        if (outputs.empty())
        {
            auto *emptyLbl = new QLabel(Globals::gSettings.useAsDefaultDevice
                                            ? QObject::tr("Routing via soundux_sink.monitor")
                                            : QObject::tr("No recording applications detected"),
                                        outputsContainer);
            emptyLbl->setEnabled(false);
            outputsLayout->addWidget(emptyLbl);
        }
        else
        {
            for (const auto &output : outputs)
            {
                const auto appId = output->application;
                const bool selected = std::find(Globals::gSettings.outputs.begin(), Globals::gSettings.outputs.end(),
                                                appId) != Globals::gSettings.outputs.end();

                QString label = QString::fromStdString(output->name);
                if (!output->isActive)
                {
                    label += QObject::tr(" (offline)");
                }

                auto *btn = new QPushButton(iconFromSpec(output->appIcon), label, outputsContainer);
                btn->setCheckable(true);
                btn->setChecked(selected);
                btn->setEnabled(!Globals::gSettings.useAsDefaultDevice);
                if (Globals::gSettings.useAsDefaultDevice)
                {
                    btn->setToolTip(QObject::tr("Uncheck 'Default Mic' above to select individual apps"));
                }
                else if (!output->isActive)
                {
                    QFont f = btn->font();
                    f.setItalic(true);
                    btn->setFont(f);
                    btn->setToolTip(QObject::tr("Remembered application (currently offline)"));
                }

                QObject::connect(btn, &QPushButton::clicked, mainWindow.get(), [this, appId](bool checked) {
                    auto next = Globals::gSettings;
                    auto it = std::find(next.outputs.begin(), next.outputs.end(), appId);
                    if (!checked && it != next.outputs.end())
                    {
                        next.outputs.erase(it);
                    }
                    else if (checked && it == next.outputs.end())
                    {
                        if (!next.allowMultipleOutputs)
                        {
                            next.outputs.clear();
                        }
                        next.outputs.emplace_back(appId);
                    }
                    if (!checked && next.outputs.empty())
                    {
                        userDeselectedAllOutputs = true;
                    }
                    else if (checked)
                    {
                        userDeselectedAllOutputs = false;
                    }
                    applySettingsFromUi(next);
                });

                outputsLayout->addWidget(btn);
            }
        }
        outputsLayout->addStretch();

        if (passthroughDialog && passthroughDialog->isVisible())
        {
            passthroughDialog->refreshList();
        }
    }

    void QtWindow::checkVersionAsync()
    {
        VersionCheck::checkAsync(app.get(), [this](std::optional<VersionStatus> status) {
            if (status && status->outdated && updateBanner && updateBannerLabel)
            {
                const auto latest = QString::fromStdString(status->latest);
                updateBannerLabel->setText(
                    QObject::tr("Update available: %1 (installed: %2)").arg(latest, QStringLiteral(SOUNDUX_VERSION)));
                updateBanner->setVisible(true);
            }
        });
    }

    void QtWindow::rebuildTabs()
    {
        const bool oldBlock = tabBar->blockSignals(true);
        while (tabBar->count() > 0)
        {
            tabBar->removeTab(0);
        }

        auto tabs = Globals::gData.getTabs();
        for (const auto &tab : tabs)
        {
            tabBar->addTab(QStringLiteral("%1 (%2)")
                               .arg(QString::fromStdString(tab.name))
                               .arg(tab.sounds.size()));
        }

        if (!tabs.empty())
        {
            if (Globals::gSettings.selectedTab >= tabs.size())
            {
                Globals::gSettings.selectedTab = 0;
            }
            tabBar->setCurrentIndex(static_cast<int>(Globals::gSettings.selectedTab));
        }

        tabBar->blockSignals(oldBlock);
        favoritesBtn->setChecked(Globals::gData.isOnFavorites);
        sortModeCombo->setEnabled(!Globals::gData.isOnFavorites && !tabs.empty());
        syncTabFolderWatcher();
    }

    void QtWindow::syncTabFolderWatcher()
    {
        if (!tabFolderWatcher)
        {
            return;
        }
        QStringList currentDirs = tabFolderWatcher->directories();
        std::sort(currentDirs.begin(), currentDirs.end());

        QStringList nextDirs;
        std::error_code ec;
        for (const auto &tab : Globals::gData.getTabs())
        {
            if (std::filesystem::is_directory(tab.path, ec))
            {
                nextDirs.append(QString::fromStdString(tab.path));
            }
        }
        std::sort(nextDirs.begin(), nextDirs.end());
        nextDirs.erase(std::unique(nextDirs.begin(), nextDirs.end()), nextDirs.end());

        if (currentDirs == nextDirs)
        {
            return;
        }

        QStringList toRemove;
        for (const auto &d : currentDirs)
        {
            if (!std::binary_search(nextDirs.begin(), nextDirs.end(), d))
            {
                toRemove.append(d);
            }
        }
        QStringList toAdd;
        for (const auto &d : nextDirs)
        {
            if (!std::binary_search(currentDirs.begin(), currentDirs.end(), d))
            {
                toAdd.append(d);
            }
        }

        if (!toRemove.isEmpty())
        {
            tabFolderWatcher->removePaths(toRemove);
        }
        if (!toAdd.isEmpty())
        {
            tabFolderWatcher->addPaths(toAdd);
        }
    }

    void QtWindow::rebuildSounds()
    {
        std::vector<Sound> sounds;
        const auto query = searchEdit ? searchEdit->text().trimmed().toLower() : QString();
        const bool searchAll = !searchAllTabsBtn || searchAllTabsBtn->isChecked();

        if (!query.isEmpty())
        {
            if (searchAll)
            {
                auto scopedSounds = Globals::gSounds.scoped();
                for (const auto &[id, soundRef] : *scopedSounds)
                {
                    const auto &sound = soundRef.get();
                    if (QString::fromStdString(sound.name).toLower().contains(query))
                    {
                        sounds.emplace_back(sound);
                    }
                }
                std::sort(sounds.begin(), sounds.end(), [](const Sound &a, const Sound &b) { return a.name < b.name; });
            }
            else
            {
                std::vector<Sound> pool;
                if (Globals::gData.isOnFavorites)
                {
                    pool = Globals::gData.getFavorites();
                }
                else if (!Globals::gData.getTabs().empty())
                {
                    if (auto tab = Globals::gData.getTab(Globals::gSettings.selectedTab))
                    {
                        pool = tab->sounds;
                    }
                }
                for (const auto &sound : pool)
                {
                    if (QString::fromStdString(sound.name).toLower().contains(query))
                    {
                        sounds.emplace_back(sound);
                    }
                }
            }
        }
        else if (Globals::gData.isOnFavorites)
        {
            sounds = Globals::gData.getFavorites();
        }
        else if (!Globals::gData.getTabs().empty())
        {
            if (auto tab = Globals::gData.getTab(Globals::gSettings.selectedTab))
            {
                sounds = tab->sounds;
            }
        }

        auto buildTooltip = [](const Sound &sound, const std::string &hk) -> QString {
            QStringList tips;
            tips << QString::fromStdString(sound.name);
            if (!hk.empty())
            {
                tips << QObject::tr("Hotkey: %1").arg(QString::fromStdString(hk));
            }
            if (sound.localVolume || sound.remoteVolume)
            {
                tips << QObject::tr("Volume: Local %1% / Remote %2%")
                            .arg(sound.localVolume.value_or(Globals::gSettings.localVolume))
                            .arg(sound.remoteVolume.value_or(Globals::gSettings.remoteVolume));
            }
            if (sound.startMs || sound.endMs)
            {
                tips << QObject::tr("Trimmed (%1s - %2)")
                            .arg(static_cast<double>(sound.startMs.value_or(0)) / 1000.0, 0, 'f', 2)
                            .arg(sound.endMs
                                     ? QString::number(static_cast<double>(*sound.endMs) / 1000.0, 'f', 2) +
                                           QLatin1Char('s')
                                     : QObject::tr("end"));
            }
            if (sound.loudnessDb)
            {
                tips << QObject::tr("Measured loudness: %1 dB").arg(*sound.loudnessDb, 0, 'f', 1);
            }
            tips << QObject::tr("Tip: Middle-click or Shift+Click to preview locally");
            return tips.join(QLatin1Char('\n'));
        };

        // Populate list view
        listTree->clear();
        for (const auto &sound : sounds)
        {
            const auto hk = Globals::gHotKeys.getKeySequence(sound.hotkeys);
            const bool isTrimmed = sound.startMs.has_value() || sound.endMs.has_value();
            QString displayName = QString::fromStdString(sound.name);
            if (isTrimmed)
            {
                displayName += QStringLiteral("  ✂");
            }

            QString volText;
            if (sound.localVolume || sound.remoteVolume)
            {
                volText = QStringLiteral("%1% / %2%")
                              .arg(sound.localVolume.value_or(Globals::gSettings.localVolume))
                              .arg(sound.remoteVolume.value_or(Globals::gSettings.remoteVolume));
            }
            auto *item = new QTreeWidgetItem(listTree);
            item->setText(0, displayName);
            item->setText(1, QString::fromStdString(hk));
            item->setText(2, volText);
            item->setText(3, sound.isFavorite ? QStringLiteral("★") : QStringLiteral("☆"));
            item->setTextAlignment(3, Qt::AlignCenter);
            const QString tip = buildTooltip(sound, hk);
            for (int c = 0; c < 4; ++c)
            {
                item->setToolTip(c, tip);
            }
            item->setData(0, Qt::UserRole, static_cast<unsigned int>(sound.id));
        }

        // Populate grid / launchpad view
        gridList->clear();
        const bool isLaunchpad = Globals::gSettings.viewMode == Enums::ViewMode::EmulatedLaunchpad;
        gridList->setGridSize(isLaunchpad ? QSize(118, 92) : QSize(188, 72));
        gridList->setIconSize(QSize(20, 20));
        for (const auto &sound : sounds)
        {
            const auto hk = Globals::gHotKeys.getKeySequence(sound.hotkeys);
            const bool isTrimmed = sound.startMs.has_value() || sound.endMs.has_value();
            QString text = QString::fromStdString(sound.name);
            if (isTrimmed)
            {
                text += QStringLiteral(" ✂");
            }
            if (!hk.empty())
            {
                text += QStringLiteral("\n[") + QString::fromStdString(hk) + QLatin1Char(']');
            }
            if (sound.localVolume || sound.remoteVolume)
            {
                text += QStringLiteral("\n(%1%/%2%)")
                            .arg(sound.localVolume.value_or(Globals::gSettings.localVolume))
                            .arg(sound.remoteVolume.value_or(Globals::gSettings.remoteVolume));
            }
            auto *item = new QListWidgetItem(text, gridList);
            item->setData(Qt::UserRole, static_cast<unsigned int>(sound.id));
            item->setTextAlignment(isLaunchpad ? Qt::AlignCenter : (Qt::AlignLeft | Qt::AlignVCenter));
            item->setSizeHint(isLaunchpad ? QSize(110, 84) : QSize(180, 64));
            item->setToolTip(buildTooltip(sound, hk));
            if (sound.isFavorite)
            {
                item->setIcon(QIcon::fromTheme(QStringLiteral("starred")));
            }
        }

        if (sounds.empty())
        {
            if (!query.isEmpty())
            {
                emptyStateLabel->setText(
                    QObject::tr("No sounds match \"%1\"").arg(searchEdit->text().trimmed()));
                emptyStateAddBtn->setVisible(false);
            }
            else if (Globals::gData.isOnFavorites)
            {
                emptyStateLabel->setText(QObject::tr("No favorite sounds yet"));
                emptyStateAddBtn->setVisible(false);
            }
            else if (Globals::gData.getTabs().empty())
            {
                emptyStateLabel->setText(QObject::tr("No folder tabs added yet"));
                emptyStateAddBtn->setVisible(true);
            }
            else
            {
                emptyStateLabel->setText(
                    QObject::tr("This folder has no supported audio files (.mp3, .wav, .flac, .ogg)"));
                emptyStateAddBtn->setVisible(false);
            }
            viewStack->setCurrentIndex(2);
        }
        else
        {
            viewStack->setCurrentIndex(Globals::gSettings.viewMode == Enums::ViewMode::List ? 0 : 1);
        }
        updateSoundPlayingIndicators();
    }

    void QtWindow::handleAddTabResult(const std::vector<Tab> &addedTabs)
    {
        if (!addedTabs.empty())
        {
            setIsOnFavorites(false);
            auto next = Globals::gSettings;
            next.selectedTab = addedTabs.back().id;
            applySettingsFromUi(next);
        }
        rebuildTabs();
        rebuildSounds();
    }

    void QtWindow::handleDroppedUrls(const QList<QUrl> &urls)
    {
        std::vector<Tab> addedTabs;
        std::vector<std::filesystem::path> audioFiles;
        std::vector<std::filesystem::path> convertibleFiles;
        std::error_code ec;

        for (const auto &url : urls)
        {
            if (!url.isLocalFile())
            {
                continue;
            }
            const std::filesystem::path path(url.toLocalFile().toStdString());
            if (std::filesystem::is_directory(path, ec))
            {
                auto tabs = addTabFromPath(path.string());
                addedTabs.insert(addedTabs.end(), tabs.begin(), tabs.end());
            }
            else if (std::filesystem::is_regular_file(path, ec))
            {
                if (isSupportedAudioPath(path))
                {
                    audioFiles.emplace_back(path);
                }
                else if (isConvertibleAudioPath(path))
                {
                    convertibleFiles.emplace_back(path);
                }
            }
        }

        if (!addedTabs.empty())
        {
            handleAddTabResult(addedTabs);
            showStatusMessage(QObject::tr("Added %1 folder tab(s)").arg(addedTabs.size()), false);
        }

        if (!audioFiles.empty() || !convertibleFiles.empty())
        {
            auto targetTab = Globals::gData.isOnFavorites
                                 ? std::optional<Tab>{}
                                 : Globals::gData.getTab(Globals::gSettings.selectedTab);
            if (!targetTab)
            {
                showStatusMessage(QObject::tr("Add or select a folder tab first before dropping audio files"), true);
                return;
            }

            std::size_t copiedCount = 0;
            const std::filesystem::path destDir(targetTab->path);
            for (const auto &file : audioFiles)
            {
                if (std::filesystem::copy_file(file, destDir / file.filename(),
                                               std::filesystem::copy_options::skip_existing, ec) &&
                    !ec)
                {
                    ++copiedCount;
                }
            }

            if (copiedCount > 0)
            {
                refreshTabById(targetTab->id);
                showStatusMessage(
                    QObject::tr("Added %1 sound(s) to %2").arg(copiedCount).arg(QString::fromStdString(targetTab->name)),
                    false);
            }
            else if (convertibleFiles.empty())
            {
                showStatusMessage(QObject::tr("Dropped audio file(s) already exist or could not be copied"), true);
            }

            if (!convertibleFiles.empty())
            {
                if (!Helpers::run("ffmpeg", {"-version"}))
                {
                    showStatusMessage(QObject::tr("ffmpeg is required to import .opus/.m4a/.aac/.webm files"), true);
                    return;
                }
                const auto tabId = targetTab->id;
                const auto tabName = QString::fromStdString(targetTab->name);
                showStatusMessage(QObject::tr("Converting %1 file(s) to .ogg...").arg(convertibleFiles.size()), false);
                auto alive = aliveToken;
                std::thread([this, alive, files = std::move(convertibleFiles), destDir, tabId, tabName] {
                    std::size_t converted = 0;
                    std::error_code localEc;
                    for (const auto &src : files)
                    {
                        auto outPath = destDir / (src.stem().u8string() + ".ogg");
                        if (std::filesystem::exists(outPath, localEc))
                        {
                            continue;
                        }
                        QProcess proc;
                        const QStringList args = {QStringLiteral("-y"),
                                                  QStringLiteral("-i"),
                                                  QString::fromStdString(src.u8string()),
                                                  QStringLiteral("-vn"),
                                                  QStringLiteral("-c:a"),
                                                  QStringLiteral("libvorbis"),
                                                  QStringLiteral("-q:a"),
                                                  QStringLiteral("5"),
                                                  QString::fromStdString(outPath.u8string())};
                        proc.start(QStringLiteral("ffmpeg"), args);
                        if (proc.waitForStarted(5000) && proc.waitForFinished(-1) &&
                            proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0)
                        {
                            ++converted;
                        }
                    }
                    if (!alive || !alive->load())
                    {
                        return;
                    }
                    invokeOnMainThread([this, tabId, tabName, converted] {
                        if (converted > 0)
                        {
                            refreshTabById(tabId);
                            showStatusMessage(
                                QObject::tr("Imported & converted %1 file(s) to %2").arg(converted).arg(tabName), false);
                        }
                        else
                        {
                            showStatusMessage(QObject::tr("Dropped files already exist or conversion failed"), true);
                        }
                    });
                }).detach();
            }
        }
    }

    void QtWindow::updateSoundPlayingIndicators()
    {
        std::set<std::uint32_t> activeSoundIds;
        for (const auto &[playingId, row] : playingRows)
        {
            activeSoundIds.emplace(row.soundId);
        }

        const QIcon playIcon =
            themeOrStandardIcon(QStringLiteral("media-playback-start"), QStyle::SP_MediaPlay, mainWindow.get());

        for (int i = 0; i < listTree->topLevelItemCount(); ++i)
        {
            auto *item = listTree->topLevelItem(i);
            const bool active = activeSoundIds.count(item->data(0, Qt::UserRole).toUInt()) > 0;
            item->setIcon(0, active ? playIcon : QIcon());
            QFont f = item->font(0);
            f.setBold(active);
            item->setFont(0, f);
        }

        for (int i = 0; i < gridList->count(); ++i)
        {
            auto *item = gridList->item(i);
            const bool active = activeSoundIds.count(item->data(Qt::UserRole).toUInt()) > 0;
            QFont f = item->font();
            f.setBold(active);
            item->setFont(f);
            if (active)
            {
                item->setIcon(playIcon);
            }
            else if (auto s = Globals::gData.getSound(item->data(Qt::UserRole).toUInt()); s && s->get().isFavorite)
            {
                item->setIcon(QIcon::fromTheme(QStringLiteral("starred")));
            }
            else
            {
                item->setIcon(QIcon());
            }
        }
    }

    void QtWindow::syncControlsFromSettings()
    {
        const auto &s = Globals::gSettings;

        auto blockAndSet = [](auto *w, auto fn) {
            const bool old = w->blockSignals(true);
            fn();
            w->blockSignals(old);
        };

        blockAndSet(viewModeCombo, [&] { viewModeCombo->setCurrentIndex(static_cast<int>(s.viewMode)); });
        if (sequenceModeCombo)
        {
            blockAndSet(sequenceModeCombo, [&] { sequenceModeCombo->setCurrentIndex(static_cast<int>(s.sequenceMode)); });
        }
        if (defaultMicBtn)
        {
            blockAndSet(defaultMicBtn, [&] { defaultMicBtn->setChecked(s.useAsDefaultDevice); });
        }
        if (routingModeCombo)
        {
            blockAndSet(routingModeCombo, [&] { routingModeCombo->setCurrentIndex(static_cast<int>(s.playbackMode)); });
        }
        blockAndSet(localVolSlider, [&] { localVolSlider->setValue(s.localVolume); });
        localVolLabel->setText(QString::number(s.localVolume) + QLatin1Char('%'));
        blockAndSet(remoteVolSlider, [&] { remoteVolSlider->setValue(s.remoteVolume); });
        remoteVolLabel->setText(QString::number(s.remoteVolume) + QLatin1Char('%'));
        blockAndSet(syncVolBtn, [&] { syncVolBtn->setChecked(s.syncVolumes); });

        if (localMuteBtn)
        {
            blockAndSet(localMuteBtn, [&] {
                localMuteBtn->setChecked(s.localMuted);
                localMuteBtn->setIcon(themeOrStandardIcon(
                    s.localMuted ? QStringLiteral("audio-volume-muted") : QStringLiteral("audio-volume-high"),
                    s.localMuted ? QStyle::SP_MediaVolumeMuted : QStyle::SP_MediaVolume, mainWindow.get()));
            });
        }
        if (remoteMuteBtn)
        {
            blockAndSet(remoteMuteBtn, [&] {
                remoteMuteBtn->setChecked(s.remoteMuted);
                remoteMuteBtn->setIcon(themeOrStandardIcon(
                    s.remoteMuted ? QStringLiteral("audio-volume-muted") : QStringLiteral("audio-input-microphone"),
                    s.remoteMuted ? QStyle::SP_MediaVolumeMuted : QStyle::SP_MediaVolume, mainWindow.get()));
            });
        }
        updateLiveAndPlaybackControls();

        if (!Globals::gData.isOnFavorites && !Globals::gData.getTabs().empty())
        {
            if (auto tab = Globals::gData.getTab(s.selectedTab))
            {
                int comboIdx = 0;
                switch (tab->sortMode)
                {
                    case Enums::SortMode::ModifiedDate_Descending:
                        comboIdx = 0;
                        break;
                    case Enums::SortMode::ModifiedDate_Ascending:
                        comboIdx = 1;
                        break;
                    case Enums::SortMode::Alphabetical_Ascending:
                        comboIdx = 2;
                        break;
                    case Enums::SortMode::Alphabetical_Descending:
                        comboIdx = 3;
                        break;
                }
                blockAndSet(sortModeCombo, [&] { sortModeCombo->setCurrentIndex(comboIdx); });
            }
        }

        QString backendName = QObject::tr("No Backend");
        if (s.audioBackend == Enums::BackendType::PipeWire)
        {
            backendName = QStringLiteral("PipeWire");
        }
        else if (s.audioBackend == Enums::BackendType::PulseAudio)
        {
            backendName = QStringLiteral("PulseAudio");
        }
        backendStatusLabel->setText(
            QStringLiteral("%1  |  v%2").arg(backendName, QStringLiteral(SOUNDUX_VERSION)));

        if (viewStack->currentIndex() != 2)
        {
            viewStack->setCurrentIndex(s.viewMode == Enums::ViewMode::List ? 0 : 1);
        }
    }

    void QtWindow::openSoundContextMenu(std::uint32_t soundId, const QPoint &globalPos)
    {
        auto soundOpt = Globals::gData.getSound(soundId);
        if (!soundOpt)
        {
            return;
        }
        const Sound sound = soundOpt->get();

        QMenu menu(mainWindow.get());
        menu.addAction(themeOrStandardIcon(QStringLiteral("media-playback-start"), QStyle::SP_MediaPlay, mainWindow.get()),
                       QObject::tr("Play"), [this, soundId] {
                           if (auto ps = playSound(soundId))
                           {
                               addOrUpdatePlayingRow(*ps);
                           }
                       });
        menu.addAction(QObject::tr("Play Locally Only (Preview)"), [this, soundId] {
            if (auto ps = playSound(soundId, Enums::PlaybackMode::LocalOnly))
            {
                addOrUpdatePlayingRow(*ps);
            }
        });
        menu.addAction(QIcon::fromTheme(QStringLiteral("starred")),
                       sound.isFavorite ? QObject::tr("Remove from Favorites") : QObject::tr("Add to Favorites"),
                       [this, soundId, fav = sound.isFavorite] {
                           Globals::gData.markFavorite(soundId, !fav);
                           rebuildSounds();
                       });
        menu.addAction(QObject::tr("Set Hotkey..."), [this, sound] {
            if (auto keys = promptHotkey(QString::fromStdString(sound.name), sound.hotkeys, mainWindow.get()))
            {
                setHotkey(sound.id, *keys);
                rebuildSounds();
            }
        });
        menu.addAction(QObject::tr("Custom Volume..."), [this, sound] {
            CustomVolumeDialog dlg(sound, mainWindow.get());
            if (dlg.exec() == QDialog::Accepted)
            {
                setCustomLocalVolume(sound.id, dlg.localVolume());
                setCustomRemoteVolume(sound.id, dlg.remoteVolume());
                rebuildSounds();
            }
        });
        menu.addAction(QObject::tr("Trim / Clip Editor..."), [this, sound] { openTrimDialog(sound); });
        menu.addAction(QObject::tr("Rename..."), [this, sound] {
            bool ok = false;
            const QString nextName =
                QInputDialog::getText(mainWindow.get(), QObject::tr("Rename Sound"), QObject::tr("New file name:"),
                                      QLineEdit::Normal, QString::fromStdString(sound.name), &ok)
                    .trimmed();
            if (ok && !nextName.isEmpty() && nextName.toStdString() != sound.name)
            {
                if (renameSound(sound.id, nextName.toStdString()))
                {
                    rebuildSounds();
                    showStatusMessage(QObject::tr("Renamed to \"%1\"").arg(nextName), false);
                }
                else
                {
                    showStatusMessage(QObject::tr("Failed to rename sound (file may already exist or name is invalid)"),
                                      true);
                }
            }
        });
        menu.addAction(themeOrStandardIcon(QStringLiteral("document-open-folder"), QStyle::SP_DirOpenIcon,
                                           mainWindow.get()),
                       QObject::tr("Show in Folder"), [sound] {
                           const std::filesystem::path p(sound.path);
                           QDesktopServices::openUrl(
                               QUrl::fromLocalFile(QString::fromStdString(p.parent_path().u8string())));
                       });
        menu.addSeparator();
        menu.addAction(themeOrStandardIcon(QStringLiteral("edit-delete"), QStyle::SP_TrashIcon, mainWindow.get()),
                       QObject::tr("Delete File..."), [this, sound] {
                           const auto question =
                               Globals::gSettings.deleteToTrash
                                   ? QObject::tr("Move \"%1\" to Trash?").arg(QString::fromStdString(sound.name))
                                   : QObject::tr("Permanently delete \"%1\"? This cannot be undone.")
                                         .arg(QString::fromStdString(sound.name));
                           if (QMessageBox::question(mainWindow.get(), QObject::tr("Delete Sound"), question) ==
                               QMessageBox::Yes)
                           {
                               std::optional<std::uint32_t> owningTabId;
                               for (const auto &t : Globals::gData.getTabs())
                               {
                                   const bool foundInTab = std::any_of(t.sounds.begin(), t.sounds.end(),
                                                                       [&](const Sound &s) { return s.id == sound.id; });
                                   if (foundInTab)
                                   {
                                       owningTabId = t.id;
                                       break;
                                   }
                               }
                               if (deleteSound(sound.id))
                               {
                                   if (owningTabId)
                                   {
                                       refreshTabById(*owningTabId);
                                   }
                                   else
                                   {
                                       for (const auto &t : Globals::gData.getTabs())
                                       {
                                           refreshTab(t.id);
                                       }
                                       rebuildTabs();
                                       rebuildSounds();
                                   }
                                   showStatusMessage(QObject::tr("Deleted \"%1\"").arg(QString::fromStdString(sound.name)),
                                                     false);
                               }
                           }
                       });

        menu.exec(globalPos);
    }

    void QtWindow::addOrUpdatePlayingRow(const PlayingSound &sound)
    {
        if (sound.isPreview || isGroupedRemoteSound(sound.id))
        {
            return;
        }

        if (auto it = playingRows.find(sound.id); it != playingRows.end())
        {
            updatePlayingRowProgress(sound);
            return;
        }

        const auto activePlaying = Globals::gAudio.getPlayingSounds();
        const bool stillActive = std::any_of(activePlaying.begin(), activePlaying.end(),
                                             [&](const PlayingSound &p) { return p.id == sound.id; });
        if (!stillActive)
        {
            return;
        }

        const bool hasPairedRemote = [&] {
            auto scoped = groupedSounds.scoped();
            return scoped->find(sound.id) != scoped->end();
        }();
        const bool isRemoteOnly = !sound.playbackDevice.isDefault;
        const bool isLocalOnly = sound.playbackDevice.isDefault && !hasPairedRemote;

        PlayingRow row;
        row.soundId = sound.sound.id;
        row.paused = sound.paused.load();
        row.repeat = sound.repeat.load();
        row.isLocalOnly = isLocalOnly;
        row.container = new QWidget(playingFrame);

        auto *h = new QHBoxLayout(row.container);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(6);

        row.pauseBtn = new QToolButton(row.container);
        row.pauseBtn->setIcon(themeOrStandardIcon(
            row.paused ? QStringLiteral("media-playback-start") : QStringLiteral("media-playback-pause"),
            row.paused ? QStyle::SP_MediaPlay : QStyle::SP_MediaPause, row.container));

        QString rowTitle = QString::fromStdString(sound.sound.name);
        if (isLocalOnly)
        {
            rowTitle += QObject::tr(" [Local]");
        }
        else if (isRemoteOnly)
        {
            rowTitle += QObject::tr(" [Mic Only]");
        }
        row.nameLabel = new QLabel(rowTitle, row.container);
        row.nameLabel->setMinimumWidth(140);
        row.nameLabel->setMaximumWidth(240);

        row.seekSlider = new QSlider(Qt::Horizontal, row.container);
        row.seekSlider->setRange(0, static_cast<int>(std::max<std::uint64_t>(1, sound.lengthInMs)));
        row.seekSlider->setValue(static_cast<int>(sound.readInMs.load()));

        row.timeLabel = new QLabel(
            QStringLiteral("%1 / %2").arg(formatMs(sound.readInMs.load()), formatMs(sound.lengthInMs)), row.container);

        row.repeatBtn = new QToolButton(row.container);
        row.repeatBtn->setIcon(
            themeOrStandardIcon(QStringLiteral("media-playlist-repeat"), QStyle::SP_BrowserReload, row.container));
        row.repeatBtn->setCheckable(true);
        row.repeatBtn->setChecked(row.repeat);
        row.repeatBtn->setToolTip(QObject::tr("Repeat"));

        auto *stopBtn = new QToolButton(row.container);
        stopBtn->setIcon(themeOrStandardIcon(QStringLiteral("media-playback-stop"), QStyle::SP_MediaStop, row.container));
        stopBtn->setToolTip(QObject::tr("Stop"));

        h->addWidget(row.pauseBtn);
        h->addWidget(row.nameLabel);
        h->addWidget(row.seekSlider, 1);
        h->addWidget(row.timeLabel);
        h->addWidget(row.repeatBtn);
        h->addWidget(stopBtn);

        const auto playingId = sound.id;
        QObject::connect(row.pauseBtn, &QToolButton::clicked, row.container, [this, playingId] {
            auto it = playingRows.find(playingId);
            if (it == playingRows.end())
            {
                return;
            }
            if (it->second.paused)
            {
                if (auto ps = resumeSound(playingId))
                {
                    updatePlayingRowProgress(*ps);
                }
            }
            else
            {
                if (auto ps = pauseSound(playingId))
                {
                    updatePlayingRowProgress(*ps);
                }
            }
        });

        QObject::connect(row.seekSlider, &QSlider::sliderMoved, row.container, [this, playingId](int ms) {
            if (auto ps = seekSound(playingId, static_cast<std::uint64_t>(std::max(0, ms))))
            {
                updatePlayingRowProgress(*ps);
            }
        });

        QObject::connect(row.repeatBtn, &QToolButton::toggled, row.container, [this, playingId](bool rep) {
            if (auto ps = repeatSound(playingId, rep))
            {
                updatePlayingRowProgress(*ps);
            }
        });

        QObject::connect(stopBtn, &QToolButton::clicked, row.container, [this, playingId] {
            if (stopSound(playingId))
            {
                removePlayingRow(playingId);
            }
        });

        playingLayout->addWidget(row.container);
        playingRows.emplace(playingId, row);
        playingFrame->setVisible(true);
        updateStopAllButton();
        updateLiveAndPlaybackControls();
        updateSoundPlayingIndicators();
    }

    void QtWindow::updatePlayingRowProgress(const PlayingSound &sound)
    {
        auto it = playingRows.find(sound.id);
        if (it == playingRows.end())
        {
            return;
        }
        auto &row = it->second;
        row.paused = sound.paused.load();
        row.repeat = sound.repeat.load();

        row.pauseBtn->setIcon(themeOrStandardIcon(
            row.paused ? QStringLiteral("media-playback-start") : QStringLiteral("media-playback-pause"),
            row.paused ? QStyle::SP_MediaPlay : QStyle::SP_MediaPause, row.container));

        if (!row.seekSlider->isSliderDown())
        {
            const bool old = row.seekSlider->blockSignals(true);
            row.seekSlider->setRange(0, static_cast<int>(std::max<std::uint64_t>(1, sound.lengthInMs)));
            row.seekSlider->setValue(static_cast<int>(sound.readInMs.load()));
            row.seekSlider->blockSignals(old);
        }
        row.timeLabel->setText(
            QStringLiteral("%1 / %2").arg(formatMs(sound.readInMs.load()), formatMs(sound.lengthInMs)));

        const bool oldRep = row.repeatBtn->blockSignals(true);
        row.repeatBtn->setChecked(row.repeat);
        row.repeatBtn->blockSignals(oldRep);
        updateLiveAndPlaybackControls();
    }

    void QtWindow::removePlayingRow(std::uint32_t playingId)
    {
        auto it = playingRows.find(playingId);
        if (it == playingRows.end())
        {
            return;
        }
        if (it->second.container)
        {
            playingLayout->removeWidget(it->second.container);
            it->second.container->deleteLater();
        }
        playingRows.erase(it);
        playingFrame->setVisible(!playingRows.empty());
        updateStopAllButton();
        updateLiveAndPlaybackControls();
        updateSoundPlayingIndicators();
    }

    void QtWindow::clearPlayingRows()
    {
        for (auto &[id, row] : playingRows)
        {
            if (row.container)
            {
                playingLayout->removeWidget(row.container);
                row.container->deleteLater();
            }
        }
        playingRows.clear();
        playingFrame->setVisible(false);
        updateStopAllButton();
        updateLiveAndPlaybackControls();
        updateSoundPlayingIndicators();
    }

    void QtWindow::updateStopAllButton()
    {
        if (stopAllBtn)
        {
            stopAllBtn->setEnabled(!playingRows.empty());
        }
        if (pauseAllBtn)
        {
            pauseAllBtn->setEnabled(!playingRows.empty());
        }
    }

    void QtWindow::updateLiveAndPlaybackControls()
    {
        bool anyUnpaused = false;
        bool anyRemoteLive = false;
        bool allPaused = !playingRows.empty();

        for (const auto &[id, row] : playingRows)
        {
            if (!row.paused)
            {
                anyUnpaused = true;
                allPaused = false;
                if (!row.isLocalOnly)
                {
                    anyRemoteLive = true;
                }
            }
        }

        if (pauseAllBtn && mainWindow)
        {
            pauseAllBtn->setEnabled(!playingRows.empty());
            pauseAllBtn->setText(allPaused ? QObject::tr("Resume") : QObject::tr("Pause"));
            pauseAllBtn->setIcon(themeOrStandardIcon(
                allPaused ? QStringLiteral("media-playback-start") : QStringLiteral("media-playback-pause"),
                allPaused ? QStyle::SP_MediaPlay : QStyle::SP_MediaPause, mainWindow.get()));
        }

        if (liveStatusLabel)
        {
            if (playingRows.empty())
            {
                liveStatusLabel->setText(QObject::tr("Idle"));
                liveStatusLabel->setStyleSheet(QString());
            }
            else if (anyRemoteLive)
            {
                liveStatusLabel->setText(QObject::tr("● Live"));
                liveStatusLabel->setStyleSheet(QStringLiteral("color: #2e8b57; font-weight: bold;"));
            }
            else if (anyUnpaused)
            {
                liveStatusLabel->setText(QObject::tr("● Local"));
                liveStatusLabel->setStyleSheet(QStringLiteral("font-weight: bold;"));
            }
            else
            {
                liveStatusLabel->setText(QObject::tr("❚❚ Paused"));
                liveStatusLabel->setStyleSheet(QString());
            }
        }
    }

    // ---- Public helpers for dialogs ----

    void QtWindow::openTrimDialog(const Sound &sound)
    {
        TrimDialog dlg(this, sound, mainWindow.get());
        if (dlg.exec() == QDialog::Accepted)
        {
            setSoundTrim(sound.id, dlg.selectedStartMs(), dlg.selectedEndMs());
            rebuildSounds();
            showStatusMessage(QObject::tr("Saved trim markers for \"%1\"").arg(QString::fromStdString(sound.name)),
                              false);
        }
    }

    void QtWindow::openHotkeyOverview()
    {
        if (!hotkeyOverviewDialog)
        {
            hotkeyOverviewDialog = new HotkeyOverviewDialog(this, mainWindow.get());
        }
        hotkeyOverviewDialog->refresh();
        hotkeyOverviewDialog->show();
        hotkeyOverviewDialog->raise();
        hotkeyOverviewDialog->activateWindow();
    }

    void QtWindow::openRecorderDialog()
    {
        if (!recorderDialog)
        {
            recorderDialog = new RecorderDialog(this, mainWindow.get());
        }
        recorderDialog->refresh();
        recorderDialog->show();
        recorderDialog->raise();
        recorderDialog->activateWindow();
    }

    void QtWindow::showStatusMessage(const QString &message, bool isError)
    {
        if (mainWindow && mainWindow->statusBar())
        {
            mainWindow->statusBar()->showMessage(isError ? (QObject::tr("Error: ") + message) : message, 4500);
        }
    }

    void QtWindow::applySettingsFromUi(const Settings &next)
    {
        if (next.useAsDefaultDevice || !next.outputs.empty())
        {
            userDeselectedAllOutputs = false;
        }
        const auto oldTheme = Globals::gSettings.theme;
        const auto oldViewMode = Globals::gSettings.viewMode;
        changeSettings(next);
        if (Globals::gSettings.theme != oldTheme)
        {
            applyTheme();
        }
        syncControlsFromSettings();
        if (Globals::gSettings.viewMode != oldViewMode)
        {
            rebuildSounds();
        }
        if (settingsDialog && settingsDialog->isVisible())
        {
            settingsDialog->refreshValues();
        }
        refreshAudioApps(true);
    }

    void QtWindow::refreshTabById(std::uint32_t tabId)
    {
        refreshTab(tabId);
        rebuildTabs();
        rebuildSounds();
    }

    void QtWindow::togglePassthroughApp(const std::string &application)
    {
        if (!Globals::gAudioBackend)
        {
            return;
        }
        auto active = Globals::gAudioBackend->currentlyPassedThrough();
        if (active.count(application))
        {
            stopPassthrough(application);
        }
        else
        {
            startPassthrough(application);
        }
    }

    std::vector<std::shared_ptr<IconPlaybackApp>> QtWindow::fetchPlaybackApps()
    {
        return getPlayback();
    }

    std::optional<std::vector<int>> QtWindow::promptHotkey(const QString &label, const std::vector<int> &currentKeys,
                                                           QWidget *parent)
    {
        HotkeyDialog dlg(label, currentKeys, parent ? parent : mainWindow.get());
        activeHotkeyDialog = &dlg;
        const int res = dlg.exec();
        activeHotkeyDialog = nullptr;
        if (res == QDialog::Accepted)
        {
            return dlg.selectedKeys();
        }
        return std::nullopt;
    }

    // ---- Window overrides ----

    void QtWindow::show()
    {
        if (mainWindow)
        {
            mainWindow->show();
            mainWindow->raise();
            mainWindow->activateWindow();
        }
    }

    void QtWindow::mainLoop()
    {
        if (app)
        {
            app->exec();
        }
        {
            std::lock_guard<std::mutex> lock(appMutex);
            shuttingDown = true;
            if (aliveToken)
            {
                aliveToken->store(false);
            }
        }
        stopAudioRefresh();
        if (tabWatchDebounce)
        {
            tabWatchDebounce->stop();
            delete tabWatchDebounce;
            tabWatchDebounce = nullptr;
        }
        if (tabFolderWatcher)
        {
            delete tabFolderWatcher;
            tabFolderWatcher = nullptr;
        }
        Globals::gHotKeys.stop();
        if (instanceNotifier)
        {
            instanceNotifier->setEnabled(false);
            delete instanceNotifier;
            instanceNotifier = nullptr;
        }
        if (unixSignalNotifier)
        {
            unixSignalNotifier->setEnabled(false);
            delete unixSignalNotifier;
            unixSignalNotifier = nullptr;
        }
        closeUnixSignalPipe();
        if (trayIcon)
        {
            trayIcon->hide();
        }
        appKeyFilter = nullptr;
        mainWindow.reset();
        {
            std::lock_guard<std::mutex> lock(appMutex);
            app.reset();
        }
        Fancy::fancy.logTime().message() << "UI exited" << std::endl;
    }

    Settings QtWindow::changeSettings(Settings newSettings)
    {
        const auto oldAutoRefresh = Globals::gSettings.autoRefreshAudioDevices;
        const auto oldBackend = Globals::gSettings.audioBackend;
        if (newSettings.audioBackend != oldBackend)
        {
            stopAudioRefresh();
        }
        auto rtn = Window::changeSettings(newSettings);
        if (rtn.audioBackend != oldBackend && switchOnConnectBanner)
        {
            if (auto pulseBackend = std::dynamic_pointer_cast<PulseAudio>(Globals::gAudioBackend))
            {
                switchOnConnectBanner->setVisible(pulseBackend->switchOnConnectPresent());
            }
            else
            {
                switchOnConnectBanner->setVisible(false);
            }
        }
        if (rtn.autoRefreshAudioDevices != oldAutoRefresh || rtn.audioBackend != oldBackend)
        {
            setupAudioRefresh();
        }
        updateTrayState();
        return rtn;
    }

    void QtWindow::onAdminRequired() {}

    void QtWindow::onSettingsChanged()
    {
        invokeOnMainThread([this] {
            applyTheme();
            syncControlsFromSettings();
            updateTrayState();
            if (settingsDialog)
            {
                settingsDialog->refreshValues();
            }
        });
    }

    void QtWindow::onSwitchOnConnectDetected(bool state)
    {
        invokeOnMainThread([this, state] {
            if (switchOnConnectBanner)
            {
                switchOnConnectBanner->setVisible(state);
            }
        });
    }

    void QtWindow::onError(const Enums::ErrorCode &error)
    {
        invokeOnMainThread([this, error] { showStatusMessage(errorCodeMessage(error), true); });
    }

    void QtWindow::onSoundPlayed(const PlayingSound &sound)
    {
        Window::onSoundPlayed(sound);
        PlayingSound copy(sound);
        invokeOnMainThread([this, copy = std::move(copy)] { addOrUpdatePlayingRow(copy); });
    }

    void QtWindow::onSoundFinished(const PlayingSound &sound)
    {
        PlayingSound copy(sound);
        invokeOnMainThread([this, copy = std::move(copy)] {
            Window::onSoundFinished(copy);
            removePlayingRow(copy.id);
        });
    }

    void QtWindow::onAllSoundsFinished()
    {
        invokeOnMainThread([this] {
            Window::onAllSoundsFinished();
            clearPlayingRows();
        });
    }

    void QtWindow::schedulePlaySound(std::uint32_t soundId)
    {
        invokeOnMainThread([this, soundId] {
            if (auto ps = playSound(soundId))
            {
                addOrUpdatePlayingRow(*ps);
            }
        });
    }

    void QtWindow::onSoundProgressed(const PlayingSound &sound)
    {
        if (isGroupedRemoteSound(sound.id))
        {
            return;
        }
        PlayingSound copy(sound);
        invokeOnMainThread([this, copy = std::move(copy)] { updatePlayingRowProgress(copy); });
    }

    void QtWindow::onHotKeyReceived(const std::vector<int> &keys)
    {
        invokeOnMainThread([this, keys] {
            if (activeHotkeyDialog)
            {
                activeHotkeyDialog->setRecordedKeys(keys);
            }
        });
    }

    void QtWindow::onDownloadProgressed(float progress, const std::string &eta)
    {
        invokeOnMainThread([this, progress, eta] {
            if (downloaderDialog)
            {
                downloaderDialog->setDownloadProgress(progress, eta);
            }
        });
    }
} // namespace Soundux::Objects
#endif
