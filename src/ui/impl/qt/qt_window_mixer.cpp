#if defined(SOUNDUX_UI_QT)
#include "qt_window.hpp"
#include "dialogs.hpp"
#include "soundpad_dialogs.hpp"
#include "qt_window_internal.hpp"
#include "ui_helpers.hpp"
#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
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
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QResizeEvent>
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
#include <cmath>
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
        using namespace QtWinInternal;
        using QtUi::isDarkUiTheme;
        using QtUi::loadBreezeIcon;
        using QtUi::themeOrStandardIcon;
    } // namespace

    void QtWindow::setupAudioRefresh()
    {
        stopAudioRefresh();
        if (!app)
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
                if (Globals::gAudioBackend && !Globals::gAudioBackend->isConnected())
                {
                    if (pipewireNotifier)
                    {
                        pipewireNotifier->setEnabled(false);
                    }
                    schedulePipeWireReconnect();
                    return;
                }
                if (Globals::gAudioBackend && Globals::gAudioBackend->processEvents())
                {
                    if (Globals::gSettings.autoRefreshAudioDevices && audioDebounceTimer)
                    {
                        audioDebounceTimer->start();
                    }
                }
                if (Globals::gAudioBackend && !Globals::gAudioBackend->isConnected())
                {
                    if (pipewireNotifier)
                    {
                        pipewireNotifier->setEnabled(false);
                    }
                    schedulePipeWireReconnect();
                }
            });
            Fancy::fancy.logTime().message() << "Event-driven PipeWire device monitoring enabled" << std::endl;
        }
        else if (Globals::gSettings.autoRefreshAudioDevices)
        {
            audioFallbackTimer = new QTimer(app.get());
            audioFallbackTimer->setInterval(2000);
            QObject::connect(audioFallbackTimer, &QTimer::timeout, app.get(), [this] { refreshAudioApps(false); });
            audioFallbackTimer->start();
        }
    }

    void QtWindow::schedulePipeWireReconnect()
    {
        if (shuttingDown || !app || Globals::gSettings.audioBackend != Enums::BackendType::PipeWire)
        {
            return;
        }
        if (pipewireReconnectTimer && pipewireReconnectTimer->isActive())
        {
            return;
        }

        showStatusMessage(QObject::tr("PipeWire disconnected — reconnecting..."), true);

        if (!pipewireReconnectTimer)
        {
            pipewireReconnectTimer = new QTimer(app.get());
            pipewireReconnectTimer->setInterval(2000);
            QObject::connect(pipewireReconnectTimer, &QTimer::timeout, app.get(), [this] {
                if (shuttingDown || Globals::gSettings.audioBackend != Enums::BackendType::PipeWire)
                {
                    pipewireReconnectTimer->stop();
                    return;
                }
                if (auto nextBackend = AudioBackend::createInstance(Enums::BackendType::PipeWire, false))
                {
                    pipewireReconnectTimer->stop();
                    if (Globals::gAudioBackend)
                    {
                        Globals::gAudioBackend->destroy();
                    }
                    Globals::gAudioBackend = std::move(nextBackend);
                    if (Globals::gSettings.useAsDefaultDevice)
                    {
                        Globals::gAudioBackend->useAsDefault();
                    }
                    Globals::gAudio.setup();
                    syncControlsFromSettings();
                    setupAudioRefresh();
                    refreshAudioApps(true);
                    showStatusMessage(QObject::tr("Reconnected to PipeWire"), false);
                }
                else
                {
                    Globals::gSettings.audioBackend = Enums::BackendType::PipeWire;
                }
            });
        }
        pipewireReconnectTimer->start();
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
        if (pipewireReconnectTimer)
        {
            pipewireReconnectTimer->stop();
            pipewireReconnectTimer->deleteLater();
            pipewireReconnectTimer = nullptr;
        }
    }

    void QtWindow::refreshAudioApps(bool force)
    {
        if (shuttingDown || !outputTargetBtn || !outputTargetMenu)
        {
            return;
        }

        if (Globals::gAudioBackend)
        {
            Globals::gAudioBackend->syncActiveRoutes();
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
        signature << "d:" << Globals::gSettings.useAsDefaultDevice << ";m:" << Globals::gSettings.allowMultipleOutputs
                  << ';';

        if (Globals::gAudioBackend)
        {
            const auto playing = Globals::gAudio.getPlayingSounds();
            const bool hasActiveRemote =
                std::any_of(playing.begin(), playing.end(), [](const PlayingSound &s) { return s.isRemote; }) ||
                !Globals::gAudioBackend->currentlyPassedThrough().empty();
            if (hasActiveRemote)
            {
                if (Globals::gSettings.useAsDefaultDevice)
                {
                    for (const auto &output : outputs)
                    {
                        const QString appLower = QString::fromStdString(output->application).toLower();
                        if (output->isActive && !appLower.contains(QLatin1String("soundux")) &&
                            !appLower.contains(QLatin1String("cuewire")))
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
        }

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

        auto escapeMnemonic = [](QString s) {
            return s.replace(QLatin1Char('&'), QStringLiteral("&&"));
        };
        const QIcon micIcon =
            themeOrStandardIcon(QStringLiteral("audio-input-microphone"), QStyle::SP_MediaVolume, outputTargetBtn);

        outputsHeaderLabel->setText(QObject::tr("Output:"));

        if (Globals::gSettings.useAsDefaultDevice)
        {
            outputTargetBtn->setIcon(micIcon);
            outputTargetBtn->setText(escapeMnemonic(QObject::tr("Default Mic (All Apps)")));
            outputTargetBtn->setToolTip(
                QObject::tr("Routing audio through Cuewire as default microphone (all voice apps)"));
        }
        else if (Globals::gSettings.outputs.empty())
        {
            outputTargetBtn->setIcon(micIcon);
            const QString label =
                outputs.empty() ? QObject::tr("No Apps Detected") : QObject::tr("No Output App");
            outputTargetBtn->setText(escapeMnemonic(label));
            outputTargetBtn->setToolTip(
                outputs.empty() ? QObject::tr("No recording applications detected")
                                : QObject::tr("Click to select a recording application or Default Mic"));
        }
        else if (Globals::gSettings.outputs.size() == 1)
        {
            const auto &selId = Globals::gSettings.outputs.front();
            auto found = std::find_if(outputs.begin(), outputs.end(),
                                      [&](const auto &o) { return o->application == selId; });
            QString fullName = QString::fromStdString(selId);
            QIcon appIcon = micIcon;
            if (found != outputs.end())
            {
                appIcon = iconFromSpec((*found)->appIcon);
                if (appIcon.isNull())
                {
                    appIcon = micIcon;
                }
                fullName = QString::fromStdString((*found)->name);
                if (!(*found)->isActive)
                {
                    fullName += QObject::tr(" (offline)");
                }
            }
            outputTargetBtn->setIcon(appIcon);
            const QString elided = outputTargetBtn->fontMetrics().elidedText(fullName, Qt::ElideRight, 130);
            outputTargetBtn->setText(escapeMnemonic(elided));
            outputTargetBtn->setToolTip(fullName);
        }
        else
        {
            outputTargetBtn->setIcon(micIcon);
            outputTargetBtn->setText(
                QObject::tr("%1 Apps Selected").arg(Globals::gSettings.outputs.size()));
            QStringList names;
            for (const auto &selId : Globals::gSettings.outputs)
            {
                auto found = std::find_if(outputs.begin(), outputs.end(),
                                          [&](const auto &o) { return o->application == selId; });
                names.append(found != outputs.end() ? QString::fromStdString((*found)->name)
                                                    : QString::fromStdString(selId));
            }
            outputTargetBtn->setToolTip(names.join(QStringLiteral("\n")));
        }

        if (!outputTargetMenu->isVisible())
        {
            outputTargetMenu->clear();
            outputTargetMenu->setToolTipsVisible(true);

            auto *defaultMicAct =
                outputTargetMenu->addAction(micIcon, escapeMnemonic(QObject::tr("Default Mic (All Voice Apps)")));
            defaultMicAct->setData(QStringLiteral("__default_mic__"));
            defaultMicAct->setCheckable(true);
            defaultMicAct->setChecked(Globals::gSettings.useAsDefaultDevice);
            defaultMicAct->setToolTip(
                QObject::tr("Expose Cuewire as default microphone to all voice applications"));
            QObject::connect(defaultMicAct, &QAction::triggered, mainWindow.get(), [this](bool checked) {
                auto next = Globals::gSettings;
                next.useAsDefaultDevice = checked;
                applySettingsFromUi(next);
            });

            outputTargetMenu->addSeparator();

            if (outputs.empty())
            {
                auto *emptyAct = outputTargetMenu->addAction(QObject::tr("No recording applications detected"));
                emptyAct->setEnabled(false);
            }
            else
            {
                for (const auto &output : outputs)
                {
                    const auto appId = output->application;
                    const bool selected = std::find(Globals::gSettings.outputs.begin(),
                                                    Globals::gSettings.outputs.end(),
                                                    appId) != Globals::gSettings.outputs.end();

                    QString label = QString::fromStdString(output->name);
                    if (!output->isActive)
                    {
                        label += QObject::tr(" (offline)");
                    }

                    auto *appAct = outputTargetMenu->addAction(iconFromSpec(output->appIcon), escapeMnemonic(label));
                    appAct->setData(QString::fromStdString(appId));
                    appAct->setCheckable(true);
                    appAct->setChecked(!Globals::gSettings.useAsDefaultDevice && selected);
                    if (!output->isActive)
                    {
                        QFont f = appAct->font();
                        f.setItalic(true);
                        appAct->setFont(f);
                        appAct->setToolTip(QObject::tr("Remembered application (currently offline)"));
                    }

                    QObject::connect(appAct, &QAction::triggered, mainWindow.get(), [this, appId](bool checked) {
                        auto next = Globals::gSettings;
                        if (next.useAsDefaultDevice)
                        {
                            next.useAsDefaultDevice = false;
                            next.outputs = {appId};
                            userDeselectedAllOutputs = false;
                            applySettingsFromUi(next);
                            return;
                        }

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
                }
            }

            outputTargetMenu->addSeparator();
            auto *refreshAct = outputTargetMenu->addAction(
                themeOrStandardIcon(QStringLiteral("view-refresh"), QStyle::SP_BrowserReload, outputTargetMenu),
                QObject::tr("Refresh Applications"));
            QObject::connect(refreshAct, &QAction::triggered, mainWindow.get(), [this] {
                QTimer::singleShot(0, outputTargetMenu, [this] { refreshAudioApps(true); });
            });
        }
        else
        {
            for (QAction *act : outputTargetMenu->actions())
            {
                if (!act || !act->isCheckable())
                {
                    continue;
                }
                const QString id = act->data().toString();
                if (id == QStringLiteral("__default_mic__"))
                {
                    act->setChecked(Globals::gSettings.useAsDefaultDevice);
                }
                else
                {
                    const std::string appId = id.toStdString();
                    const bool selected = std::find(Globals::gSettings.outputs.begin(),
                                                    Globals::gSettings.outputs.end(),
                                                    appId) != Globals::gSettings.outputs.end();
                    act->setChecked(!Globals::gSettings.useAsDefaultDevice && selected);
                }
            }
        }

        if (passthroughDialog && passthroughDialog->isVisible())
        {
            passthroughDialog->refreshList();
        }
        syncPassthroughRows();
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
        row.nameLabel = new QLabel(row.container->fontMetrics().elidedText(rowTitle, Qt::ElideRight, 232), row.container);
        row.nameLabel->setMinimumWidth(140);
        row.nameLabel->setMaximumWidth(240);
        row.nameLabel->setCursor(Qt::PointingHandCursor);
        row.nameLabel->setToolTip(rowTitle + QLatin1Char('\n') + QObject::tr("Click to locate in soundboard"));

        class ClickLocateFilter : public QObject
        {
            std::function<void()> fn;

          public:
            ClickLocateFilter(std::function<void()> f, QObject *parent) : QObject(parent), fn(std::move(f)) {}

          protected:
            bool eventFilter(QObject *, QEvent *event) override
            {
                if (event->type() == QEvent::MouseButtonRelease)
                {
                    auto *me = static_cast<QMouseEvent *>(event);
                    if (me->button() == Qt::LeftButton && fn)
                    {
                        fn();
                        return true;
                    }
                }
                return false;
            }
        };
        row.nameLabel->installEventFilter(
            new ClickLocateFilter([this, sid = sound.sound.id] { locateSoundInUi(sid); }, row.nameLabel));

        row.seekSlider = new VolumeSlider(Qt::Horizontal, row.container);
        row.seekSlider->setRange(0, static_cast<int>(std::max<std::uint64_t>(1, sound.lengthInMs)));
        row.seekSlider->setValue(static_cast<int>(sound.readInMs.load()));
        row.seekSlider->setCursor(Qt::PointingHandCursor);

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

        QObject::connect(row.seekSlider, &QSlider::valueChanged, row.container, [this, playingId](int ms) {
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
        updateMixerStyles();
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
        const bool nextPaused = sound.paused.load();
        const bool pauseChanged = (row.paused != nextPaused);
        row.paused = nextPaused;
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
        if (pauseChanged)
        {
            updateLiveAndPlaybackControls();
            updateMixerStyles();
        }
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
        playingFrame->setVisible(!playingRows.empty() || !passthroughRows.empty());
        updateStopAllButton();
        updateLiveAndPlaybackControls();
        updateMixerStyles();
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
        syncPassthroughRows();
        if (passthroughDialog && passthroughDialog->isVisible())
        {
            passthroughDialog->refreshList();
        }
        updateSoundPlayingIndicators();
    }

    void QtWindow::syncPassthroughRows()
    {
        if (shuttingDown || !playingFrame || !playingLayout)
        {
            return;
        }

        const auto active = Globals::gAudioBackend ? Globals::gAudioBackend->currentlyPassedThrough()
                                                   : std::set<std::string>{};

        for (auto it = passthroughRows.begin(); it != passthroughRows.end();)
        {
            if (active.count(it->first) == 0)
            {
                if (it->second.container)
                {
                    playingLayout->removeWidget(it->second.container);
                    it->second.container->deleteLater();
                }
                it = passthroughRows.erase(it);
            }
            else
            {
                ++it;
            }
        }

        std::vector<std::shared_ptr<IconPlaybackApp>> apps;
        const bool needLookup = std::any_of(active.begin(), active.end(),
                                            [&](const std::string &appId) { return passthroughRows.count(appId) == 0; });
        if (needLookup)
        {
            apps = getPlayback();
        }

        for (const auto &appId : active)
        {
            if (passthroughRows.count(appId) > 0)
            {
                continue;
            }

            QString displayName = QString::fromStdString(appId);
            QIcon appIcon;
            for (const auto &app : apps)
            {
                if (app && app->application == appId)
                {
                    displayName = QString::fromStdString(app->name);
                    appIcon = iconFromSpec(app->appIcon);
                    break;
                }
            }

            PassthroughRow row;
            row.container = new QWidget(playingFrame);
            auto *h = new QHBoxLayout(row.container);
            h->setContentsMargins(0, 0, 0, 0);
            h->setSpacing(6);

            const bool supportsGain = Globals::gAudioBackend && Globals::gAudioBackend->supportsPassthroughGain();

            const QString elidedTitle =
                row.container->fontMetrics().elidedText(displayName, Qt::ElideRight, 175);
            row.nameLabel = new QLabel(elidedTitle, row.container);
            row.nameLabel->setMinimumWidth(90);
            row.nameLabel->setMaximumWidth(185);
            row.nameLabel->setToolTip(displayName + QObject::tr(" (App Passthrough)"));

            row.badgeLabel = new QLabel(QObject::tr("PASSTHROUGH"), row.container);
            QFont badgeFont = row.badgeLabel->font();
            badgeFont.setPointSize(std::max(7, badgeFont.pointSize() - 2));
            badgeFont.setBold(true);
            row.badgeLabel->setFont(badgeFont);

            auto *stopBtn = new QToolButton(row.container);
            stopBtn->setIcon(themeOrStandardIcon(QStringLiteral("media-playback-stop"),
                                                 QStyle::SP_MediaStop, row.container));
            stopBtn->setToolTip(QObject::tr("Stop passthrough"));

            if (supportsGain)
            {
                row.pauseBtn = new QToolButton(row.container);
                row.pauseBtn->setIcon(themeOrStandardIcon(QStringLiteral("media-playback-pause"),
                                                          QStyle::SP_MediaPause, row.container));
                row.pauseBtn->setToolTip(QObject::tr("Pause / resume passthrough"));

                row.volIconLabel = new QLabel(row.container);
                row.volIconLabel->setPixmap(
                    themeOrStandardIcon(QStringLiteral("audio-volume-high"), QStyle::SP_MediaVolume, row.container)
                        .pixmap(14, 14));
                row.volIconLabel->setToolTip(QObject::tr("Passthrough gain"));

                row.volumeSlider = new VolumeSlider(Qt::Horizontal, row.container);
                row.volumeSlider->setRange(0, 100);
                row.volumeSlider->setValue(row.volume);
                row.volumeSlider->setCursor(Qt::PointingHandCursor);
                row.volumeSlider->setToolTip(QObject::tr("Passthrough volume"));

                row.volumeLabel = new QLabel(QStringLiteral("100%"), row.container);
                row.volumeLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
                row.volumeLabel->setMinimumWidth(38);

                h->addWidget(row.pauseBtn);
                if (!appIcon.isNull())
                {
                    row.iconLabel = new QLabel(row.container);
                    row.iconLabel->setPixmap(appIcon.pixmap(16, 16));
                    h->addWidget(row.iconLabel);
                }
                h->addWidget(row.nameLabel);
                h->addWidget(row.badgeLabel);
                h->addWidget(row.volIconLabel);
                h->addWidget(row.volumeSlider, 1);
                h->addWidget(row.volumeLabel);
                h->addWidget(stopBtn);

                QObject::connect(row.pauseBtn, &QToolButton::clicked, row.container, [this, appId] {
                    auto it = passthroughRows.find(appId);
                    if (it == passthroughRows.end())
                    {
                        return;
                    }
                    it->second.paused = !it->second.paused;
                    if (Globals::gAudioBackend)
                    {
                        Globals::gAudioBackend->setPassthroughMuted(appId, it->second.paused);
                    }
                    it->second.pauseBtn->setIcon(themeOrStandardIcon(
                        it->second.paused ? QStringLiteral("media-playback-start")
                                          : QStringLiteral("media-playback-pause"),
                        it->second.paused ? QStyle::SP_MediaPlay : QStyle::SP_MediaPause, it->second.container));
                    updateMixerStyles();
                });

                QObject::connect(row.volumeSlider, &QSlider::valueChanged, row.container, [this, appId](int val) {
                    auto it = passthroughRows.find(appId);
                    if (it == passthroughRows.end())
                    {
                        return;
                    }
                    it->second.volume = val;
                    it->second.volumeLabel->setText(QString::number(val) + QLatin1Char('%'));
                    if (Globals::gAudioBackend)
                    {
                        Globals::gAudioBackend->setPassthroughVolume(appId, static_cast<float>(val) / 100.0f);
                    }
                });
            }
            else
            {
                if (!appIcon.isNull())
                {
                    row.iconLabel = new QLabel(row.container);
                    row.iconLabel->setPixmap(appIcon.pixmap(16, 16));
                    h->addWidget(row.iconLabel);
                }
                h->addWidget(row.nameLabel);
                h->addWidget(row.badgeLabel);
                auto *activeLbl = new QLabel(QObject::tr("Active"), row.container);
                activeLbl->setEnabled(false);
                h->addStretch(1);
                h->addWidget(activeLbl);
                h->addWidget(stopBtn);
            }

            QObject::connect(stopBtn, &QToolButton::clicked, row.container, [this, appId] {
                stopPassthrough(appId);
                syncPassthroughRows();
                if (passthroughDialog && passthroughDialog->isVisible())
                {
                    passthroughDialog->refreshList();
                }
            });

            playingLayout->addWidget(row.container);
            passthroughRows.emplace(appId, row);
        }

        playingFrame->setVisible(!playingRows.empty() || !passthroughRows.empty());
        updateStopAllButton();
        updateLiveAndPlaybackControls();
        updateMixerStyles();
    }

    void QtWindow::updateStopAllButton()
    {
        if (stopAllBtn)
        {
            stopAllBtn->setEnabled(!playingRows.empty() || !passthroughRows.empty());
        }
        if (pauseAllBtn)
        {
            pauseAllBtn->setEnabled(!playingRows.empty());
        }
    }

    void QtWindow::updateLiveAndPlaybackControls()
    {
        bool allPaused = !playingRows.empty();

        for (const auto &[id, row] : playingRows)
        {
            if (!row.paused)
            {
                allPaused = false;
                break;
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
    }

    void QtWindow::updateMixerStyles()
    {
        if (!mainWindow || !localVolSlider || !remoteVolSlider || !syncVolBtn || !localMuteBtn || !remoteMuteBtn ||
            !localVolLabel || !remoteVolLabel)
        {
            return;
        }

        const auto &s = Globals::gSettings;
        const QPalette pal = mainWindow->palette();
        const bool dark = pal.color(QPalette::Window).lightness() < 128;
        const QColor accent = pal.color(QPalette::Highlight);
        const QColor textCol = pal.color(QPalette::WindowText);
        const QColor trackBg = dark ? QColor(QStringLiteral("#35393e")) : pal.color(QPalette::Mid).lighter(115);
        const QColor mutedFill = dark ? QColor(QStringLiteral("#5c636b")) : QColor(QStringLiteral("#9aa1a8"));
        const QColor handleBg = dark ? QColor(QStringLiteral("#eff0f1")) : QColor(QStringLiteral("#ffffff"));
        const QColor mutedText = dark ? QColor(QStringLiteral("#7f868d")) : QColor(QStringLiteral("#6e757c"));
        const QColor midBorder = dark ? QColor(QStringLiteral("#3f444a")) : pal.color(QPalette::Mid);

        const QColor passthroughAccent =
            dark ? QColor(QStringLiteral("#1abc9c")) : QColor(QStringLiteral("#128f76"));
        auto styleSliderWithAccent = [&](QSlider *slider, bool muted, const QColor &fillAccent) {
            const QString fillCol = (muted ? mutedFill : fillAccent).name(QColor::HexRgb);
            const QString trackCol = trackBg.name(QColor::HexRgb);
            const QString handleCol = handleBg.name(QColor::HexRgb);
            slider->setStyleSheet(QStringLiteral(
                "QSlider::groove:horizontal { height: 6px; background: %1; border-radius: 3px; }"
                "QSlider::sub-page:horizontal { height: 6px; background: %2; border-radius: 3px; }"
                "QSlider::add-page:horizontal { height: 6px; background: %1; border-radius: 3px; }"
                "QSlider::handle:horizontal { width: 14px; height: 14px; margin: -4px 0; border-radius: 7px; "
                "background: %3; border: 2px solid %2; }")
                                      .arg(trackCol, fillCol, handleCol));
        };
        auto styleSlider = [&](QSlider *slider, bool muted) {
            styleSliderWithAccent(slider, muted, accent);
        };

        auto styleMuteButton = [&](QToolButton *btn, QLabel *pctLbl, bool muted) {
            if (muted)
            {
                btn->setStyleSheet(QStringLiteral(
                    "QToolButton { color: %1; text-decoration: line-through; "
                    "background: rgba(218, 68, 83, 0.16); border: 1px solid rgba(218, 68, 83, 0.45); "
                    "border-radius: 4px; padding: 3px 6px; }")
                                       .arg(mutedText.name(QColor::HexRgb)));
                pctLbl->setStyleSheet(QStringLiteral("color: %1;").arg(mutedText.name(QColor::HexRgb)));
            }
            else
            {
                btn->setStyleSheet(QStringLiteral(
                    "QToolButton { color: %1; background: transparent; border: 1px solid transparent; "
                    "border-radius: 4px; padding: 3px 6px; }"
                    "QToolButton:hover { background: rgba(128, 128, 128, 0.14); }")
                                       .arg(textCol.name(QColor::HexRgb)));
                pctLbl->setStyleSheet(QStringLiteral("color: %1;").arg(textCol.name(QColor::HexRgb)));
            }
        };

        styleSlider(localVolSlider, s.localMuted);
        styleSlider(remoteVolSlider, s.remoteMuted);
        styleMuteButton(localMuteBtn, localVolLabel, s.localMuted);
        styleMuteButton(remoteMuteBtn, remoteVolLabel, s.remoteMuted);
        if (s.remoteMuted)
        {
            QIcon rmIcon = QIcon::fromTheme(QStringLiteral("microphone-sensitivity-muted"));
            if (rmIcon.isNull())
            {
                rmIcon = QIcon::fromTheme(QStringLiteral("audio-input-microphone-muted"));
            }
            if (rmIcon.isNull())
            {
                rmIcon = makeMutedMicIcon(mutedText);
            }
            remoteMuteBtn->setIcon(rmIcon);
        }

        for (auto &[id, row] : playingRows)
        {
            if (row.seekSlider)
            {
                styleSlider(row.seekSlider, row.paused);
            }
        }
        for (auto &[appId, row] : passthroughRows)
        {
            if (row.volumeSlider)
            {
                styleSliderWithAccent(row.volumeSlider, row.paused, passthroughAccent);
            }
            if (row.badgeLabel)
            {
                if (row.paused)
                {
                    row.badgeLabel->setStyleSheet(QStringLiteral(
                        "QLabel { color: %1; background: rgba(128, 128, 128, 0.14); border: 1px solid %2; "
                        "border-radius: 4px; padding: 1px 5px; }")
                                                      .arg(mutedText.name(QColor::HexRgb), midBorder.name(QColor::HexRgb)));
                }
                else
                {
                    row.badgeLabel->setStyleSheet(QStringLiteral(
                        "QLabel { color: %1; background: rgba(%2, %3, %4, 0.16); border: 1px solid %1; "
                        "border-radius: 4px; padding: 1px 5px; }")
                                                      .arg(passthroughAccent.name(QColor::HexRgb))
                                                      .arg(passthroughAccent.red())
                                                      .arg(passthroughAccent.green())
                                                      .arg(passthroughAccent.blue()));
                }
            }
            if (row.volumeLabel)
            {
                row.volumeLabel->setStyleSheet(
                    QStringLiteral("color: %1;").arg((row.paused ? mutedText : textCol).name(QColor::HexRgb)));
            }
        }

        syncVolBtn->setIcon(makeLinkIcon(s.syncVolumes ? accent : mutedText));
        if (viewPadBtn && QIcon::fromTheme(QStringLiteral("view-grid")).isNull())
        {
            viewPadBtn->setIcon(makePadGridIcon(textCol));
        }
        if (s.syncVolumes)
        {
            syncVolBtn->setStyleSheet(QStringLiteral(
                "QToolButton { background: rgba(%1, %2, %3, 0.20); border: 1px solid %4; "
                "border-radius: 6px; padding: 4px; }")
                                          .arg(accent.red())
                                          .arg(accent.green())
                                          .arg(accent.blue())
                                          .arg(accent.name(QColor::HexRgb)));
        }
        else
        {
            syncVolBtn->setStyleSheet(QStringLiteral(
                "QToolButton { background: transparent; border: 1px solid %1; "
                "border-radius: 6px; padding: 4px; }"
                "QToolButton:hover { border-color: %2; }")
                                          .arg(midBorder.name(QColor::HexRgb), accent.name(QColor::HexRgb)));
        }
    }

    // ---- Public helpers for dialogs ----

} // namespace Soundux::Objects
#endif
