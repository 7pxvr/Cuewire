#if defined(SOUNDUX_UI_QT)
#include "soundpad_dialogs.hpp"
#include "qt_window.hpp"
#include "ui_helpers.hpp"
#include <QButtonGroup>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <core/global/globals.hpp>
#include <filesystem>
#include <helper/audio/audio.hpp>
#include <helper/misc/misc.hpp>
#include <set>

namespace Soundux::Objects
{
    namespace
    {
        using QtUi::makeUniqueOutputPath;
        using QtUi::resolvePactlDescription;
        using QtUi::trimWhitespace;

        QIcon resolveAppIcon(const std::string &iconSpec)
        {
            return QtUi::iconFromSpec(iconSpec);
        }
    } // namespace

    // ======================== RecorderDialog ========================

    RecorderDialog::RecorderDialog(QtWindow *ownerWindow, QWidget *parent) : QDialog(parent), owner(ownerWindow)
    {
        setWindowTitle(tr("Audio Recorder"));
        setMinimumWidth(480);

        ffmpegAvailable = Helpers::run("ffmpeg", {"-version"});

        auto *layout = new QVBoxLayout(this);
        layout->setSpacing(10);
        layout->setSizeConstraint(QLayout::SetMinimumSize);

        // ---- Capture Source ----
        auto *sourceGroup = new QGroupBox(tr("Capture Source"), this);
        auto *sourceLayout = new QVBoxLayout(sourceGroup);
        sourceLayout->setSpacing(8);

        auto *modeRow = new QHBoxLayout();
        modeRow->setSpacing(6);
        sourceModeGroup = new QButtonGroup(this);
        sourceModeGroup->setExclusive(true);

        auto makeSrcBtn = [&](int id, const QString &iconName, const QString &label) {
            auto *btn = new QPushButton(QtUi::uiIcon(iconName), label, sourceGroup);
            btn->setCheckable(true);
            sourceModeGroup->addButton(btn, id);
            modeRow->addWidget(btn, 1);
            return btn;
        };

        desktopSrcBtn = makeSrcBtn(0, QStringLiteral("audio-speakers"), tr("Desktop Audio"));
        micSrcBtn = makeSrcBtn(1, QStringLiteral("audio-input-microphone"), tr("Microphone"));
        appSrcBtn = makeSrcBtn(2, QStringLiteral("applications-multimedia"), tr("Specific App"));
        desktopSrcBtn->setChecked(true);
        sourceLayout->addLayout(modeRow);

        sourceDetailLabel = new QLabel(sourceGroup);
        sourceDetailLabel->setForegroundRole(QPalette::PlaceholderText);
        sourceDetailLabel->setWordWrap(true);
        sourceLayout->addWidget(sourceDetailLabel);

        appPickerContainer = new QWidget(sourceGroup);
        auto *appPickerLayout = new QVBoxLayout(appPickerContainer);
        appPickerLayout->setContentsMargins(0, 0, 0, 0);
        appPickerLayout->setSpacing(4);

        auto *appHeaderRow = new QHBoxLayout();
        appHeaderRow->setContentsMargins(0, 0, 0, 0);
        auto *appHint = new QLabel(tr("Running playback applications:"), appPickerContainer);
        appHint->setForegroundRole(QPalette::PlaceholderText);
        refreshSourcesBtn = new QToolButton(appPickerContainer);
        refreshSourcesBtn->setIcon(QtUi::uiIcon(QStringLiteral("view-refresh")));
        refreshSourcesBtn->setAutoRaise(true);
        refreshSourcesBtn->setToolTip(tr("Refresh audio sources and running apps"));
        appHeaderRow->addWidget(appHint, 1);
        appHeaderRow->addWidget(refreshSourcesBtn);
        appPickerLayout->addLayout(appHeaderRow);

        appList = new QListWidget(appPickerContainer);
        appList->setIconSize(QSize(20, 20));
        appList->setAlternatingRowColors(true);
        appList->setMaximumHeight(112);
        appPickerLayout->addWidget(appList);
        sourceLayout->addWidget(appPickerContainer);

        layout->addWidget(sourceGroup);

        // ---- Output ----
        auto *outputGroup = new QGroupBox(tr("Output"), this);
        outputGroup->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        auto *form = new QFormLayout(outputGroup);
        form->setVerticalSpacing(8);

        targetTabCombo = new QComboBox(outputGroup);
        targetTabCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        form->addRow(tr("Target Tab:"), targetTabCombo);

        formatCombo = new QComboBox(outputGroup);
        formatCombo->addItem(tr("OGG Vorbis (.ogg)"), QStringLiteral(".ogg"));
        formatCombo->addItem(tr("WAV (.wav)"), QStringLiteral(".wav"));
        formatCombo->addItem(tr("MP3 (.mp3)"), QStringLiteral(".mp3"));
        formatCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        form->addRow(tr("Format:"), formatCombo);

        nameEdit = new QLineEdit(outputGroup);
        nameEdit->setText(QStringLiteral("Recording %1")
                              .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss"))));
        form->addRow(tr("File Name:"), nameEdit);

        autoTrimCheck = new QCheckBox(tr("Open in Trim Editor after stopping"), outputGroup);
        form->addRow(QString(), autoTrimCheck);

        layout->addWidget(outputGroup);

        // ---- Timer & Status ----
        auto *timerRow = new QHBoxLayout();
        timerLabel = new QLabel(QStringLiteral("00:00"), this);
        QFont tf = timerLabel->font();
        tf.setBold(true);
        tf.setPointSize(tf.pointSize() + 4);
        timerLabel->setFont(tf);
        statusLabel = new QLabel(this);
        statusLabel->setForegroundRole(QPalette::PlaceholderText);
        timerRow->addWidget(timerLabel);
        timerRow->addSpacing(12);
        timerRow->addWidget(statusLabel, 1);
        layout->addLayout(timerRow);

        // ---- Post-Recording Action Strip ----
        postRecordFrame = new QFrame(this);
        postRecordFrame->setFrameShape(QFrame::StyledPanel);
        postRecordFrame->setVisible(false);
        auto *postRow = new QHBoxLayout(postRecordFrame);
        postRow->setContentsMargins(10, 8, 10, 8);
        postRow->setSpacing(6);

        postRecordLabel = new QLabel(postRecordFrame);
        postRecordLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        playLastBtn = new QPushButton(QtUi::uiIcon(QStringLiteral("media-playback-start")), tr("Play"),
                                      postRecordFrame);
        trimLastBtn = new QPushButton(tr("Trim..."), postRecordFrame);
        deleteLastBtn = new QPushButton(QtUi::uiIcon(QStringLiteral("edit-delete")), tr("Delete && Retake"),
                                        postRecordFrame);
        postRow->addWidget(postRecordLabel, 1);
        postRow->addWidget(playLastBtn);
        postRow->addWidget(trimLastBtn);
        postRow->addWidget(deleteLastBtn);
        layout->addWidget(postRecordFrame);

        // ---- Bottom Controls ----
        auto *btnRow = new QHBoxLayout();
        recordBtn = new QPushButton(QtUi::uiIcon(QStringLiteral("media-record")), tr("Start Recording"), this);
        auto *closeBtn = new QPushButton(tr("Close"), this);

        btnRow->addWidget(recordBtn);
        btnRow->addStretch(1);
        btnRow->addWidget(closeBtn);
        layout->addLayout(btnRow);

        process = new QProcess(this);
        process->setProcessChannelMode(QProcess::MergedChannels);
        connect(process, &QProcess::readyReadStandardOutput, this, [this] {
            if (process)
            {
                (void)process->readAllStandardOutput();
            }
        });

        elapsedTimer = new QTimer(this);
        elapsedTimer->setInterval(1000);
        connect(elapsedTimer, &QTimer::timeout, this, [this] {
            ++elapsedSec;
            const auto mins = elapsedSec / 60;
            const auto secs = elapsedSec % 60;
            const QString timeStr =
                QStringLiteral("%1:%2").arg(mins, 2, 10, QLatin1Char('0')).arg(secs, 2, 10, QLatin1Char('0'));
            timerLabel->setText(recording ? (QStringLiteral("● ") + timeStr) : timeStr);
        });

        previewTimer = new QTimer(this);
        previewTimer->setInterval(250);
        connect(previewTimer, &QTimer::timeout, this, [this] {
            if (!previewPlayingId)
            {
                previewTimer->stop();
                return;
            }
            const auto playing = Globals::gAudio.getPlayingSounds();
            const bool stillPlaying = std::any_of(playing.begin(), playing.end(),
                                                  [id = *previewPlayingId](const PlayingSound &ps) {
                                                      return ps.id == id;
                                                  });
            if (!stillPlaying)
            {
                stopPreview();
            }
        });

        connect(sourceModeGroup, &QButtonGroup::idClicked, this, [this](int) {
            updateSourceModeUi();
            updateControls();
        });
        connect(refreshSourcesBtn, &QToolButton::clicked, this, [this] {
            populateSources();
            updateSourceModeUi();
            updateControls();
        });
        connect(appList, &QListWidget::currentRowChanged, this, [this](int) { updateControls(); });
        connect(targetTabCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
            updateControls();
        });

        connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
                [this](int exitCode, QProcess::ExitStatus status) {
                    recording = false;
                    stopping = false;
                    elapsedTimer->stop();
                    cleanupAppCapture();
                    updateTimerStyle();
                    updateControls();

                    if (!owner || owner->isShuttingDown())
                    {
                        return;
                    }

                    std::error_code sizeEc;
                    const bool fileValid = !lastRecordedPath.empty() &&
                                           std::filesystem::exists(lastRecordedPath, sizeEc) && !sizeEc &&
                                           std::filesystem::file_size(lastRecordedPath, sizeEc) > 0 && !sizeEc;
                    if (status == QProcess::NormalExit && (exitCode == 0 || exitCode == 255) && fileValid)
                    {
                        for (const auto &t : Globals::gData.getTabs())
                        {
                            std::error_code ec;
                            if (t.path == targetTabPath || std::filesystem::equivalent(t.path, targetTabPath, ec))
                            {
                                targetTabId = t.id;
                                owner->refreshTabById(t.id);
                                break;
                            }
                        }
                        const auto savedName =
                            QString::fromStdString(std::filesystem::path(lastRecordedPath).filename().u8string());
                        const QString fullSaved = tr("Saved: %1").arg(savedName);
                        postRecordLabel->setToolTip(fullSaved);
                        postRecordLabel->setText(
                            postRecordLabel->fontMetrics().elidedText(fullSaved, Qt::ElideMiddle, 210));
                        postRecordFrame->setVisible(!lastRecordedPath.empty());
                        adjustSize();
                        statusLabel->setText(tr("Recording saved"));
                        nameEdit->setText(QStringLiteral("Recording %1")
                                              .arg(QDateTime::currentDateTime().toString(
                                                  QStringLiteral("yyyy-MM-dd HH-mm-ss"))));
                        if (autoTrimCheck && autoTrimCheck->isChecked() && !lastRecordedPath.empty() && isVisible())
                        {
                            openLastRecordingInTrim();
                        }
                    }
                    else
                    {
                        if (!lastRecordedPath.empty())
                        {
                            std::error_code rmEc;
                            std::filesystem::remove(lastRecordedPath, rmEc);
                        }
                        lastRecordedPath.clear();
                        postRecordFrame->setVisible(false);
                        adjustSize();
                        statusLabel->setText(tr("Recording failed"));
                    }
                });

