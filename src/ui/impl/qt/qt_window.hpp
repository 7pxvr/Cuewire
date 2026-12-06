#pragma once
#if defined(SOUNDUX_UI_QT)
#include <QList>
#include <QMainWindow>
#include <QPointer>
#include <QUrl>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <ui/ui.hpp>
#include <vector>

class QAction;
class QApplication;
class QComboBox;
class QFrame;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenu;
class QPushButton;
class QSlider;
class QSocketNotifier;
class QStackedWidget;
class QSystemTrayIcon;
class QTabBar;
class QTimer;
class QToolButton;
class QTreeWidget;
class QVBoxLayout;

namespace Soundux::Objects
{
    class DownloaderDialog;
    class HotkeyDialog;
    class PassthroughDialog;
    class SettingsDialog;

    class QtWindow : public Window
    {
        friend class SettingsDialog;
        friend class PassthroughDialog;
        friend class DownloaderDialog;

      private:
        struct PlayingRow
        {
            QWidget *container = nullptr;
            QToolButton *pauseBtn = nullptr;
            QLabel *nameLabel = nullptr;
            QSlider *seekSlider = nullptr;
            QLabel *timeLabel = nullptr;
            QToolButton *repeatBtn = nullptr;
            bool paused = false;
            bool repeat = false;
            std::uint32_t soundId = 0;
        };

        std::unique_ptr<QApplication> app;
        std::unique_ptr<QMainWindow> mainWindow;

        // Toolbar / top controls
        QLineEdit *searchEdit = nullptr;
        QComboBox *viewModeCombo = nullptr;
        QComboBox *sortModeCombo = nullptr;
        QToolButton *favoritesBtn = nullptr;
        QTabBar *tabBar = nullptr;

        // Inline banners
        QFrame *updateBanner = nullptr;
        QLabel *updateBannerLabel = nullptr;
        QFrame *switchOnConnectBanner = nullptr;

        // Sound views
        QStackedWidget *viewStack = nullptr;
        QTreeWidget *listTree = nullptr;
        QListWidget *gridList = nullptr;
        QWidget *emptyStatePage = nullptr;
        QLabel *emptyStateLabel = nullptr;
        QPushButton *emptyStateAddBtn = nullptr;

        // Playing strip
        QFrame *playingFrame = nullptr;
        QVBoxLayout *playingLayout = nullptr;
        std::map<std::uint32_t, PlayingRow> playingRows;

        // Bottom output & volume bar
        QLabel *outputsHeaderLabel = nullptr;
        QWidget *outputsContainer = nullptr;
        QHBoxLayout *outputsLayout = nullptr;
        QSlider *localVolSlider = nullptr;
        QLabel *localVolLabel = nullptr;
        QPushButton *syncVolBtn = nullptr;
        QSlider *remoteVolSlider = nullptr;
        QLabel *remoteVolLabel = nullptr;
        QPushButton *stopAllBtn = nullptr;
        QLabel *backendStatusLabel = nullptr;

        // Tray
        QSystemTrayIcon *trayIcon = nullptr;
        QMenu *trayMenu = nullptr;
        QAction *trayShowHideAction = nullptr;
        QAction *trayMuteAction = nullptr;
        QAction *trayTabHotkeysAction = nullptr;
        bool trayAvailable = false;

        // Dialogs (non-modal / active modal tracker)
        QPointer<HotkeyDialog> activeHotkeyDialog;
        QPointer<SettingsDialog> settingsDialog;
        QPointer<PassthroughDialog> passthroughDialog;
        QPointer<DownloaderDialog> downloaderDialog;

        // Audio refresh & app-level filters/signals
        QObject *appKeyFilter = nullptr;
        QSocketNotifier *unixSignalNotifier = nullptr;
        QSocketNotifier *pipewireNotifier = nullptr;
        QTimer *audioDebounceTimer = nullptr;
        QTimer *audioFallbackTimer = nullptr;
        std::string audioAppSignature;

        std::atomic<bool> shuttingDown = false;
        int fakeArgc = 1;
        char fakeArg0[16] = "soundux";
        char *fakeArgv[2] = {fakeArg0, nullptr};

        void buildUi();
        void buildMenuBar();
        void applyTheme();
        void setupTray();
        void updateTrayState();
        void setupAudioRefresh();
        void stopAudioRefresh();
        void refreshAudioApps(bool force = false);
        void checkVersionAsync();

        void rebuildTabs();
        void rebuildSounds();
        void syncControlsFromSettings();
        void handleAddTabResult(const std::vector<Tab> &addedTabs);
        void handleDroppedUrls(const QList<QUrl> &urls);
        void updateSoundPlayingIndicators();
        void openSoundContextMenu(std::uint32_t soundId, const QPoint &globalPos);
        void addOrUpdatePlayingRow(const PlayingSound &sound);
        void updatePlayingRowProgress(const PlayingSound &sound);
        void removePlayingRow(std::uint32_t playingId);
        void clearPlayingRows();
        void updateStopAllButton();

      public:
        void invokeOnMainThread(std::function<void()> fn);
        void showStatusMessage(const QString &message, bool isError);
        void applySettingsFromUi(const Settings &next);
        void refreshTabById(std::uint32_t tabId);
        void togglePassthroughApp(const std::string &application);
        std::vector<std::shared_ptr<IconPlaybackApp>> fetchPlaybackApps();
        std::optional<std::vector<int>> promptHotkey(const QString &label, const std::vector<int> &currentKeys,
                                                     QWidget *parent = nullptr);

      protected:
        void onAllSoundsFinished() override;
        Settings changeSettings(Settings newSettings) override;

      public:
        QtWindow();
        ~QtWindow() override;

        void show() override;
        void setup() override;
        void mainLoop() override;

        void onAdminRequired() override;
        void onSettingsChanged() override;
        void onSwitchOnConnectDetected(bool state) override;
        void onError(const Enums::ErrorCode &error) override;
        void onSoundPlayed(const PlayingSound &sound) override;
        void onSoundFinished(const PlayingSound &sound) override;
        void onSoundProgressed(const PlayingSound &sound) override;
        void onHotKeyReceived(const std::vector<int> &keys) override;
        void onDownloadProgressed(float progress, const std::string &eta) override;
    };
} // namespace Soundux::Objects
#endif
