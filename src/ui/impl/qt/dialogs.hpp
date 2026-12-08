#pragma once
#if defined(SOUNDUX_UI_QT)
#include <QDialog>
#include <QIcon>
#include <QString>
#include <core/objects/objects.hpp>
#include <core/objects/settings.hpp>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;
class QSlider;
class QSpinBox;
class QTabWidget;

namespace Soundux::Objects
{
    class QtWindow;

    QIcon iconFromSpec(const std::string &iconSpec);

    class HotkeyDialog : public QDialog
    {
        Q_OBJECT

      private:
        QLabel *promptLabel = nullptr;
        QLabel *sequenceLabel = nullptr;
        std::vector<int> currentKeys;

      protected:
        void keyPressEvent(QKeyEvent *event) override;
        void keyReleaseEvent(QKeyEvent *event) override;
        void showEvent(QShowEvent *event) override;
        void closeEvent(QCloseEvent *event) override;

      public:
        HotkeyDialog(const QString &targetLabel, const std::vector<int> &initialKeys, QWidget *parent = nullptr);
        ~HotkeyDialog() override;

        void setRecordedKeys(const std::vector<int> &keys);
        std::vector<int> selectedKeys() const { return currentKeys; }
    };

    class CustomVolumeDialog : public QDialog
    {
        Q_OBJECT

      private:
        QCheckBox *localCheck = nullptr;
        QSlider *localSlider = nullptr;
        QSpinBox *localSpin = nullptr;
        QCheckBox *remoteCheck = nullptr;
        QSlider *remoteSlider = nullptr;
        QSpinBox *remoteSpin = nullptr;

      protected:
        void changeEvent(QEvent *event) override;

      public:
        CustomVolumeDialog(const Sound &sound, QWidget *parent = nullptr);

        std::optional<int> localVolume() const;
        std::optional<int> remoteVolume() const;
    };

    class PassthroughDialog : public QDialog
    {
        Q_OBJECT

      private:
        QtWindow *owner = nullptr;
        QListWidget *appList = nullptr;
        QPushButton *toggleButton = nullptr;
        QPushButton *stopAllButton = nullptr;

        void updateButtonState();

      public:
        explicit PassthroughDialog(QtWindow *owner, QWidget *parent = nullptr);
        void refreshList();
    };

    class DownloaderDialog : public QDialog
    {
        Q_OBJECT

      private:
        QtWindow *owner = nullptr;
        QLineEdit *urlEdit = nullptr;
        QLabel *targetTabLabel = nullptr;
        QPushButton *fetchButton = nullptr;
        QPushButton *downloadButton = nullptr;
        QPushButton *cancelButton = nullptr;
        QLabel *infoLabel = nullptr;
        QProgressBar *progressBar = nullptr;
        QLabel *statusLabel = nullptr;
        bool busy = false;
        QString pendingTitle;

        void setBusy(bool state, bool cancellable = false);

      protected:
        void showEvent(QShowEvent *event) override;

      public:
        explicit DownloaderDialog(QtWindow *owner, QWidget *parent = nullptr);
        void refreshTargetTab();
        void setDownloadProgress(float progress, const std::string &eta);
    };

    class SettingsDialog : public QDialog
    {
        Q_OBJECT

      private:
        QtWindow *owner = nullptr;
        QTabWidget *tabWidget = nullptr;
        QComboBox *themeCombo = nullptr;
        QComboBox *viewModeCombo = nullptr;
        QComboBox *backendCombo = nullptr;
        QCheckBox *allowMultipleCheck = nullptr;
        QCheckBox *autoRefreshCheck = nullptr;
        QCheckBox *rememberAppsCheck = nullptr;
        QCheckBox *useDefaultCheck = nullptr;
        QCheckBox *mutePlaybackCheck = nullptr;
        QCheckBox *allowOverlapCheck = nullptr;
        QCheckBox *normalizeCheck = nullptr;
        QDoubleSpinBox *targetDbSpin = nullptr;
        QPushButton *calibrateMicBtn = nullptr;
        QPushButton *analyzeAllBtn = nullptr;
        QCheckBox *tabHotkeysCheck = nullptr;
        QCheckBox *minimizeTrayCheck = nullptr;
        QCheckBox *deleteTrashCheck = nullptr;
        QPushButton *stopHotkeyBtn = nullptr;
        QPushButton *randomHotkeyBtn = nullptr;
        QPushButton *pttKeysBtn = nullptr;

        void syncFromGlobal();
        void applySetting(const std::function<void(Settings &)> &mutator);

      public:
        SettingsDialog(QtWindow *owner, bool trayAvailable, QWidget *parent = nullptr);
        void refreshValues();
        void selectTab(int index);
    };
} // namespace Soundux::Objects
#endif
