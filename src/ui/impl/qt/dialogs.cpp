#if defined(SOUNDUX_UI_QT)
#include "dialogs.hpp"
#include "qt_window.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <core/global/globals.hpp>
#include <filesystem>
#include <helper/audio/audio.hpp>
#include <helper/misc/misc.hpp>
#include <helper/systeminfo/systeminfo.hpp>
#include <helper/ytdl/youtube-dl.hpp>
#include <thread>

namespace Soundux::Objects
{
    QIcon iconFromSpec(const std::string &iconSpec)
    {
        if (iconSpec.empty())
        {
            return {};
        }

        std::error_code ec;
        if (std::filesystem::is_regular_file(iconSpec, ec))
        {
            return QIcon(QString::fromStdString(iconSpec));
        }
        return QIcon::fromTheme(QString::fromStdString(iconSpec));
    }

    // ======================== HotkeyDialog ========================

    HotkeyDialog::HotkeyDialog(const QString &targetLabel, const std::vector<int> &initialKeys, QWidget *parent)
        : QDialog(parent), currentKeys(initialKeys)
    {
        setWindowTitle(tr("Set Hotkey"));
        setModal(true);
        setMinimumWidth(380);

        auto *layout = new QVBoxLayout(this);

        promptLabel = new QLabel(tr("Press a key combination for \"%1\":").arg(targetLabel), this);
        promptLabel->setWordWrap(true);
        layout->addWidget(promptLabel);

        sequenceLabel = new QLabel(this);
        sequenceLabel->setFrameShape(QFrame::StyledPanel);
        sequenceLabel->setFrameShadow(QFrame::Sunken);
        sequenceLabel->setAlignment(Qt::AlignCenter);
        sequenceLabel->setMinimumHeight(44);
        QFont seqFont = sequenceLabel->font();
        seqFont.setBold(true);
        seqFont.setPointSize(seqFont.pointSize() + 1);
        sequenceLabel->setFont(seqFont);
        layout->addWidget(sequenceLabel);

        setRecordedKeys(initialKeys);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        auto *clearBtn = buttons->addButton(tr("Clear"), QDialogButtonBox::ResetRole);
        connect(clearBtn, &QPushButton::clicked, this, [this] { setRecordedKeys({}); });
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        layout->addWidget(buttons);
    }

    HotkeyDialog::~HotkeyDialog()
    {
        Globals::gHotKeys.shouldNotify(false);
    }

    void HotkeyDialog::showEvent(QShowEvent *event)
    {
        QDialog::showEvent(event);
        Globals::gHotKeys.shouldNotify(true);
        grabKeyboard();
    }

    void HotkeyDialog::closeEvent(QCloseEvent *event)
    {
        releaseKeyboard();
        Globals::gHotKeys.shouldNotify(false);
        QDialog::closeEvent(event);
    }

    void HotkeyDialog::keyPressEvent(QKeyEvent *event)
    {
        if (event->isAutoRepeat())
        {
            return;
        }
        const int key = event->key();
        if (key != 0 && key != Qt::Key_unknown && Helpers::isWaylandSession())
        {
            Globals::gHotKeys.onKeyDown(key);
        }
    }

    void HotkeyDialog::keyReleaseEvent(QKeyEvent *event)
    {
        if (event->isAutoRepeat())
        {
            return;
        }
        const int key = event->key();
        if (key != 0 && key != Qt::Key_unknown && Helpers::isWaylandSession())
        {
            Globals::gHotKeys.onKeyUp(key);
        }
    }

    void HotkeyDialog::setRecordedKeys(const std::vector<int> &keys)
    {
        currentKeys = keys;
        const auto seq = Globals::gHotKeys.getKeySequence(keys);
        sequenceLabel->setText(seq.empty() ? tr("Listening for keys...") : QString::fromStdString(seq));
    }

    // ======================== CustomVolumeDialog ========================