        connect(recordBtn, &QPushButton::clicked, this, [this] {
            if (recording)
            {
                stopRecording();
            }
            else
            {
                startRecording();
            }
        });

        connect(playLastBtn, &QPushButton::clicked, this, [this] {
            if (lastRecordedPath.empty())
            {
                return;
            }
            if (previewPlayingId)
            {
                const auto playing = Globals::gAudio.getPlayingSounds();
                const bool stillPlaying = std::any_of(playing.begin(), playing.end(),
                                                      [id = *previewPlayingId](const PlayingSound &ps) {
                                                          return ps.id == id;
                                                      });
                stopPreview();
                if (stillPlaying)
                {
                    return;
                }
            }
            Sound preview;
            preview.path = lastRecordedPath;
            preview.name = std::filesystem::path(lastRecordedPath).stem().u8string();
            if (auto ps = Globals::gAudio.play(preview, std::nullopt, true))
            {
                previewPlayingId = ps->id;
                playLastBtn->setText(tr("Stop"));
                playLastBtn->setIcon(QtUi::uiIcon(QStringLiteral("media-playback-stop")));
                if (previewTimer)
                {
                    previewTimer->start();
                }
            }
        });

        connect(trimLastBtn, &QPushButton::clicked, this, [this] {
            stopPreview();
            openLastRecordingInTrim();
        });

