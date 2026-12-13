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
#include <QClipboard>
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
#include <QScrollBar>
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

        const QString viewContextKey =
            QStringLiteral("%1|%2|%3|%4")
                .arg(Globals::gData.isOnFavorites ? 1 : 0)
                .arg(Globals::gSettings.selectedTab)
                .arg(searchAll ? 1 : 0)
                .arg(query);
        static QString lastViewContextKey;
        const bool sameContext = (viewContextKey == lastViewContextKey);
        lastViewContextKey = viewContextKey;

        std::optional<std::uint32_t> prevSelectedId;
        int prevListScroll = 0;
        int prevGridScroll = 0;
        if (sameContext)
        {
            if (listTree)
            {
                prevListScroll = listTree->verticalScrollBar() ? listTree->verticalScrollBar()->value() : 0;
                if (auto *cur = listTree->currentItem())
                {
                    prevSelectedId = cur->data(0, Qt::UserRole).toUInt();
                }
            }
            if (gridList)
            {
                prevGridScroll = gridList->verticalScrollBar() ? gridList->verticalScrollBar()->value() : 0;
                if (!prevSelectedId)
                {
                    if (auto *cur = gridList->currentItem())
                    {
                        prevSelectedId = cur->data(Qt::UserRole).toUInt();
                    }
                }
            }
        }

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
                std::sort(sounds.begin(), sounds.end(), [](const Sound &a, const Sound &b) {
                    return QString::compare(QString::fromStdString(a.name), QString::fromStdString(b.name),
                                            Qt::CaseInsensitive) < 0;
                });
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

        const bool canReorderNow =
            !Globals::gData.isOnFavorites && !Globals::gData.getTabs().empty() && query.isEmpty();

        // Populate list view
        listTree->clear();
        listTree->setDragEnabled(canReorderNow);
        bool anyMissingDuration = false;
        for (const auto &sound : sounds)
        {
            const auto hk = Globals::gHotKeys.getKeySequence(sound.hotkeys);
            const bool isTrimmed = sound.startMs.has_value() || sound.endMs.has_value();
            QString displayName = QString::fromStdString(sound.name);
            if (isTrimmed)
            {
                displayName += QStringLiteral("  ✂");
            }

            const auto effMs = effectiveSoundDurationMs(sound);
            if (!sound.durationMs)
            {
                anyMissingDuration = true;
            }
            const QString durText = effMs ? formatDurationLabel(*effMs) : QStringLiteral("—");

            QString volText;
            if (sound.localVolume || sound.remoteVolume)
            {
                volText = QStringLiteral("%1% / %2%")
                              .arg(sound.localVolume.value_or(Globals::gSettings.localVolume))
                              .arg(sound.remoteVolume.value_or(Globals::gSettings.remoteVolume));
            }
            auto *item = new QTreeWidgetItem(listTree);
            item->setFlags((item->flags() | Qt::ItemIsDragEnabled) & ~Qt::ItemIsDropEnabled);
            item->setText(0, displayName);
            item->setText(1, durText);
            item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
            item->setText(2, QString::fromStdString(hk));
            item->setText(3, volText);
            item->setText(4, sound.isFavorite ? QStringLiteral("★") : QStringLiteral("☆"));
            item->setTextAlignment(4, Qt::AlignCenter);
            item->setSizeHint(0, QSize(0, 28));
            const QString tip = buildSoundTooltip(sound, hk);
            for (int c = 0; c < 5; ++c)
            {
                item->setToolTip(c, tip);
            }
            item->setData(0, Qt::UserRole, static_cast<unsigned int>(sound.id));
            if (prevSelectedId && sound.id == *prevSelectedId)
            {
                listTree->setCurrentItem(item);
            }
        }
        if (sameContext && listTree->verticalScrollBar())
        {
            listTree->verticalScrollBar()->setValue(prevListScroll);
        }

        // Populate grid / launchpad view
        gridList->clear();
        gridList->setDragEnabled(canReorderNow);
        const bool isLaunchpad = Globals::gSettings.viewMode == Enums::ViewMode::EmulatedLaunchpad;
        gridList->setGridSize(isLaunchpad ? QSize(124, 96) : QSize(196, 80));
        gridList->setIconSize(QSize(20, 20));
        for (const auto &sound : sounds)
        {
            const auto hk = Globals::gHotKeys.getKeySequence(sound.hotkeys);
            auto *item = new QListWidgetItem(buildGridItemText(sound, hk), gridList);
            item->setData(Qt::UserRole, static_cast<unsigned int>(sound.id));
            item->setTextAlignment(isLaunchpad ? Qt::AlignCenter : (Qt::AlignLeft | Qt::AlignVCenter));
            item->setSizeHint(isLaunchpad ? QSize(116, 88) : QSize(188, 72));
            item->setToolTip(buildSoundTooltip(sound, hk));
            if (prevSelectedId && sound.id == *prevSelectedId)
            {
                gridList->setCurrentItem(item);
            }
        }
        if (sameContext && gridList->verticalScrollBar())
        {
            gridList->verticalScrollBar()->setValue(prevGridScroll);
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

        if (anyMissingDuration)
        {
            probeMissingDurationsAsync();
        }
    }

    void QtWindow::updateSoundDurationInViews(std::uint32_t soundId, std::uint64_t durationMs)
    {
        auto soundOpt = Globals::gData.getSound(soundId);
        if (!soundOpt)
        {
            return;
        }
        Sound sound = soundOpt->get();
        sound.durationMs = durationMs;
        const auto hk = Globals::gHotKeys.getKeySequence(sound.hotkeys);
        const auto effMs = effectiveSoundDurationMs(sound);
        const QString durText = effMs ? formatDurationLabel(*effMs) : QStringLiteral("—");
        const QString tip = buildSoundTooltip(sound, hk);

        if (listTree)
        {
            for (int i = 0; i < listTree->topLevelItemCount(); ++i)
            {
                auto *item = listTree->topLevelItem(i);
                if (item->data(0, Qt::UserRole).toUInt() == soundId)
                {
                    item->setText(1, durText);
                    for (int c = 0; c < 5; ++c)
                    {
                        item->setToolTip(c, tip);
                    }
                    break;
                }
            }
        }
        if (gridList)
        {
            const QString gridText = buildGridItemText(sound, hk);
            for (int i = 0; i < gridList->count(); ++i)
            {
                auto *item = gridList->item(i);
                if (item->data(Qt::UserRole).toUInt() == soundId)
                {
                    item->setText(gridText);
                    item->setToolTip(tip);
                    break;
                }
            }
        }
    }

    void QtWindow::probeMissingDurationsAsync()
    {
        if (durationProbeRunning.exchange(true))
        {
            return;
        }

        std::vector<std::pair<std::uint32_t, std::string>> targets;
        const auto tabs = Globals::gData.getTabs();
        for (const auto &tab : tabs)
        {
            if (tab.id == Globals::gSettings.selectedTab)
            {
                for (const auto &s : tab.sounds)
                {
                    if (!s.durationMs)
                    {
                        targets.emplace_back(s.id, s.path);
                    }
                }
            }
        }
        for (const auto &tab : tabs)
        {
            if (tab.id != Globals::gSettings.selectedTab)
            {
                for (const auto &s : tab.sounds)
                {
                    if (!s.durationMs)
                    {
                        targets.emplace_back(s.id, s.path);
                    }
                }
            }
        }

        if (targets.empty())
        {
            durationProbeRunning.store(false);
            return;
        }

        auto alive = aliveToken;
        std::thread([this, alive, targets = std::move(targets)]() mutable {
            std::vector<std::pair<std::uint32_t, std::uint64_t>> batch;
            batch.reserve(12);

            auto flushBatch = [this, &alive, &batch]() {
                if (batch.empty() || !alive || !alive->load())
                {
                    batch.clear();
                    return;
                }
                auto moved = std::move(batch);
                batch.clear();
                invokeOnMainThread([this, alive, moved = std::move(moved)]() {
                    if (!alive || !alive->load() || shuttingDown)
                    {
                        return;
                    }
                    for (const auto &[id, ms] : moved)
                    {
                        if (auto s = Globals::gData.getSound(id))
                        {
                            s->get().durationMs = ms;
                        }
                        updateSoundDurationInViews(id, ms);
                    }
                });
            };

            for (const auto &[id, path] : targets)
            {
                if (!alive || !alive->load())
                {
                    break;
                }
                if (auto ms = Audio::getDurationMs(path))
                {
                    batch.emplace_back(id, *ms);
                    if (batch.size() >= 12)
                    {
                        flushBatch();
                    }
                }
            }
            flushBatch();

            if (alive && alive->load())
            {
                invokeOnMainThread([this] { durationProbeRunning.store(false); });
            }
        }).detach();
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

    void QtWindow::handleDroppedUrls(const QList<QUrl> &urls, std::optional<std::uint32_t> explicitTargetTabId)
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
            std::optional<Tab> targetTab;
            if (explicitTargetTabId)
            {
                targetTab = Globals::gData.getTab(*explicitTargetTabId);
            }
            else if (!Globals::gData.isOnFavorites)
            {
                targetTab = Globals::gData.getTab(Globals::gSettings.selectedTab);
            }
            if (!targetTab)
            {
                showStatusMessage(QObject::tr("Add or select a folder tab first before dropping audio files"), true);
                return;
            }

            std::size_t copiedCount = 0;
            const std::filesystem::path destDir(targetTab->path);
            for (const auto &file : audioFiles)
            {
                const auto destPath =
                    QtUi::makeUniqueOutputPath(destDir, file.stem().u8string(), file.extension().u8string());
                ec.clear();
                if (std::filesystem::copy_file(file, destPath, ec) && !ec)
                {
                    ++copiedCount;
                }
            }

            if (copiedCount > 0)
            {
                refreshTabById(targetTab->id);
                showStatusMessage(
                    QObject::tr("Copied %1 sound(s) to %2").arg(copiedCount).arg(QString::fromStdString(targetTab->name)),
                    false);
            }
            else if (convertibleFiles.empty())
            {
                showStatusMessage(QObject::tr("Dropped audio file(s) could not be copied"), true);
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
        QColor activeBg = mainWindow->palette().color(QPalette::Highlight);
        activeBg.setAlpha(45);
        const QBrush listActiveBrush(activeBg);
        activeBg.setAlpha(55);
        const QBrush gridActiveBrush(activeBg);

        for (int i = 0; i < listTree->topLevelItemCount(); ++i)
        {
            auto *item = listTree->topLevelItem(i);
            const bool active = activeSoundIds.count(item->data(0, Qt::UserRole).toUInt()) > 0;
            item->setIcon(0, active ? playIcon : QIcon());
            QFont f = item->font(0);
            f.setBold(active);
            item->setFont(0, f);
            for (int col = 0; col < 5; ++col)
            {
                item->setBackground(col, active ? listActiveBrush : QBrush());
            }
        }

        for (int i = 0; i < gridList->count(); ++i)
        {
            auto *item = gridList->item(i);
            const bool active = activeSoundIds.count(item->data(Qt::UserRole).toUInt()) > 0;
            QFont f = item->font();
            f.setBold(active);
            item->setFont(f);
            item->setIcon(active ? playIcon : QIcon());
            item->setBackground(active ? gridActiveBrush : QBrush());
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

        if (viewListBtn && viewGridBtn && viewPadBtn)
        {
            blockAndSet(viewListBtn, [&] { viewListBtn->setChecked(s.viewMode == Enums::ViewMode::List); });
            blockAndSet(viewGridBtn, [&] { viewGridBtn->setChecked(s.viewMode == Enums::ViewMode::Grid); });
            blockAndSet(viewPadBtn, [&] {
                viewPadBtn->setChecked(s.viewMode == Enums::ViewMode::EmulatedLaunchpad);
            });
        }
        if (sequenceModeCombo)
        {
            blockAndSet(sequenceModeCombo, [&] { sequenceModeCombo->setCurrentIndex(static_cast<int>(s.sequenceMode)); });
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
        const QColor mutedIconCol =
            mainWindow->palette().color(QPalette::Window).lightness() < 128 ? QColor(QStringLiteral("#7f868d"))
                                                                            : QColor(QStringLiteral("#6e757c"));
        if (remoteMuteBtn)
        {
            blockAndSet(remoteMuteBtn, [&] {
                remoteMuteBtn->setChecked(s.remoteMuted);
                QIcon icon;
                if (s.remoteMuted)
                {
                    icon = QIcon::fromTheme(QStringLiteral("microphone-sensitivity-muted"));
                    if (icon.isNull())
                    {
                        icon = QIcon::fromTheme(QStringLiteral("audio-input-microphone-muted"));
                    }
                    if (icon.isNull())
                    {
                        icon = makeMutedMicIcon(mutedIconCol);
                    }
                }
                else
                {
                    icon = themeOrStandardIcon(QStringLiteral("audio-input-microphone"), QStyle::SP_MediaVolume,
                                               mainWindow.get());
                }
                remoteMuteBtn->setIcon(icon);
            });
        }
        updateLiveAndPlaybackControls();
        updateMixerStyles();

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
                    case Enums::SortMode::Custom:
                        comboIdx = 4;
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

    std::vector<std::uint32_t> QtWindow::selectedSoundIds() const
    {
        std::vector<std::uint32_t> ids;
        if (!viewStack)
        {
            return ids;
        }
        if (viewStack->currentIndex() == 0 && listTree)
        {
            for (QTreeWidgetItem *item : listTree->selectedItems())
            {
                if (item)
                {
                    const auto id = item->data(0, Qt::UserRole).toUInt();
                    if (std::find(ids.begin(), ids.end(), id) == ids.end())
                    {
                        ids.push_back(id);
                    }
                }
            }
        }
        else if (viewStack->currentIndex() == 1 && gridList)
        {
            for (QListWidgetItem *item : gridList->selectedItems())
            {
                if (item)
                {
                    const auto id = item->data(Qt::UserRole).toUInt();
                    if (std::find(ids.begin(), ids.end(), id) == ids.end())
                    {
                        ids.push_back(id);
                    }
                }
            }
        }
        return ids;
    }

    void QtWindow::transferSoundsToTabUi(const std::vector<std::uint32_t> &soundIds, std::uint32_t targetTabId,
                                         bool copyOnly)
    {
        auto targetTab = Globals::gData.getTab(targetTabId);
        if (!targetTab || soundIds.empty())
        {
            return;
        }
        const QString targetName = QString::fromStdString(targetTab->name);
        std::size_t okCount = 0;
        for (const auto id : soundIds)
        {
            if (transferSoundToTab(id, targetTabId, copyOnly))
            {
                ++okCount;
            }
        }
        if (okCount > 0)
        {
            rebuildTabs();
            rebuildSounds();
            showStatusMessage(
                copyOnly ? QObject::tr("Copied %1 sound(s) to %2").arg(okCount).arg(targetName)
                         : QObject::tr("Moved %1 sound(s) to %2").arg(okCount).arg(targetName),
                false);
        }
        else
        {
            showStatusMessage(
                copyOnly ? QObject::tr("Could not copy sound(s) to %1").arg(targetName)
                         : QObject::tr("Sound(s) already in %1 or could not be moved").arg(targetName),
                true);
        }
    }

    void QtWindow::duplicateSoundsUi(const std::vector<std::uint32_t> &soundIds)
    {
        if (soundIds.empty())
        {
            return;
        }
        std::size_t okCount = 0;
        for (const auto id : soundIds)
        {
            std::optional<std::uint32_t> owningTabId;
            for (const auto &t : Globals::gData.getTabs())
            {
                if (std::any_of(t.sounds.begin(), t.sounds.end(), [&](const Sound &s) { return s.id == id; }))
                {
                    owningTabId = t.id;
                    break;
                }
            }
            if (owningTabId && transferSoundToTab(id, *owningTabId, true))
            {
                ++okCount;
            }
        }
        if (okCount > 0)
        {
            rebuildTabs();
            rebuildSounds();
            showStatusMessage(QObject::tr("Duplicated %1 sound(s)").arg(okCount), false);
        }
        else
        {
            showStatusMessage(QObject::tr("Failed to duplicate sound(s)"), true);
        }
    }

    void QtWindow::renameSoundUi(std::uint32_t soundId)
    {
        auto soundOpt = Globals::gData.getSound(soundId);
        if (!soundOpt)
        {
            return;
        }
        const Sound sound = soundOpt->get();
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
    }

    void QtWindow::deleteSoundsUi(const std::vector<std::uint32_t> &soundIds)
    {
        if (soundIds.empty())
        {
            return;
        }
        QString question;
        if (soundIds.size() == 1)
        {
            auto sOpt = Globals::gData.getSound(soundIds.front());
            if (!sOpt)
            {
                return;
            }
            const QString name = QString::fromStdString(sOpt->get().name);
            question = Globals::gSettings.deleteToTrash
                           ? QObject::tr("Move \"%1\" to Trash?").arg(name)
                           : QObject::tr("Permanently delete \"%1\"? This cannot be undone.").arg(name);
        }
        else
        {
            question = Globals::gSettings.deleteToTrash
                           ? QObject::tr("Move %1 selected files to Trash?").arg(soundIds.size())
                           : QObject::tr("Permanently delete %1 selected files? This cannot be undone.")
                                 .arg(soundIds.size());
        }

        if (QMessageBox::question(mainWindow.get(), QObject::tr("Delete Sound"), question) != QMessageBox::Yes)
        {
            return;
        }

        std::set<std::uint32_t> affectedTabs;
        std::size_t deletedCount = 0;
        for (const auto id : soundIds)
        {
            for (const auto &t : Globals::gData.getTabs())
            {
                if (std::any_of(t.sounds.begin(), t.sounds.end(), [&](const Sound &s) { return s.id == id; }))
                {
                    affectedTabs.insert(t.id);
                    break;
                }
            }
            if (deleteSound(id))
            {
                ++deletedCount;
            }
        }

        if (deletedCount > 0)
        {
            if (!affectedTabs.empty())
            {
                for (const auto tabId : affectedTabs)
                {
                    refreshTab(tabId);
                }
            }
            else
            {
                for (const auto &t : Globals::gData.getTabs())
                {
                    refreshTab(t.id);
                }
            }
            rebuildTabs();
            rebuildSounds();
            showStatusMessage(QObject::tr("Deleted %1 sound(s)").arg(deletedCount), false);
        }
    }

    void QtWindow::favoriteSoundsUi(const std::vector<std::uint32_t> &soundIds, bool favorite)
    {
        if (soundIds.empty())
        {
            return;
        }
        std::size_t changed = 0;
        for (const auto id : soundIds)
        {
            if (auto sOpt = Globals::gData.getSound(id))
            {
                if (sOpt->get().isFavorite != favorite)
                {
                    Globals::gData.markFavorite(id, favorite);
                    ++changed;
                }
            }
        }
        if (changed > 0)
        {
            rebuildSounds();
            showStatusMessage(favorite ? QObject::tr("Added %1 sound(s) to Favorites").arg(changed)
                                       : QObject::tr("Removed %1 sound(s) from Favorites").arg(changed),
                              false);
        }
    }

    void QtWindow::copySoundsToClipboard(const std::vector<std::uint32_t> &soundIds, bool cut)
    {
        if (soundIds.empty())
        {
            return;
        }
        auto *cb = QApplication::clipboard();
        if (!cb)
        {
            return;
        }
        auto *md = new QMimeData();
        md->setData(QLatin1String(kSoundIdsMime), encodeSoundIdsMime(soundIds));
        QList<QUrl> urls;
        for (const auto id : soundIds)
        {
            if (auto sOpt = Globals::gData.getSound(id))
            {
                urls.append(QUrl::fromLocalFile(QString::fromStdString(sOpt->get().path)));
            }
        }
        if (!urls.isEmpty())
        {
            md->setUrls(urls);
        }
        clipboardCut = cut;
        cb->setMimeData(md);
        showStatusMessage(
            cut ? QObject::tr("Cut %1 sound(s)").arg(soundIds.size())
                : QObject::tr("Copied %1 sound(s)").arg(soundIds.size()),
            false);
    }

    void QtWindow::pasteFromClipboard()
    {
        auto *cb = QApplication::clipboard();
        if (!cb)
        {
            return;
        }
        const QMimeData *md = cb->mimeData();
        if (!md)
        {
            return;
        }
        if (Globals::gData.isOnFavorites)
        {
            showStatusMessage(QObject::tr("Select a folder tab first before pasting sounds"), true);
            return;
        }
        auto targetTab = Globals::gData.getTab(Globals::gSettings.selectedTab);
        if (!targetTab)
        {
            showStatusMessage(QObject::tr("Add or select a folder tab first before pasting sounds"), true);
            return;
        }

        if (md->hasFormat(QLatin1String(kSoundIdsMime)))
        {
            const auto ids = parseSoundIdsMime(md);
            if (!ids.empty())
            {
                const bool isCut = clipboardCut;
                clipboardCut = false;
                transferSoundsToTabUi(ids, targetTab->id, !isCut);
                if (isCut)
                {
                    cb->clear();
                }
                return;
            }
        }
        if (md->hasUrls() && hasDroppableAudioUrl(md->urls()))
        {
            handleDroppedUrls(md->urls(), targetTab->id);
        }
    }

    void QtWindow::locateSoundInUi(std::uint32_t soundId)
    {
        std::optional<std::uint32_t> targetTabIdx;
        const auto tabs = Globals::gData.getTabs();
        for (std::size_t i = 0; i < tabs.size(); ++i)
        {
            if (std::any_of(tabs[i].sounds.begin(), tabs[i].sounds.end(),
                            [&](const Sound &s) { return s.id == soundId; }))
            {
                targetTabIdx = static_cast<std::uint32_t>(i);
                break;
            }
        }
        if (!targetTabIdx)
        {
            return;
        }

        if (searchEdit && !searchEdit->text().isEmpty())
        {
            const bool oldBlock = searchEdit->blockSignals(true);
            searchEdit->clear();
            searchEdit->blockSignals(oldBlock);
        }

        if (Globals::gData.isOnFavorites)
        {
            setIsOnFavorites(false);
            if (favoritesBtn)
            {
                favoritesBtn->setChecked(false);
            }
            if (sortModeCombo)
            {
                sortModeCombo->setEnabled(true);
            }
        }

        if (Globals::gSettings.selectedTab != *targetTabIdx)
        {
            Globals::gSettings.selectedTab = *targetTabIdx;
            if (tabBar && static_cast<int>(*targetTabIdx) < tabBar->count())
            {
                const bool oldBlock = tabBar->blockSignals(true);
                tabBar->setCurrentIndex(static_cast<int>(*targetTabIdx));
                tabBar->blockSignals(oldBlock);
            }
            syncControlsFromSettings();
        }

        rebuildSounds();

        if (viewStack && viewStack->currentIndex() == 1 && gridList)
        {
            for (int i = 0; i < gridList->count(); ++i)
            {
                if (auto *item = gridList->item(i); item && item->data(Qt::UserRole).toUInt() == soundId)
                {
                    gridList->clearSelection();
                    gridList->setCurrentItem(item);
                    item->setSelected(true);
                    gridList->scrollToItem(item, QAbstractItemView::PositionAtCenter);
                    gridList->setFocus();
                    break;
                }
            }
        }
        else if (listTree)
        {
            for (int i = 0; i < listTree->topLevelItemCount(); ++i)
            {
                if (auto *item = listTree->topLevelItem(i); item && item->data(0, Qt::UserRole).toUInt() == soundId)
                {
                    listTree->clearSelection();
                    listTree->setCurrentItem(item);
                    item->setSelected(true);
                    listTree->scrollToItem(item, QAbstractItemView::PositionAtCenter);
                    listTree->setFocus();
                    break;
                }
            }
        }
    }

    void QtWindow::openSoundContextMenu(std::uint32_t soundId, const QPoint &globalPos)
    {
        auto ids = selectedSoundIds();
        if (ids.empty() || std::find(ids.begin(), ids.end(), soundId) == ids.end())
        {
            ids = {soundId};
        }

        const auto allTabs = Globals::gData.getTabs();
        QMenu menu(mainWindow.get());

        if (ids.size() > 1)
        {
            const auto count = ids.size();
            if (!allTabs.empty())
            {
                auto *moveMenu = menu.addMenu(QObject::tr("Move %1 Sounds to Tab").arg(count));
                auto *copyMenu = menu.addMenu(QObject::tr("Copy %1 Sounds to Tab").arg(count));
                for (const auto &t : allTabs)
                {
                    const QString tName = QString::fromStdString(t.name);
                    moveMenu->addAction(tName, [this, ids, tid = t.id] { transferSoundsToTabUi(ids, tid, false); });
                    copyMenu->addAction(tName, [this, ids, tid = t.id] { transferSoundsToTabUi(ids, tid, true); });
                }
                menu.addSeparator();
            }

            menu.addAction(QIcon::fromTheme(QStringLiteral("starred")),
                           QObject::tr("Add %1 to Favorites").arg(count),
                           [this, ids] { favoriteSoundsUi(ids, true); });
            menu.addAction(QObject::tr("Remove %1 from Favorites").arg(count),
                           [this, ids] { favoriteSoundsUi(ids, false); });
            menu.addSeparator();
            menu.addAction(QObject::tr("Duplicate %1 Sounds").arg(count), [this, ids] { duplicateSoundsUi(ids); });
            menu.addAction(themeOrStandardIcon(QStringLiteral("edit-delete"), QStyle::SP_TrashIcon, mainWindow.get()),
                           QObject::tr("Delete %1 Files...").arg(count), [this, ids] { deleteSoundsUi(ids); });
            menu.exec(globalPos);
            return;
        }

        auto soundOpt = Globals::gData.getSound(soundId);
        if (!soundOpt)
        {
            return;
        }
        const Sound sound = soundOpt->get();
        std::optional<std::uint32_t> owningTabId;
        for (const auto &t : allTabs)
        {
            if (std::any_of(t.sounds.begin(), t.sounds.end(), [&](const Sound &s) { return s.id == soundId; }))
            {
                owningTabId = t.id;
                break;
            }
        }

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
        menu.addSeparator();
        menu.addAction(QIcon::fromTheme(QStringLiteral("starred")),
                       sound.isFavorite ? QObject::tr("Remove from Favorites") : QObject::tr("Add to Favorites"),
                       [this, soundId, fav = sound.isFavorite] {
                           Globals::gData.markFavorite(soundId, !fav);
                           rebuildSounds();
                       });
        menu.addAction(QObject::tr("Set Hotkey..."), [this, sound] {
            if (auto keys = promptHotkey(QString::fromStdString(sound.name), sound.hotkeys, mainWindow.get(), sound.id))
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
        menu.addSeparator();

        if (allTabs.size() > 1)
        {
            auto *moveMenu = menu.addMenu(QObject::tr("Move to Tab"));
            auto *copyMenu = menu.addMenu(QObject::tr("Copy to Tab"));
            for (const auto &t : allTabs)
            {
                if (owningTabId && t.id == *owningTabId)
                {
                    continue;
                }
                const QString tName = QString::fromStdString(t.name);
                moveMenu->addAction(tName, [this, soundId, tid = t.id] {
                    transferSoundsToTabUi({soundId}, tid, false);
                });
                copyMenu->addAction(tName, [this, soundId, tid = t.id] {
                    transferSoundsToTabUi({soundId}, tid, true);
                });
            }
        }
        menu.addAction(QObject::tr("Duplicate"), [this, soundId] { duplicateSoundsUi({soundId}); });
        menu.addAction(QObject::tr("Rename..."), [this, soundId] { renameSoundUi(soundId); });
        menu.addAction(themeOrStandardIcon(QStringLiteral("document-open-folder"), QStyle::SP_DirOpenIcon,
                                           mainWindow.get()),
                       QObject::tr("Show in Folder"), [sound] {
                           const std::filesystem::path p(sound.path);
                           QDesktopServices::openUrl(
                               QUrl::fromLocalFile(QString::fromStdString(p.parent_path().u8string())));
                       });
        menu.addSeparator();
        menu.addAction(themeOrStandardIcon(QStringLiteral("edit-delete"), QStyle::SP_TrashIcon, mainWindow.get()),
                       QObject::tr("Delete File..."), [this, soundId] { deleteSoundsUi({soundId}); });

        menu.exec(globalPos);
    }

} // namespace Soundux::Objects
#endif