    CustomVolumeDialog::CustomVolumeDialog(const Sound &sound, QWidget *parent) : QDialog(parent)
    {
        setWindowTitle(tr("Custom Volume"));
        setModal(true);
        setMinimumWidth(380);

        auto *layout = new QVBoxLayout(this);
        auto *titleLabel = new QLabel(QString::fromStdString(sound.name), this);
        QFont boldFont = titleLabel->font();
        boldFont.setBold(true);
        titleLabel->setFont(boldFont);
        layout->addWidget(titleLabel);

        auto *form = new QFormLayout();

        localCheck = new QCheckBox(tr("Override local volume"), this);
        localCheck->setChecked(sound.localVolume.has_value());
        localSlider = new QSlider(Qt::Horizontal, this);
        localSlider->setRange(0, 100);
        localSlider->setValue(sound.localVolume.value_or(Globals::gSettings.localVolume));
        localSpin = new QSpinBox(this);
        localSpin->setRange(0, 100);
        localSpin->setSuffix(QStringLiteral("%"));
        localSpin->setValue(localSlider->value());
        localSlider->setEnabled(localCheck->isChecked());
        localSpin->setEnabled(localCheck->isChecked());

        connect(localCheck, &QCheckBox::toggled, localSlider, &QWidget::setEnabled);
        connect(localCheck, &QCheckBox::toggled, localSpin, &QWidget::setEnabled);
        connect(localSlider, &QSlider::valueChanged, localSpin, &QSpinBox::setValue);
        connect(localSpin, qOverload<int>(&QSpinBox::valueChanged), localSlider, &QSlider::setValue);

        auto *localRow = new QHBoxLayout();
        localRow->addWidget(localSlider);
        localRow->addWidget(localSpin);
        form->addRow(localCheck);
        form->addRow(tr("Local:"), localRow);

        remoteCheck = new QCheckBox(tr("Override remote volume"), this);
        remoteCheck->setChecked(sound.remoteVolume.has_value());
        remoteSlider = new QSlider(Qt::Horizontal, this);
        remoteSlider->setRange(0, 100);
        remoteSlider->setValue(sound.remoteVolume.value_or(Globals::gSettings.remoteVolume));
        remoteSpin = new QSpinBox(this);
        remoteSpin->setRange(0, 100);
        remoteSpin->setSuffix(QStringLiteral("%"));
        remoteSpin->setValue(remoteSlider->value());
        remoteSlider->setEnabled(remoteCheck->isChecked());
        remoteSpin->setEnabled(remoteCheck->isChecked());

        connect(remoteCheck, &QCheckBox::toggled, remoteSlider, &QWidget::setEnabled);
        connect(remoteCheck, &QCheckBox::toggled, remoteSpin, &QWidget::setEnabled);
        connect(remoteSlider, &QSlider::valueChanged, remoteSpin, &QSpinBox::setValue);
        connect(remoteSpin, qOverload<int>(&QSpinBox::valueChanged), remoteSlider, &QSlider::setValue);

        auto *remoteRow = new QHBoxLayout();
        remoteRow->addWidget(remoteSlider);
        remoteRow->addWidget(remoteSpin);
        form->addRow(remoteCheck);
        form->addRow(tr("Remote:"), remoteRow);

        layout->addLayout(form);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        auto *resetBtn = buttons->addButton(tr("Reset"), QDialogButtonBox::ResetRole);
        connect(resetBtn, &QPushButton::clicked, this, [this] {
            localCheck->setChecked(false);
            remoteCheck->setChecked(false);
            accept();
        });
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        layout->addWidget(buttons);
    }

    std::optional<int> CustomVolumeDialog::localVolume() const
    {
        return localCheck->isChecked() ? std::optional<int>(localSpin->value()) : std::nullopt;
    }

    std::optional<int> CustomVolumeDialog::remoteVolume() const
    {
        return remoteCheck->isChecked() ? std::optional<int>(remoteSpin->value()) : std::nullopt;
    }

    // ======================== PassthroughDialog ========================

