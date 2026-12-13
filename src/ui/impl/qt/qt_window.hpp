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
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <ui/ui.hpp>
#include <vector>

class QAction;
class QApplication;
class QComboBox;
class QFileSystemWatcher;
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
    class HotkeyOverviewDialog;
    class PassthroughDialog;
    class RecorderDialog;
    class SettingsDialog;
    class TrimDialog;

    class QtWindow : public Window
    {
        friend class SettingsDialog;
        friend class PassthroughDialog;
        friend class DownloaderDialog;
        friend class HotkeyOverviewDialog;
        friend class TrimDialog;
        friend class RecorderDialog;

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
            bool isLocalOnly = false;
            std::uint32_t soundId = 0;
        };

        struct PassthroughRow
        {
            QWidget *container = nullptr;
            QToolButton *pauseBtn = nullptr;
            QLabel *iconLabel = nullptr;
            QLabel *nameLabel = nullptr;
            QLabel *badgeLabel = nullptr;
            QLabel *volIconLabel = nullptr;
            QSlider *volumeSlider = nullptr;
            QLabel *volumeLabel = nullptr;
            bool paused = false;
            int volume = 100;
        };

        std::unique_ptr<QApplication> app;
        mutable std::mutex appMutex;
        std::shared_ptr<std::atomic<bool>> aliveToken = std::make_shared<std::atomic<bool>>(true);
        std::unique_ptr<QMainWindow> mainWindow;

        // Toolbar / top controls
        QLineEdit *searchEdit = nullptr;
        QToolButton *searchAllTabsBtn = nullptr;
        QComboBox *sortModeCombo = nullptr;
        QToolButton *viewListBtn = nullptr;
        QToolButton *viewGridBtn = nullptr;
        QToolButton *viewPadBtn = nullptr;
        QComboBox *sequenceModeCombo = nullptr;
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
        std::map<std::string, PassthroughRow> passthroughRows;

        // Bottom output & volume bar
        QLabel *outputsHeaderLabel = nullptr;
        QPushButton *outputTargetBtn = nullptr;
        QMenu *outputTargetMenu = nullptr;
        QComboBox *routingModeCombo = nullptr;
        QToolButton *localMuteBtn = nullptr;
        QSlider *localVolSlider = nullptr;
        QLabel *localVolLabel = nullptr;
        QToolButton *syncVolBtn = nullptr;
        QToolButton *remoteMuteBtn = nullptr;
        QSlider *remoteVolSlider = nullptr;
        QLabel *remoteVolLabel = nullptr;
        QToolButton *pauseAllBtn = nullptr;
        QToolButton *stopAllBtn = nullptr;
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
        QPointer<HotkeyOverviewDialog> hotkeyOverviewDialog;
        QPointer<RecorderDialog> recorderDialog;

        // Audio refresh, folder watching & app-level filters/signals
        QObject *appKeyFilter = nullptr;
        QObject *middleClickFilter = nullptr;
        QSocketNotifier *instanceNotifier = nullptr;
        QSocketNotifier *unixSignalNotifier = nullptr;
        QSocketNotifier *pipewireNotifier = nullptr;
        QTimer *audioDebounceTimer = nullptr;
        QTimer *audioFallbackTimer = nullptr;
        QTimer *pipewireReconnectTimer = nullptr;
        QFileSystemWatcher *tabFolderWatcher = nullptr;
        QTimer *tabWatchDebounce = nullptr;
        std::set<std::string> dirtyWatchedPaths;
        std::string audioAppSignature;

        std::atomic<bool> shuttingDown = false;
        std::atomic<bool> durationProbeRunning = false;
        bool userDeselectedAllOutputs = false;
        bool clipboardCut = false;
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
        void schedulePipeWireReconnect();
        void refreshAudioApps(bool force = false);
        void checkVersionAsync();

        void rebuildTabs();
        void rebuildSounds();
        void probeMissingDurationsAsync();
        void updateSoundDurationInViews(std::uint32_t soundId, std::uint64_t durationMs);
        void syncTabFolderWatcher();
        void syncControlsFromSettings();
        void handleAddTabResult(const std::vector<Tab> &addedTabs);
        void handleDroppedUrls(const QList<QUrl> &urls, std::optional<std::uint32_t> explicitTargetTabId = std::nullopt);
        std::vector<std::uint32_t> selectedSoundIds() const;
        void transferSoundsToTabUi(const std::vector<std::uint32_t> &soundIds, std::uint32_t targetTabId,
                                   bool copyOnly);
        void duplicateSoundsUi(const std::vector<std::uint32_t> &soundIds);
        void renameSoundUi(std::uint32_t soundId);
        void deleteSoundsUi(const std::vector<std::uint32_t> &soundIds);
        void favoriteSoundsUi(const std::vector<std::uint32_t> &soundIds, bool favorite);
        void copySoundsToClipboard(const std::vector<std::uint32_t> &soundIds, bool cut);
        void pasteFromClipboard();
        void locateSoundInUi(std::uint32_t soundId);
        void updateSoundPlayingIndicators();
        void openSoundContextMenu(std::uint32_t soundId, const QPoint &globalPos);
        void addOrUpdatePlayingRow(const PlayingSound &sound);
        void updatePlayingRowProgress(const PlayingSound &sound);
        void removePlayingRow(std::uint32_t playingId);
        void clearPlayingRows();
        void syncPassthroughRows();
        void updateStopAllButton();
        void updateLiveAndPlaybackControls();
        void updateMixerStyles();

      public:
        bool isShuttingDown() const
        {
            return shuttingDown.load();
        }
        std::shared_ptr<std::atomic<bool>> lifetimeToken() const
        {
            return aliveToken;
        }
        void invokeOnMainThread(std::function<void()> fn) override;
        void showStatusMessage(const QString &message, bool isError);
        void applySettingsFromUi(const Settings &next);
        void refreshTabById(std::uint32_t tabId);
        void rebuildSoundsFromExternal() { rebuildSounds(); }
        void setSoundHotkey(std::uint32_t id, const std::vector<int> &keys) { setHotkey(id, keys); }
        void openTrimDialog(const Sound &sound);
        void openHotkeyOverview();
        void openRecorderDialog();
        void togglePassthroughApp(const std::string &application);
        void stopAllPassthroughFromUi();
        std::vector<std::shared_ptr<IconPlaybackApp>> fetchPlaybackApps();
        std::optional<std::vector<int>> promptHotkey(const QString &label, const std::vector<int> &currentKeys,
                                                     QWidget *parent = nullptr,
                                                     std::optional<std::uint32_t> targetSoundId = std::nullopt);

      protected:
        void onAllSoundsFinished() override;
        void schedulePlaySound(std::uint32_t soundId) override;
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