        connect(deleteLastBtn, &QPushButton::clicked, this, [this] {
            if (lastRecordedPath.empty())
            {
                return;
            }
            stopPreview();
            const bool deleted = Helpers::deleteFile(lastRecordedPath, Globals::gSettings.deleteToTrash);
            if (!deleted)
            {
                statusLabel->setText(tr("Failed to delete previous recording"));
                return;
            }
            lastRecordedPath.clear();
            postRecordFrame->setVisible(false);
            adjustSize();
            if (owner)
            {
                owner->refreshTabById(targetTabId);
            }
            statusLabel->setText(tr("Deleted previous recording"));
        });

        connect(closeBtn, &QPushButton::clicked, this, &QDialog::close);
        connect(this, &QDialog::rejected, this, [this] {
            stopPreview();
            if (recording)
            {
                stopRecording();
            }
        });

        populateSources();
        populateTargetTabs();
        updateSourceModeUi();
        updateControls();
    }

    RecorderDialog::~RecorderDialog()
    {
        stopPreview();
        if (process)
        {
            process->disconnect(this);
        }
        stopRecording();
        cleanupAppCapture();
    }

    void RecorderDialog::stopPreview()
    {
        if (previewTimer)
        {
            previewTimer->stop();
        }
        if (previewPlayingId)
        {
            Globals::gAudio.stop(*previewPlayingId);
            previewPlayingId.reset();
        }
        if (playLastBtn)
        {
            playLastBtn->setText(tr("Play"));
            playLastBtn->setIcon(QtUi::uiIcon(QStringLiteral("media-playback-start")));
        }
    }

    void RecorderDialog::cleanupAppCapture()
    {
        if (!activeAppCapture)
        {
            return;
        }
        activeAppCapture = false;
#if defined(__linux__)
        if (Globals::gAudioBackend)
        {
            Globals::gAudioBackend->stopAppCapture();
        }
#endif
    }

    void RecorderDialog::openLastRecordingInTrim()
    {
        if (lastRecordedPath.empty() || !owner)
        {
            return;
        }
        for (const auto &t : Globals::gData.getTabs())
        {
            std::error_code ec;
            if (t.path == targetTabPath || std::filesystem::equivalent(t.path, targetTabPath, ec))
            {
                for (const auto &s : t.sounds)
                {
                    if (s.path == lastRecordedPath)
                    {
                        owner->openTrimDialog(s);
                        return;
                    }
                }
                break;
            }
        }
    }

    void RecorderDialog::populateTargetTabs()
    {
        const QVariant prevTab = targetTabCombo->currentData();
        const bool oldBlocked = targetTabCombo->blockSignals(true);
        targetTabCombo->clear();

        const auto tabs = Globals::gData.getTabs();
        for (const auto &t : tabs)
        {
            targetTabCombo->addItem(QString::fromStdString(t.name), static_cast<unsigned int>(t.id));
        }

        int idx = targetTabCombo->findData(static_cast<unsigned int>(Globals::gSettings.selectedTab));
        if (idx < 0 && prevTab.isValid())
        {
            idx = targetTabCombo->findData(prevTab);
        }
        if (idx < 0 && targetTabCombo->count() > 0)
        {
            idx = 0;
        }
        if (idx >= 0)
        {
            targetTabCombo->setCurrentIndex(idx);
        }
        targetTabCombo->blockSignals(oldBlocked);
    }

    void RecorderDialog::populateSources()
    {
        auto [defaultSink, sinkOk] = Helpers::getResultCompact("pactl", {"get-default-sink"}, 5000);
        defaultSink = trimWhitespace(defaultSink);
        if (sinkOk && !defaultSink.empty() && defaultSink != "@DEFAULT_SINK@")
        {
            defaultSinkMonitorSpec = QStringLiteral("pulse:") + QString::fromStdString(defaultSink + ".monitor");
            defaultSinkDesc = resolvePactlDescription("sinks", defaultSink);
        }
        else
        {
            defaultSinkMonitorSpec = QStringLiteral("pulse:@DEFAULT_MONITOR@");
            defaultSinkDesc = tr("System default output");
        }

        auto [defaultSrc, srcOk] = Helpers::getResultCompact("pactl", {"get-default-source"}, 5000);
        defaultSrc = trimWhitespace(defaultSrc);
        if (srcOk && !defaultSrc.empty() && defaultSrc != "@DEFAULT_SOURCE@")
        {
            defaultSourceSpec = QStringLiteral("pulse:") + QString::fromStdString(defaultSrc);
            defaultSourceDesc = resolvePactlDescription("sources", defaultSrc);
        }
        else
        {
            defaultSourceSpec = QStringLiteral("pulse:@DEFAULT_SOURCE@");
            defaultSourceDesc = tr("System default input");
        }

        const bool supportsApp =
#if defined(__linux__)
            owner && Globals::gAudioBackend && Globals::gAudioBackend->supportsAppCapture();
#else
            false;
#endif
        appSrcBtn->setEnabled(supportsApp);
        if (!supportsApp && appSrcBtn->isChecked())
        {
            desktopSrcBtn->setChecked(true);
        }

        QString prevApp;
        if (auto *cur = appList->currentItem())
        {
            prevApp = cur->data(Qt::UserRole).toString();
        }
        appList->clear();

#if defined(__linux__)
        if (supportsApp)
        {
            const auto apps = owner->fetchPlaybackApps();
            std::set<std::string> seenApps;
            for (const auto &app : apps)
            {
                if (!app || app->application.empty())
                {
                    continue;
                }
                const QString appIdLower = QString::fromStdString(app->application).toLower();
                const QString appNameLower = QString::fromStdString(app->name).toLower();
                if (appIdLower.contains(QLatin1String("soundux")) || appIdLower.contains(QLatin1String("cuewire")) ||
                    appNameLower.contains(QLatin1String("soundux")) || appNameLower.contains(QLatin1String("cuewire")) ||
                    !seenApps.insert(app->application).second)
                {
                    continue;
                }
                QIcon icon = resolveAppIcon(app->appIcon);
                if (icon.isNull())
                {
                    icon = QtUi::uiIcon(QStringLiteral("audio-x-generic"));
                }
                auto *item = new QListWidgetItem(icon, QString::fromStdString(app->name), appList);
                item->setData(Qt::UserRole, QString::fromStdString(app->application));
                if (item->data(Qt::UserRole).toString() == prevApp)
                {
                    appList->setCurrentItem(item);
                }
            }
            if (!appList->currentItem() && appList->count() > 0)
            {
                appList->setCurrentRow(0);
            }
        }
#endif
    }

    void RecorderDialog::updateSourceModeUi()
    {
        const int mode = sourceModeGroup ? sourceModeGroup->checkedId() : 0;
        const bool isAppMode = (mode == 2);
        appPickerContainer->setVisible(isAppMode);
        sourceDetailLabel->setVisible(!isAppMode);
        if (mode == 0)
        {
            sourceDetailLabel->setText(tr("Monitors default output (%1)").arg(defaultSinkDesc));
        }
        else if (mode == 1)
        {
            sourceDetailLabel->setText(tr("Captures default microphone (%1)").arg(defaultSourceDesc));
        }
        if (isVisible())
        {
            adjustSize();
        }
    }

    void RecorderDialog::refresh()
    {
        if (!recording && !stopping)
        {
            populateSources();
            populateTargetTabs();
            updateSourceModeUi();
            if (nameEdit)
            {
                const QString curName = nameEdit->text().trimmed();
                if (curName.isEmpty() || curName.startsWith(QStringLiteral("Recording ")))
                {
                    nameEdit->setText(QStringLiteral("Recording %1")
                                          .arg(QDateTime::currentDateTime().toString(
                                              QStringLiteral("yyyy-MM-dd HH-mm-ss"))));
                }
            }
            if (!lastRecordedPath.empty())
            {
                std::error_code ec;
                if (!std::filesystem::exists(lastRecordedPath, ec) || ec)
                {
                    stopPreview();
                    lastRecordedPath.clear();
                    postRecordFrame->setVisible(false);
                    adjustSize();
                }
            }
        }
        updateControls();
    }

    void RecorderDialog::updateTimerStyle()
    {
        if (!timerLabel)
        {
            return;
        }
        if (recording)
        {
            timerLabel->setStyleSheet(QStringLiteral("color: #da4453;"));
        }
        else
        {
            timerLabel->setStyleSheet(QString());
            const auto mins = elapsedSec / 60;
            const auto secs = elapsedSec % 60;
            timerLabel->setText(
                QStringLiteral("%1:%2").arg(mins, 2, 10, QLatin1Char('0')).arg(secs, 2, 10, QLatin1Char('0')));
        }
    }

    void RecorderDialog::updateControls()
    {
        const bool ffmpegOk = ffmpegAvailable;
        const bool busy = recording || stopping;
        const bool hasTab = targetTabCombo && targetTabCombo->count() > 0 && targetTabCombo->currentData().isValid();
        const int mode = sourceModeGroup ? sourceModeGroup->checkedId() : 0;
        const bool sourceReady = (mode != 2) || (appList && appList->currentItem() != nullptr);

        desktopSrcBtn->setEnabled(!busy && ffmpegOk);
        micSrcBtn->setEnabled(!busy && ffmpegOk);
        const bool supportsApp =
#if defined(__linux__)
            owner && Globals::gAudioBackend && Globals::gAudioBackend->supportsAppCapture();
#else
            false;
#endif
        appSrcBtn->setEnabled(!busy && ffmpegOk && supportsApp);
        if (appList)
        {
            appList->setEnabled(!busy && ffmpegOk);
        }
        if (refreshSourcesBtn)
        {
            refreshSourcesBtn->setEnabled(!busy && ffmpegOk);
        }
        targetTabCombo->setEnabled(!busy && ffmpegOk && hasTab);
        formatCombo->setEnabled(!busy && ffmpegOk);
        nameEdit->setEnabled(!busy && ffmpegOk);
        autoTrimCheck->setEnabled(!busy && ffmpegOk);
        recordBtn->setEnabled(ffmpegOk && !stopping && (recording || (hasTab && sourceReady)));
        recordBtn->setText(stopping ? tr("Stopping...") : (recording ? tr("Stop Recording") : tr("Start Recording")));
        recordBtn->setIcon(QtUi::uiIcon(
            (recording || stopping) ? QStringLiteral("media-playback-stop") : QStringLiteral("media-record")));

        if (!ffmpegOk)
        {
            statusLabel->setText(tr("ffmpeg is required for recording"));
        }
        else if (!hasTab)
        {
            statusLabel->setText(tr("Add a folder tab first"));
        }
        else if (mode == 2 && !sourceReady && !recording)
        {
            statusLabel->setText(tr("No playback app currently playing audio"));
        }
        else if (!recording && statusLabel->text() == tr("No playback app currently playing audio"))
        {
            statusLabel->clear();
        }
    }

    void RecorderDialog::startRecording()
    {
        if (recording || stopping)
        {
            return;
        }
        stopPreview();
        if (!targetTabCombo || !targetTabCombo->currentData().isValid())
        {
            statusLabel->setText(tr("Select a folder tab first"));
            return;
        }
        const auto selectedId = targetTabCombo->currentData().toUInt();
        auto tab = Globals::gData.getTab(selectedId);
        if (!tab)
        {
            statusLabel->setText(tr("Selected folder tab no longer exists"));
            populateTargetTabs();
            return;
        }

        const int mode = sourceModeGroup ? sourceModeGroup->checkedId() : 0;
        QString pulseInput;
        if (mode == 2)
        {
#if defined(__linux__)
            auto *cur = appList ? appList->currentItem() : nullptr;
            if (!cur)
            {
                statusLabel->setText(tr("Select a running playback app"));
                return;
            }
            const std::string appId = cur->data(Qt::UserRole).toString().toStdString();
            auto app = Globals::gAudioBackend ? Globals::gAudioBackend->getPlaybackApp(appId) : nullptr;
            if (!app)
            {
                statusLabel->setText(tr("Selected app is no longer playing audio"));
                populateSources();
                updateControls();
                return;
            }
            auto monitor = Globals::gAudioBackend->startAppCapture(app);
            if (!monitor)
            {
                statusLabel->setText(tr("Failed to capture application audio"));
                return;
            }
            activeAppCapture = true;
            pulseInput = QString::fromStdString(*monitor);
#else
            statusLabel->setText(tr("Per-app recording is only supported on Linux"));
            return;
#endif
        }
        else
        {
            const QString spec = (mode == 1) ? defaultSourceSpec : defaultSinkMonitorSpec;
            pulseInput = spec.startsWith(QStringLiteral("pulse:")) ? spec.mid(6) : spec;
        }

        std::string baseName = trimWhitespace(nameEdit->text().toStdString());
        if (baseName.empty() || baseName == "." || baseName == "..")
        {
            baseName = "Recording";
        }
        std::replace(baseName.begin(), baseName.end(), '/', '_');
        std::replace(baseName.begin(), baseName.end(), '\\', '_');

        const std::string ext = formatCombo->currentData().toString().toStdString();
        const auto outPath = makeUniqueOutputPath(tab->path, baseName, ext);

        QStringList args = {QStringLiteral("-y"),
                            QStringLiteral("-f"),
                            QStringLiteral("pulse"),
                            QStringLiteral("-name"),
                            QStringLiteral("cuewire-recorder"),
                            QStringLiteral("-stream_name"),
                            QStringLiteral("cuewire-recorder"),
                            QStringLiteral("-i"),
                            pulseInput,
                            QStringLiteral("-ac"),
                            QStringLiteral("2"),
                            QStringLiteral("-ar"),
                            QStringLiteral("48000")};
        if (ext == ".ogg")
        {
            args << QStringLiteral("-c:a") << QStringLiteral("libvorbis") << QStringLiteral("-q:a")
                 << QStringLiteral("5");
        }
        else if (ext == ".mp3")
        {
            args << QStringLiteral("-c:a") << QStringLiteral("libmp3lame") << QStringLiteral("-q:a")
                 << QStringLiteral("2");
        }
        args << QString::fromStdString(outPath.u8string());

        targetTabId = tab->id;
        targetTabPath = tab->path;
        lastRecordedPath = outPath.u8string();
        postRecordFrame->setVisible(false);

        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(
            QStringLiteral("PULSE_PROP"),
            QStringLiteral("application.name=cuewire-recorder application.id=cuewire-recorder media.name=cuewire-recorder"));
        process->setProcessEnvironment(env);
        process->start(QStringLiteral("ffmpeg"), args);
        if (!process->waitForStarted(5000))
        {
            cleanupAppCapture();
            lastRecordedPath.clear();
            statusLabel->setText(tr("Failed to start ffmpeg"));
            return;
        }

        recording = true;
        elapsedSec = 0;
        timerLabel->setText(QStringLiteral("● 00:00"));
        updateTimerStyle();
        elapsedTimer->start();
        statusLabel->setText(tr("Recording..."));
        updateControls();
    }

    void RecorderDialog::stopRecording()
    {
        if (!process || process->state() == QProcess::NotRunning)
        {
            cleanupAppCapture();
            updateTimerStyle();
            return;
        }

        recording = false;
        stopping = true;
        elapsedTimer->stop();
        statusLabel->setText(tr("Stopping..."));
        process->write("q\n");
        process->closeWriteChannel();

        if (isVisible())
        {
            // Non-blocking escalation so a silent PipeWire source never freezes the UI thread.
            QPointer<RecorderDialog> guard(this);
            QTimer::singleShot(800, this, [guard] {
                if (guard && guard->process && guard->process->state() != QProcess::NotRunning)
                {
                    guard->process->terminate();
                    QTimer::singleShot(1500, guard.data(), [guard] {
                        if (guard && guard->process && guard->process->state() != QProcess::NotRunning)
                        {
                            guard->process->kill();
                        }
                    });
                }
            });
            updateControls();
            updateTimerStyle();
            return;
        }

        if (!process->waitForFinished(1500))
        {
            process->terminate();
            if (!process->waitForFinished(1000))
            {
                process->kill();
                process->waitForFinished(1000);
            }
        }
        stopping = false;
        cleanupAppCapture();
        updateTimerStyle();
    }

    void RecorderDialog::closeEvent(QCloseEvent *event)
    {
        stopPreview();
        if (recording || stopping)
        {
            hide();
            stopRecording();
        }
        QDialog::closeEvent(event);
    }
} // namespace Soundux::Objects
#endif