    PassthroughDialog::PassthroughDialog(QtWindow *owner, QWidget *parent) : QDialog(parent), owner(owner)
    {
        setWindowTitle(tr("App Passthrough"));
        setMinimumSize(420, 340);

        auto *layout = new QVBoxLayout(this);
        auto *desc = new QLabel(
            tr("Route audio from a running playback application through your selected Soundux output."), this);
        desc->setWordWrap(true);
        layout->addWidget(desc);

        appList = new QListWidget(this);
        appList->setIconSize(QSize(24, 24));
        appList->setAlternatingRowColors(true);
        layout->addWidget(appList);

        auto *btnRow = new QHBoxLayout();
        toggleButton = new QPushButton(tr("Pass Through"), this);
        toggleButton->setEnabled(false);
        auto *stopAllBtn = new QPushButton(tr("Stop All"), this);
        auto *refreshBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("view-refresh")), tr("Refresh"), this);
        auto *closeBtn = new QPushButton(tr("Close"), this);

        btnRow->addWidget(toggleButton);
        btnRow->addWidget(stopAllBtn);
        btnRow->addStretch();
        btnRow->addWidget(refreshBtn);
        btnRow->addWidget(closeBtn);
        layout->addLayout(btnRow);

        connect(appList, &QListWidget::currentItemChanged, this, [this] { updateButtonState(); });
        connect(appList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
            if (!item)
            {
                return;
            }
            this->owner->togglePassthroughApp(item->data(Qt::UserRole).toString().toStdString());
            refreshList();
        });
        connect(toggleButton, &QPushButton::clicked, this, [this] {
            if (auto *item = appList->currentItem())
            {
                this->owner->togglePassthroughApp(item->data(Qt::UserRole).toString().toStdString());
                refreshList();
            }
        });
        connect(stopAllBtn, &QPushButton::clicked, this, [this] {
            if (Globals::gAudioBackend)
            {
                Globals::gAudioBackend->stopAllPassthrough();
                const auto playing = Globals::gAudio.getPlayingSounds();
                const bool anyRemotePlaying = std::any_of(
                    playing.begin(), playing.end(),
                    [](const PlayingSound &ps) { return !ps.isPreview && !ps.playbackDevice.isDefault; });
                if (!anyRemotePlaying)
                {
                    Globals::gAudioBackend->stopSoundInput();
                }
            }
            refreshList();
        });
        connect(refreshBtn, &QPushButton::clicked, this, &PassthroughDialog::refreshList);
        connect(closeBtn, &QPushButton::clicked, this, &QDialog::close);

        refreshList();
    }

    void PassthroughDialog::refreshList()
    {
        QString prevApp;
        if (auto *cur = appList->currentItem())
        {
            prevApp = cur->data(Qt::UserRole).toString();
        }

        appList->clear();
        auto apps = owner->fetchPlaybackApps();
        auto active =
            Globals::gAudioBackend ? Globals::gAudioBackend->currentlyPassedThrough() : std::set<std::string>{};

        for (const auto &app : apps)
        {
            const bool isPassed = active.count(app->application) > 0;
            auto label = QString::fromStdString(app->name);
            if (isPassed)
            {
                label += tr("  [Active]");
            }

            auto *item = new QListWidgetItem(iconFromSpec(app->appIcon), label, appList);
            item->setData(Qt::UserRole, QString::fromStdString(app->application));
            item->setData(Qt::UserRole + 1, isPassed);
            if (isPassed)
            {
                QFont f = item->font();
                f.setBold(true);
                item->setFont(f);
            }
            if (item->data(Qt::UserRole).toString() == prevApp)
            {
                appList->setCurrentItem(item);
            }
        }

        updateButtonState();
    }

    void PassthroughDialog::updateButtonState()
    {
        auto *item = appList->currentItem();
        if (!item)
        {
            toggleButton->setEnabled(false);
            toggleButton->setText(tr("Pass Through"));
            return;
        }
        toggleButton->setEnabled(true);
        const bool isPassed = item->data(Qt::UserRole + 1).toBool();
        toggleButton->setText(isPassed ? tr("Stop Passthrough") : tr("Pass Through"));
    }

    // ======================== DownloaderDialog ========================

    DownloaderDialog::DownloaderDialog(QtWindow *owner, QWidget *parent) : QDialog(parent), owner(owner)
    {
        setWindowTitle(tr("Downloader (yt-dlp / youtube-dl)"));
        setMinimumWidth(460);

        auto *layout = new QVBoxLayout(this);

        if (!Globals::gYtdl.available())
        {
            auto *warn = new QLabel(
                tr("yt-dlp (or youtube-dl) and ffmpeg are not installed. Install both to download audio."), this);
            warn->setWordWrap(true);
            warn->setFrameShape(QFrame::StyledPanel);
            warn->setMargin(8);
            layout->addWidget(warn);
        }

        auto *urlRow = new QHBoxLayout();
        urlEdit = new QLineEdit(this);
        urlEdit->setPlaceholderText(tr("Paste media URL..."));
        urlEdit->setEnabled(Globals::gYtdl.available());
        fetchButton = new QPushButton(tr("Fetch Info"), this);
        fetchButton->setEnabled(Globals::gYtdl.available());
        urlRow->addWidget(urlEdit);
        urlRow->addWidget(fetchButton);
        layout->addLayout(urlRow);

        infoLabel = new QLabel(this);
        infoLabel->setWordWrap(true);
        infoLabel->setVisible(false);
        layout->addWidget(infoLabel);

        progressBar = new QProgressBar(this);
        progressBar->setRange(0, 100);
        progressBar->setVisible(false);
        layout->addWidget(progressBar);

        statusLabel = new QLabel(this);
        statusLabel->setVisible(false);
        layout->addWidget(statusLabel);

        auto *btnRow = new QHBoxLayout();
        cancelButton = new QPushButton(tr("Cancel Download"), this);
        cancelButton->setVisible(false);
        downloadButton = new QPushButton(QIcon::fromTheme(QStringLiteral("download")), tr("Download"), this);
        downloadButton->setEnabled(Globals::gYtdl.available());
        auto *closeBtn = new QPushButton(tr("Close"), this);

        btnRow->addWidget(cancelButton);
        btnRow->addStretch();
        btnRow->addWidget(downloadButton);
        btnRow->addWidget(closeBtn);
        layout->addLayout(btnRow);

        connect(fetchButton, &QPushButton::clicked, this, [this] {
            const auto url = urlEdit->text().trimmed().toStdString();
            if (url.empty() || busy || !this->owner)
            {
                return;
            }
            setBusy(true, false);
            infoLabel->setVisible(false);
            statusLabel->setText(tr("Fetching metadata..."));
            statusLabel->setVisible(true);
            progressBar->setRange(0, 0);
            progressBar->setVisible(true);

            QPointer<DownloaderDialog> guard(this);
            auto alive = this->owner->lifetimeToken();
            auto *ownerPtr = this->owner;
            std::thread([guard, alive, ownerPtr, url] {
                auto info = Globals::gYtdl.getInfo(url);
                if (!alive || !alive->load() || !ownerPtr)
                {
                    return;
                }
                ownerPtr->invokeOnMainThread([guard, alive, info] {
                    if (!alive || !alive->load() || !guard)
                    {
                        return;
                    }
                    guard->setBusy(false);
                    guard->progressBar->setVisible(false);
                    guard->statusLabel->setVisible(false);
                    if (info && info->contains("title") && (*info)["title"].is_string())
                    {
                        guard->pendingTitle = QString::fromStdString((*info)["title"].get<std::string>());
                        QString summary = guard->pendingTitle;
                        if (info->contains("uploader") && (*info)["uploader"].is_string())
                        {
                            summary += QStringLiteral("\n") +
                                       QString::fromStdString((*info)["uploader"].get<std::string>());
                        }
                        guard->infoLabel->setText(summary);
                        guard->infoLabel->setVisible(true);
                    }
                });
            }).detach();
        });

        connect(downloadButton, &QPushButton::clicked, this, [this] {
            const auto url = urlEdit->text().trimmed().toStdString();
            if (url.empty() || busy || !this->owner)
            {
                return;
            }
            if (Globals::gData.getTabs().empty())
            {
                this->owner->showStatusMessage(tr("Add a folder tab first before downloading"), true);
                return;
            }

            setBusy(true, true);
            progressBar->setRange(0, 0);
            progressBar->setVisible(true);
            statusLabel->setText(tr("Starting download..."));
            statusLabel->setVisible(true);
            const auto targetTab = Globals::gSettings.selectedTab;
            const auto title = pendingTitle;

            QPointer<DownloaderDialog> guard(this);
            auto alive = this->owner->lifetimeToken();
            auto *ownerPtr = this->owner;
            std::thread([guard, alive, ownerPtr, url, targetTab, title] {
                const bool ok = Globals::gYtdl.download(url);
                if (!alive || !alive->load() || !ownerPtr)
                {
                    return;
                }
                ownerPtr->invokeOnMainThread([guard, alive, ownerPtr, ok, targetTab, title] {
                    if (!alive || !alive->load())
                    {
                        return;
                    }
                    if (guard)
                    {
                        guard->setBusy(false);
                        guard->progressBar->setVisible(false);
                        guard->statusLabel->setVisible(false);
                        if (ok)
                        {
                            guard->urlEdit->clear();
                            guard->infoLabel->setVisible(false);
                            guard->pendingTitle.clear();
                        }
                    }
                    if (ok)
                    {
                        ownerPtr->refreshTabById(targetTab);
                        ownerPtr->showStatusMessage(
                            title.isEmpty() ? QObject::tr("Download completed")
                                            : QObject::tr("Downloaded: %1").arg(title),
                            false);
                    }
                    else
                    {
                        ownerPtr->showStatusMessage(QObject::tr("Download failed or cancelled"), true);
                    }
                });
            }).detach();
        });

        connect(cancelButton, &QPushButton::clicked, this, [this] {
            Globals::gYtdl.killDownload();
            cancelButton->setEnabled(false);
            statusLabel->setText(tr("Cancelling..."));
        });
        connect(closeBtn, &QPushButton::clicked, this, &QDialog::close);
    }

    void DownloaderDialog::setBusy(bool state, bool cancellable)
    {
        busy = state;
        const bool avail = Globals::gYtdl.available();
        urlEdit->setEnabled(avail && !busy);
        fetchButton->setEnabled(avail && !busy);
        downloadButton->setEnabled(avail && !busy);
        cancelButton->setEnabled(true);
        cancelButton->setVisible(busy && cancellable);
    }

    void DownloaderDialog::setDownloadProgress(float progress, const std::string &eta)
    {
        if (!busy)
        {
            return;
        }
        progressBar->setRange(0, 100);
        progressBar->setValue(static_cast<int>(progress));
        progressBar->setVisible(true);
        statusLabel->setText(
            tr("Downloading: %1% (ETA: %2)").arg(static_cast<int>(progress)).arg(QString::fromStdString(eta)));
        statusLabel->setVisible(true);
    }

    // ======================== SettingsDialog ========================

    SettingsDialog::SettingsDialog(QtWindow *owner, bool trayAvailable, QWidget *parent)
        : QDialog(parent), owner(owner)
    {
        setWindowTitle(tr("Preferences"));
        setMinimumSize(500, 440);

        auto *rootLayout = new QVBoxLayout(this);
        auto *tabs = new QTabWidget(this);
        rootLayout->addWidget(tabs);

        // ---- General Tab ----
        auto *generalPage = new QWidget(this);
        auto *generalForm = new QFormLayout(generalPage);

        themeCombo = new QComboBox(generalPage);
        themeCombo->addItems({tr("System"), tr("Dark"), tr("Light")});
        generalForm->addRow(tr("Theme:"), themeCombo);

        viewModeCombo = new QComboBox(generalPage);
        viewModeCombo->addItems({tr("List"), tr("Grid"), tr("Emulated Launchpad")});
        generalForm->addRow(tr("View Mode:"), viewModeCombo);

        minimizeTrayCheck = new QCheckBox(tr("Minimize to system tray on close"), generalPage);
        minimizeTrayCheck->setEnabled(trayAvailable);
        if (!trayAvailable)
        {
            minimizeTrayCheck->setToolTip(tr("No system tray detected in this session"));
        }
        generalForm->addRow(minimizeTrayCheck);

        deleteTrashCheck = new QCheckBox(tr("Move deleted files to Trash"), generalPage);
        generalForm->addRow(deleteTrashCheck);

        tabs->addTab(generalPage, tr("General"));

        // ---- Audio Tab ----
        auto *audioPage = new QWidget(this);
        auto *audioForm = new QFormLayout(audioPage);

        backendCombo = new QComboBox(audioPage);
        backendCombo->addItems({tr("None"), tr("PipeWire"), tr("PulseAudio")});
        audioForm->addRow(tr("Audio Backend:"), backendCombo);

        allowMultipleCheck = new QCheckBox(tr("Allow multiple output applications"), audioPage);
        autoRefreshCheck = new QCheckBox(tr("Auto-refresh audio applications"), audioPage);
        rememberAppsCheck = new QCheckBox(tr("Remember output application choices"), audioPage);
        useDefaultCheck = new QCheckBox(tr("Use Soundux as default microphone device"), audioPage);
        mutePlaybackCheck = new QCheckBox(tr("Mute microphone during playback"), audioPage);
        allowOverlapCheck = new QCheckBox(tr("Allow overlapping sounds"), audioPage);
        normalizeCheck = new QCheckBox(tr("Normalize sound volumes (equalize loudness)"), audioPage);

        targetDbSpin = new QDoubleSpinBox(audioPage);
        targetDbSpin->setRange(-40.0, -6.0);
        targetDbSpin->setSingleStep(1.0);
        targetDbSpin->setDecimals(1);
        targetDbSpin->setSuffix(QStringLiteral(" dB"));

        calibrateMicBtn = new QPushButton(tr("Calibrate Target from Mic (3s)..."), audioPage);
        analyzeAllBtn = new QPushButton(tr("Analyze All Sounds Now"), audioPage);
        auto *normToolsRow = new QHBoxLayout();
        normToolsRow->setContentsMargins(0, 0, 0, 0);
        normToolsRow->addWidget(calibrateMicBtn);
        normToolsRow->addWidget(analyzeAllBtn);
        normToolsRow->addStretch(1);

        audioForm->addRow(allowMultipleCheck);
        audioForm->addRow(autoRefreshCheck);
        audioForm->addRow(rememberAppsCheck);
        audioForm->addRow(useDefaultCheck);
        audioForm->addRow(mutePlaybackCheck);
        audioForm->addRow(allowOverlapCheck);
        audioForm->addRow(normalizeCheck);
        audioForm->addRow(tr("Target Loudness:"), targetDbSpin);
        audioForm->addRow(QString(), normToolsRow);

        tabs->addTab(audioPage, tr("Audio"));

        // ---- Hotkeys Tab ----
        auto *hotkeyPage = new QWidget(this);
        auto *hotkeyForm = new QFormLayout(hotkeyPage);

        stopHotkeyBtn = new QPushButton(hotkeyPage);
        hotkeyForm->addRow(tr("Stop All Hotkey:"), stopHotkeyBtn);

        randomHotkeyBtn = new QPushButton(hotkeyPage);
        hotkeyForm->addRow(tr("Play Random Sound Hotkey:"), randomHotkeyBtn);

        tabHotkeysCheck = new QCheckBox(tr("Trigger hotkeys for current tab only"), hotkeyPage);
        hotkeyForm->addRow(tabHotkeysCheck);

        pttKeysBtn = new QPushButton(hotkeyPage);
        const bool isWayland = Helpers::isWaylandSession();
        pttKeysBtn->setEnabled(!isWayland);
        hotkeyForm->addRow(tr("Push-to-Talk Keys:"), pttKeysBtn);

        auto *overviewBtn = new QPushButton(tr("Open Hotkey Overview..."), hotkeyPage);
        hotkeyForm->addRow(QString(), overviewBtn);

        if (isWayland)
        {
            auto *waylandNote = new QLabel(
                tr("Wayland note: Synthetic Push-to-Talk key presses cannot be simulated on Wayland "
                   "(XTest is unavailable). Use Voice Activity in your voice app or a compositor shortcut instead."),
                hotkeyPage);
            waylandNote->setWordWrap(true);
            waylandNote->setFrameShape(QFrame::StyledPanel);
            waylandNote->setMargin(8);
            hotkeyForm->addRow(waylandNote);
        }

        tabs->addTab(hotkeyPage, tr("Hotkeys"));

        // ---- System Info Tab ----
        auto *infoPage = new QWidget(this);
        auto *infoLayout = new QVBoxLayout(infoPage);
        auto *versionLabel = new QLabel(tr("Soundux %1").arg(QStringLiteral(SOUNDUX_VERSION)), infoPage);
        QFont vf = versionLabel->font();
        vf.setBold(true);
        versionLabel->setFont(vf);
        infoLayout->addWidget(versionLabel);

        auto *sysText = new QPlainTextEdit(QString::fromStdString(SystemInfo::getSummary()), infoPage);
        sysText->setReadOnly(true);
        infoLayout->addWidget(sysText);

        auto *infoBtns = new QHBoxLayout();
        auto *copyBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-copy")), tr("Copy System Info"), infoPage);
        auto *releasesBtn = new QPushButton(tr("Open Releases Page"), infoPage);
        infoBtns->addWidget(copyBtn);
        infoBtns->addWidget(releasesBtn);
        infoBtns->addStretch();
        infoLayout->addLayout(infoBtns);

        connect(copyBtn, &QPushButton::clicked, this, [this, sysText] {
            if (auto *cb = QApplication::clipboard())
            {
                cb->setText(sysText->toPlainText());
                this->owner->showStatusMessage(tr("System info copied to clipboard"), false);
            }
        });
        connect(releasesBtn, &QPushButton::clicked, this, [] {
            QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/7pxvr/Soundux-mod/releases")));
        });

        tabs->addTab(infoPage, tr("About & System Info"));

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
        rootLayout->addWidget(buttons);

        syncFromGlobal();

        // Connections
        connect(themeCombo, qOverload<int>(&QComboBox::activated), this, [this](int idx) {
            applySetting([idx](Settings &s) { s.theme = static_cast<Enums::Theme>(idx); });
        });
        connect(viewModeCombo, qOverload<int>(&QComboBox::activated), this, [this](int idx) {
            applySetting([idx](Settings &s) { s.viewMode = static_cast<Enums::ViewMode>(idx); });
        });
        connect(backendCombo, qOverload<int>(&QComboBox::activated), this, [this](int idx) {
            applySetting([idx](Settings &s) { s.audioBackend = static_cast<Enums::BackendType>(idx); });
        });
        connect(allowMultipleCheck, &QCheckBox::toggled, this, [this](bool v) {
            applySetting([v](Settings &s) { s.allowMultipleOutputs = v; });
        });
        connect(autoRefreshCheck, &QCheckBox::toggled, this, [this](bool v) {
            applySetting([v](Settings &s) { s.autoRefreshAudioDevices = v; });
        });
        connect(rememberAppsCheck, &QCheckBox::toggled, this, [this](bool v) {
            applySetting([v](Settings &s) { s.rememberApplications = v; });
        });
        connect(useDefaultCheck, &QCheckBox::toggled, this, [this](bool v) {
            applySetting([v](Settings &s) { s.useAsDefaultDevice = v; });
        });
        connect(mutePlaybackCheck, &QCheckBox::toggled, this, [this](bool v) {
            applySetting([v](Settings &s) { s.muteDuringPlayback = v; });
        });
        connect(allowOverlapCheck, &QCheckBox::toggled, this, [this](bool v) {
            applySetting([v](Settings &s) { s.allowOverlapping = v; });
        });
        connect(normalizeCheck, &QCheckBox::toggled, this, [this](bool v) {
            applySetting([v](Settings &s) { s.normalizeVolume = v; });
        });
        connect(targetDbSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double v) {
            applySetting([v](Settings &s) { s.normalizeTargetDb = static_cast<float>(v); });
        });
        connect(calibrateMicBtn, &QPushButton::clicked, this, [this] {
            calibrateMicBtn->setEnabled(false);
            calibrateMicBtn->setText(tr("Listening (3s)... Speak normally"));
            QPointer<SettingsDialog> guard(this);
            auto alive = this->owner ? this->owner->lifetimeToken() : nullptr;
            std::thread([guard, alive, ownerPtr = this->owner] {
                auto measured = Audio::measureMicLoudnessDb(3000);
                if (alive && alive->load() && ownerPtr)
                {
                    ownerPtr->invokeOnMainThread([guard, alive, measured, ownerPtr] {
                        if (!alive->load())
                        {
                            return;
                        }
                        if (guard)
                        {
                            guard->calibrateMicBtn->setEnabled(true);
                            guard->calibrateMicBtn->setText(tr("Calibrate Target from Mic (3s)..."));
                        }
                        if (measured)
                        {
                            auto next = Globals::gSettings;
                            next.normalizeVolume = true;
                            next.normalizeTargetDb = *measured;
                            ownerPtr->applySettingsFromUi(next);
                            if (guard)
                            {
                                guard->syncFromGlobal();
                            }
                            ownerPtr->showStatusMessage(
                                QObject::tr("Calibrated target loudness to %1 dB").arg(*measured, 0, 'f', 1), false);
                        }
                        else
                        {
                            ownerPtr->showStatusMessage(
                                QObject::tr("No microphone speech detected during calibration"), true);
                        }
                    });
                }
            }).detach();
        });
        connect(analyzeAllBtn, &QPushButton::clicked, this, [this] {
            std::vector<std::pair<std::uint32_t, std::string>> targets;
            for (const auto &tab : Globals::gData.getTabs())
            {
                for (const auto &s : tab.sounds)
                {
                    if (!s.loudnessDb)
                    {
                        targets.emplace_back(s.id, s.path);
                    }
                }
            }
            if (targets.empty())
            {
                this->owner->showStatusMessage(tr("All sounds already have analyzed loudness"), false);
                return;
            }
            analyzeAllBtn->setEnabled(false);
            analyzeAllBtn->setText(tr("Analyzing..."));
            QPointer<SettingsDialog> guard(this);
            auto alive = this->owner ? this->owner->lifetimeToken() : nullptr;
            std::thread([guard, alive, targets = std::move(targets), ownerPtr = this->owner] {
                std::vector<std::pair<std::uint32_t, float>> results;
                for (const auto &[id, path] : targets)
                {
                    if (auto db = Audio::analyzeLoudnessDb(path))
                    {
                        results.emplace_back(id, *db);
                    }
                }
                if (alive && alive->load() && ownerPtr)
                {
                    ownerPtr->invokeOnMainThread([guard, alive, results = std::move(results), ownerPtr] {
                        if (!alive->load())
                        {
                            return;
                        }
                        for (const auto &[id, db] : results)
                        {
                            if (auto sound = Globals::gData.getSound(id))
                            {
                                sound->get().loudnessDb = db;
                            }
                        }
                        if (guard)
                        {
                            guard->analyzeAllBtn->setEnabled(true);
                            guard->analyzeAllBtn->setText(tr("Analyze All Sounds Now"));
                        }
                        ownerPtr->showStatusMessage(
                            QObject::tr("Analyzed loudness for %1 sound(s)").arg(results.size()), false);
                    });
                }
            }).detach();
        });
        connect(tabHotkeysCheck, &QCheckBox::toggled, this, [this](bool v) {
            applySetting([v](Settings &s) { s.tabHotkeysOnly = v; });
        });
        connect(minimizeTrayCheck, &QCheckBox::toggled, this, [this](bool v) {
            applySetting([v](Settings &s) { s.minimizeToTray = v; });
        });
        connect(deleteTrashCheck, &QCheckBox::toggled, this, [this](bool v) {
            applySetting([v](Settings &s) { s.deleteToTrash = v; });
        });

        connect(stopHotkeyBtn, &QPushButton::clicked, this, [this] {
            if (auto keys = this->owner->promptHotkey(tr("Stop All Sounds"), Globals::gSettings.stopHotkey, this))
            {
                applySetting([&keys](Settings &s) { s.stopHotkey = *keys; });
            }
        });
        connect(randomHotkeyBtn, &QPushButton::clicked, this, [this] {
            if (auto keys =
                    this->owner->promptHotkey(tr("Play Random Sound"), Globals::gSettings.randomHotkey, this))
            {
                applySetting([&keys](Settings &s) { s.randomHotkey = *keys; });
            }
        });
        connect(pttKeysBtn, &QPushButton::clicked, this, [this] {
            if (auto keys = this->owner->promptHotkey(tr("Push-to-Talk"), Globals::gSettings.pushToTalkKeys, this))
            {
                applySetting([&keys](Settings &s) { s.pushToTalkKeys = *keys; });
            }
        });
        connect(overviewBtn, &QPushButton::clicked, this, [this] { this->owner->openHotkeyOverview(); });
    }

    void SettingsDialog::syncFromGlobal()
    {
        const auto &s = Globals::gSettings;
        auto blockAndSet = [](auto *widget, auto setter) {
            const bool old = widget->blockSignals(true);
            setter();
            widget->blockSignals(old);
        };

        blockAndSet(themeCombo, [&] { themeCombo->setCurrentIndex(static_cast<int>(s.theme)); });
        blockAndSet(viewModeCombo, [&] { viewModeCombo->setCurrentIndex(static_cast<int>(s.viewMode)); });
        blockAndSet(backendCombo, [&] { backendCombo->setCurrentIndex(static_cast<int>(s.audioBackend)); });
        blockAndSet(allowMultipleCheck, [&] { allowMultipleCheck->setChecked(s.allowMultipleOutputs); });
        blockAndSet(autoRefreshCheck, [&] { autoRefreshCheck->setChecked(s.autoRefreshAudioDevices); });
        blockAndSet(rememberAppsCheck, [&] { rememberAppsCheck->setChecked(s.rememberApplications); });
        blockAndSet(useDefaultCheck, [&] { useDefaultCheck->setChecked(s.useAsDefaultDevice); });
        blockAndSet(mutePlaybackCheck, [&] { mutePlaybackCheck->setChecked(s.muteDuringPlayback); });
        blockAndSet(allowOverlapCheck, [&] { allowOverlapCheck->setChecked(s.allowOverlapping); });
        blockAndSet(normalizeCheck, [&] { normalizeCheck->setChecked(s.normalizeVolume); });
        blockAndSet(targetDbSpin, [&] {
            targetDbSpin->setValue(static_cast<double>(s.normalizeTargetDb));
            targetDbSpin->setEnabled(s.normalizeVolume);
        });
        blockAndSet(tabHotkeysCheck, [&] { tabHotkeysCheck->setChecked(s.tabHotkeysOnly); });
        blockAndSet(minimizeTrayCheck, [&] { minimizeTrayCheck->setChecked(s.minimizeToTray); });
        blockAndSet(deleteTrashCheck, [&] { deleteTrashCheck->setChecked(s.deleteToTrash); });

        const auto stopSeq = Globals::gHotKeys.getKeySequence(s.stopHotkey);
        stopHotkeyBtn->setText(stopSeq.empty() ? tr("Not set") : QString::fromStdString(stopSeq));

        const auto randomSeq = Globals::gHotKeys.getKeySequence(s.randomHotkey);
        randomHotkeyBtn->setText(randomSeq.empty() ? tr("Not set") : QString::fromStdString(randomSeq));

        const auto pttSeq = Globals::gHotKeys.getKeySequence(s.pushToTalkKeys);
        pttKeysBtn->setText(pttSeq.empty() ? tr("Not set") : QString::fromStdString(pttSeq));
    }

    void SettingsDialog::refreshValues()
    {
        syncFromGlobal();
    }

    void SettingsDialog::applySetting(const std::function<void(Settings &)> &mutator)
    {
        auto next = Globals::gSettings;
        mutator(next);
        owner->applySettingsFromUi(next);
        syncFromGlobal();
    }
} // namespace Soundux::Objects
#endif
