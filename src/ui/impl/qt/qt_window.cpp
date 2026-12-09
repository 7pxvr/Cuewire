#if defined(SOUNDUX_UI_QT)
#include "qt_window.hpp"
#include "dialogs.hpp"
#include "soundpad_dialogs.hpp"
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
                    return QStringLiteral("Failed to set Cuewire as default device");
                case Enums::ErrorCode::YtdlNotFound:
                    return QStringLiteral("yt-dlp or ffmpeg is not installed");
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
                "/usr/share/pixmaps/cuewire.png",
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
            QIcon themeCuewire = QIcon::fromTheme(QStringLiteral("cuewire"));
            if (!themeCuewire.isNull())
            {
                return themeCuewire;
            }
            return QIcon::fromTheme(QStringLiteral("soundux"));
        }

        QIcon loadTrayIcon()
        {
            QIcon trayIcon(QStringLiteral(":/assets/cuewire-tray.png"));
            if (!trayIcon.isNull())
            {
                return trayIcon;
            }
            return loadAppIcon();
        }

        bool isDarkUiTheme()
        {
            if (Globals::gSettings.theme == Enums::Theme::Dark)
            {
                return true;
            }
            if (Globals::gSettings.theme == Enums::Theme::Light)
            {
                return false;
            }
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
            if (auto *hints = QGuiApplication::styleHints())
            {
                if (hints->colorScheme() == Qt::ColorScheme::Dark)
                {
                    return true;
                }
                if (hints->colorScheme() == Qt::ColorScheme::Light)
                {
                    return false;
                }
            }
#endif
            return QApplication::palette().color(QPalette::Window).lightness() < 128;
        }

        QIcon loadBreezeIcon(const QString &themeName)
        {
            const QStringList roots = isDarkUiTheme()
                                          ? QStringList{QStringLiteral("/usr/share/icons/breeze-dark"),
                                                        QStringLiteral("/usr/share/icons/breeze")}
                                          : QStringList{QStringLiteral("/usr/share/icons/breeze"),
                                                        QStringLiteral("/usr/share/icons/breeze-dark")};
            static const QStringList categories = {
                QStringLiteral("actions"), QStringLiteral("devices"), QStringLiteral("status"),
                QStringLiteral("places"),  QStringLiteral("apps"),    QStringLiteral("categories"),
            };
            static const QStringList sizes = {
                QStringLiteral("22"), QStringLiteral("24"), QStringLiteral("16"), QStringLiteral("32"),
            };

            for (const QString &root : roots)
            {
                if (!QDir(root).exists())
                {
                    continue;
                }
                for (const QString &cat : categories)
                {
                    for (const QString &sz : sizes)
                    {
                        const QString base = root + QLatin1Char('/') + cat + QLatin1Char('/') + sz + QLatin1Char('/');
                        const QString direct = base + themeName + QStringLiteral(".svg");
                        if (QFile::exists(direct))
                        {
                            return QIcon(direct);
                        }
                    }
                }
            }
            return {};
        }

        QIcon themeOrStandardIcon(const QString &themeName, QStyle::StandardPixmap fallback, QWidget *widget)
        {
            QIcon icon = loadBreezeIcon(themeName);
            if (!icon.isNull())
            {
                return icon;
            }
            icon = QIcon::fromTheme(themeName);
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
            std::function<void()> spacePauseHandler;

          public:
            AppKeyFilter(QMainWindow *mainWindow, std::function<void()> onSpacePause, QObject *parent = nullptr)
                : QObject(parent), mainWindow(mainWindow), spacePauseHandler(std::move(onSpacePause))
            {
            }

          protected:
            bool eventFilter(QObject *watched, QEvent *event) override
            {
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
                if (event->type() == QEvent::KeyPress && keyEvent->key() == Qt::Key_Space &&
                    !keyEvent->isAutoRepeat() && keyEvent->modifiers() == Qt::NoModifier)
                {
                    if (!qobject_cast<QAbstractButton *>(focus) && !qobject_cast<QComboBox *>(focus))
                    {
                        if (spacePauseHandler)
                        {
                            spacePauseHandler();
                        }
                        return true;
                    }
                    return false;
                }

                if (!Helpers::isWaylandSession())
                {
                    return false;
                }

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

        bool hasDroppableAudioUrl(const QList<QUrl> &urls)
        {
            std::error_code ec;
            for (const auto &url : urls)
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
                    return true;
                }
            }
            return false;
        }

        std::optional<std::uint64_t> effectiveSoundDurationMs(const Sound &sound)
        {
            if (sound.endMs && *sound.endMs > 0)
            {
                const auto s = sound.startMs.value_or(0);
                if (*sound.endMs > s)
                {
                    const auto endVal = sound.durationMs ? std::min(*sound.endMs, *sound.durationMs) : *sound.endMs;
                    if (endVal > s)
                    {
                        return endVal - s;
                    }
                }
            }
            if (sound.durationMs && *sound.durationMs > 0)
            {
                const auto s = sound.startMs.value_or(0);
                if (*sound.durationMs > s)
                {
                    return *sound.durationMs - s;
                }
                return *sound.durationMs;
            }
            return std::nullopt;
        }

        QString formatDurationLabel(std::uint64_t ms)
        {
            const std::uint64_t totalSec = std::max<std::uint64_t>(1, (ms + 500) / 1000);
            const std::uint64_t hours = totalSec / 3600;
            const std::uint64_t mins = (totalSec % 3600) / 60;
            const std::uint64_t secs = totalSec % 60;
            if (hours > 0)
            {
                return QStringLiteral("%1:%2:%3")
                    .arg(hours)
                    .arg(mins, 2, 10, QLatin1Char('0'))
                    .arg(secs, 2, 10, QLatin1Char('0'));
            }
            return QStringLiteral("%1:%2").arg(mins).arg(secs, 2, 10, QLatin1Char('0'));
        }

        QString buildGridItemText(const Sound &sound, const std::string &hk)
        {
            const bool isTrimmed = sound.startMs.has_value() || sound.endMs.has_value();
            QString text = (sound.isFavorite ? QStringLiteral("★ ") : QString()) + QString::fromStdString(sound.name);
            if (isTrimmed)
            {
                text += QStringLiteral(" ✂");
            }

            QStringList meta;
            if (const auto effMs = effectiveSoundDurationMs(sound))
            {
                meta << formatDurationLabel(*effMs);
            }
            if (!hk.empty())
            {
                meta << (QStringLiteral("[") + QString::fromStdString(hk) + QLatin1Char(']'));
            }
            if (!meta.isEmpty())
            {
                text += QLatin1Char('\n') + meta.join(QStringLiteral(" · "));
            }
            if (sound.localVolume || sound.remoteVolume)
            {
                text += QStringLiteral("\n(%1%/%2%)")
                            .arg(sound.localVolume.value_or(Globals::gSettings.localVolume))
                            .arg(sound.remoteVolume.value_or(Globals::gSettings.remoteVolume));
            }
            return text;
        }

        QString buildSoundTooltip(const Sound &sound, const std::string &hk)
        {
            QStringList tips;
            tips << QString::fromStdString(sound.name);
            if (const auto effMs = effectiveSoundDurationMs(sound))
            {
                tips << QObject::tr("Duration: %1").arg(formatDurationLabel(*effMs));
            }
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
            tips << QObject::tr("Tip: Hold & drag to reorder · Middle-click or Shift+Click to preview");
            return tips.join(QLatin1Char('\n'));
        }

        class ReorderableTreeWidget : public QTreeWidget
        {
            std::function<bool()> canReorderFn;
            std::function<void(const std::vector<std::uint32_t> &)> reorderedFn;
            std::function<void(const QList<QUrl> &)> urlDropFn;
            bool internalDropCompleted = false;

          public:
            ReorderableTreeWidget(std::function<bool()> canReorder,
                                  std::function<void(const std::vector<std::uint32_t> &)> onReordered,
                                  std::function<void(const QList<QUrl> &)> onUrlDrop, QWidget *parent = nullptr)
                : QTreeWidget(parent), canReorderFn(std::move(canReorder)), reorderedFn(std::move(onReordered)),
                  urlDropFn(std::move(onUrlDrop))
            {
                setDragEnabled(true);
                setAcceptDrops(true);
                setDropIndicatorShown(true);
                setDragDropMode(QAbstractItemView::DragDrop);
                setDefaultDropAction(Qt::MoveAction);
                setDragDropOverwriteMode(false);
                invisibleRootItem()->setFlags(invisibleRootItem()->flags() | Qt::ItemIsDropEnabled);
            }

          protected:
            void startDrag(Qt::DropActions supportedActions) override
            {
                internalDropCompleted = false;
                QPointer<ReorderableTreeWidget> self(this);
                QTreeWidget::startDrag(supportedActions);
                if (!self)
                {
                    return;
                }
                if (internalDropCompleted && reorderedFn)
                {
                    std::vector<std::uint32_t> orderedIds;
                    orderedIds.reserve(static_cast<std::size_t>(topLevelItemCount()));
                    for (int i = 0; i < topLevelItemCount(); ++i)
                    {
                        orderedIds.push_back(topLevelItem(i)->data(0, Qt::UserRole).toUInt());
                    }
                    reorderedFn(orderedIds);
                }
                internalDropCompleted = false;
            }

            void dragEnterEvent(QDragEnterEvent *event) override
            {
                if (event->source() == this)
                {
                    if (canReorderFn && canReorderFn())
                    {
                        QTreeWidget::dragEnterEvent(event);
                    }
                    else
                    {
                        event->ignore();
                    }
                    return;
                }
                if (event->mimeData() && event->mimeData()->hasUrls() &&
                    hasDroppableAudioUrl(event->mimeData()->urls()))
                {
                    event->acceptProposedAction();
                    return;
                }
                event->ignore();
            }

            void dragMoveEvent(QDragMoveEvent *event) override
            {
                if (event->source() == this)
                {
                    if (canReorderFn && canReorderFn())
                    {
                        QTreeWidget::dragMoveEvent(event);
                    }
                    else
                    {
                        event->ignore();
                    }
                    return;
                }
                if (event->mimeData() && event->mimeData()->hasUrls())
                {
                    event->acceptProposedAction();
                    return;
                }
                event->ignore();
            }

            void dropEvent(QDropEvent *event) override
            {
                if (event->source() == this)
                {
                    if (!canReorderFn || !canReorderFn())
                    {
                        event->ignore();
                        return;
                    }
                    event->setDropAction(Qt::MoveAction);
                    QTreeWidget::dropEvent(event);
                    if (event->isAccepted())
                    {
                        event->setDropAction(Qt::MoveAction);
                    }
                    internalDropCompleted = event->isAccepted();
                    return;
                }
                if (event->mimeData() && event->mimeData()->hasUrls() && urlDropFn)
                {
                    urlDropFn(event->mimeData()->urls());
                    event->acceptProposedAction();
                }
            }
        };

        class ReorderableListWidget : public QListWidget
        {
            std::function<bool()> canReorderFn;
            std::function<void(const std::vector<std::uint32_t> &)> reorderedFn;
            std::function<void(const QList<QUrl> &)> urlDropFn;
            int dragSourceRow = -1;

          public:
            ReorderableListWidget(std::function<bool()> canReorder,
                                  std::function<void(const std::vector<std::uint32_t> &)> onReordered,
                                  std::function<void(const QList<QUrl> &)> onUrlDrop, QWidget *parent = nullptr)
                : QListWidget(parent), canReorderFn(std::move(canReorder)), reorderedFn(std::move(onReordered)),
                  urlDropFn(std::move(onUrlDrop))
            {
                setViewMode(QListView::IconMode);
                setResizeMode(QListView::Adjust);
                setMovement(QListView::Snap);
                setWrapping(true);
                setWordWrap(true);
                setSpacing(6);
                setDragEnabled(true);
                setAcceptDrops(true);
                setDropIndicatorShown(true);
                setDragDropMode(QAbstractItemView::DragDrop);
                setDefaultDropAction(Qt::MoveAction);
            }

          protected:
            void startDrag(Qt::DropActions /*supportedActions*/) override
            {
                QListWidgetItem *item = currentItem();
                if (!item && !selectedItems().isEmpty())
                {
                    item = selectedItems().front();
                }
                if (!item)
                {
                    return;
                }

                QMimeData *md = mimeData({item});
                if (!md)
                {
                    return;
                }

                dragSourceRow = row(item);
                auto *drag = new QDrag(this);
                drag->setMimeData(md);
                const QRect itemRect = visualItemRect(item).intersected(viewport()->rect());
                if (itemRect.isValid())
                {
                    drag->setPixmap(viewport()->grab(itemRect));
                }

                QPointer<ReorderableListWidget> self(this);
                drag->exec(Qt::MoveAction);
                if (self)
                {
                    self->dragSourceRow = -1;
                }
            }

            void dragEnterEvent(QDragEnterEvent *event) override
            {
                if (event->source() == this)
                {
                    if (canReorderFn && canReorderFn())
                    {
                        event->setDropAction(Qt::MoveAction);
                        event->accept();
                    }
                    else
                    {
                        event->ignore();
                    }
                    return;
                }
                if (event->mimeData() && event->mimeData()->hasUrls() &&
                    hasDroppableAudioUrl(event->mimeData()->urls()))
                {
                    event->acceptProposedAction();
                    return;
                }
                event->ignore();
            }

            void dragMoveEvent(QDragMoveEvent *event) override
            {
                if (event->source() == this)
                {
                    if (canReorderFn && canReorderFn())
                    {
                        event->setDropAction(Qt::MoveAction);
                        event->accept();
                    }
                    else
                    {
                        event->ignore();
                    }
                    return;
                }
                if (event->mimeData() && event->mimeData()->hasUrls())
                {
                    event->acceptProposedAction();
                    return;
                }
                event->ignore();
            }

            void dropEvent(QDropEvent *event) override
            {
                if (event->source() == this)
                {
                    if (!canReorderFn || !canReorderFn() || count() <= 1)
                    {
                        event->ignore();
                        return;
                    }
                    int fromRow = dragSourceRow;
                    if (fromRow < 0 || fromRow >= count())
                    {
                        fromRow = currentRow();
                    }
                    if (fromRow < 0 || fromRow >= count())
                    {
                        event->ignore();
                        return;
                    }

                    const QPoint pos = event->position().toPoint();
                    int insertIdx = count() - 1;
                    if (QListWidgetItem *target = itemAt(pos))
                    {
                        const int targetRow = row(target);
                        const QRect itemRect = visualItemRect(target);
                        const bool dropAfter = pos.x() > itemRect.center().x();
                        insertIdx = targetRow + (dropAfter ? 1 : 0);
                        if (fromRow < insertIdx)
                        {
                            --insertIdx;
                        }
                        insertIdx = std::clamp(insertIdx, 0, count() - 1);
                    }

                    if (insertIdx != fromRow)
                    {
                        QListWidgetItem *moved = takeItem(fromRow);
                        insertItem(insertIdx, moved);
                        setCurrentItem(moved);
                        doItemsLayout();

                        if (reorderedFn)
                        {
                            std::vector<std::uint32_t> orderedIds;
                            orderedIds.reserve(static_cast<std::size_t>(count()));
                            for (int i = 0; i < count(); ++i)
                            {
                                orderedIds.push_back(item(i)->data(Qt::UserRole).toUInt());
                            }
                            reorderedFn(orderedIds);
                        }
                    }

                    event->setDropAction(Qt::MoveAction);
                    event->accept();
                    return;
                }
                if (event->mimeData() && event->mimeData()->hasUrls() && urlDropFn)
                {
                    urlDropFn(event->mimeData()->urls());
                    event->acceptProposedAction();
                }
            }
        };

        class SounduxMainWindow : public QMainWindow
        {
            std::function<bool()> closeHandler;
            std::function<void(int, int)> resizeHandler;
            std::function<void(bool)> visibilityHandler;
            std::function<void(const QList<QUrl> &)> dropHandler;
            std::function<void()> paletteHandler;

          public:
            SounduxMainWindow(std::function<bool()> onClose, std::function<void(int, int)> onResize,
                              std::function<void(bool)> onVisibility,
                              std::function<void(const QList<QUrl> &)> onDrop,
                              std::function<void()> onPaletteChanged)
                : closeHandler(std::move(onClose)), resizeHandler(std::move(onResize)),
                  visibilityHandler(std::move(onVisibility)), dropHandler(std::move(onDrop)),
                  paletteHandler(std::move(onPaletteChanged))
            {
                setAcceptDrops(true);
            }

          protected:
            void changeEvent(QEvent *event) override
            {
                QMainWindow::changeEvent(event);
                if ((event->type() == QEvent::PaletteChange ||
                     event->type() == QEvent::ApplicationPaletteChange) &&
                    paletteHandler)
                {
                    paletteHandler();
                }
            }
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

                if (hasDroppableAudioUrl(event->mimeData()->urls()))
                {
                    event->acceptProposedAction();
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

        class StayOpenMenu : public QMenu
        {
          public:
            using QMenu::QMenu;

          protected:
            void mouseReleaseEvent(QMouseEvent *event) override
            {
                if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()))
                {
                    if (QAction *act = activeAction(); act && act->isEnabled() && act->isCheckable())
                    {
                        act->trigger();
                        event->accept();
                        return;
                    }
                }
                QMenu::mouseReleaseEvent(event);
            }

            void keyPressEvent(QKeyEvent *event) override
            {
                if (event->key() == Qt::Key_Space || event->key() == Qt::Key_Return ||
                    event->key() == Qt::Key_Enter)
                {
                    if (QAction *act = activeAction(); act && act->isEnabled() && act->isCheckable())
                    {
                        act->trigger();
                        event->accept();
                        return;
                    }
                }
                QMenu::keyPressEvent(event);
            }
        };

        QIcon makeLinkIcon(const QColor &color)
        {
            QPixmap pm(32, 32);
            pm.fill(Qt::transparent);
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(color, 2.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.translate(16.0, 16.0);
            p.rotate(-45.0);
            p.drawRoundedRect(QRectF(-11.0, -4.5, 11.0, 9.0), 4.5, 4.5);
            p.drawRoundedRect(QRectF(0.0, -4.5, 11.0, 9.0), 4.5, 4.5);
            return QIcon(pm);
        }

        QIcon makeMutedMicIcon(const QColor &color)
        {
            QPixmap pm(32, 32);
            pm.fill(Qt::transparent);
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(color, 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawRoundedRect(QRectF(12.0, 4.0, 8.0, 13.0), 4.0, 4.0);
            p.drawArc(QRectF(8.5, 9.0, 15.0, 12.0), 180 * 16, 180 * 16);
            p.drawLine(QPointF(16.0, 21.0), QPointF(16.0, 27.0));
            p.drawLine(QPointF(11.0, 27.0), QPointF(21.0, 27.0));
            p.setPen(QPen(QColor(QStringLiteral("#da4453")), 2.8, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(6.0, 26.0), QPointF(26.0, 6.0));
            return QIcon(pm);
        }

        QIcon makePadGridIcon(const QColor &color)
        {
            QPixmap pm(32, 32);
            pm.fill(Qt::transparent);
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            for (int r = 0; r < 3; ++r)
            {
                for (int c = 0; c < 3; ++c)
                {
                    p.drawRoundedRect(QRectF(5.0 + c * 8.0, 5.0 + r * 8.0, 6.0, 6.0), 1.5, 1.5);
                }
            }
            return QIcon(pm);
        }

        class VolumeSlider : public QSlider
        {
            bool dragging = false;

            int valueForX(double x) const
            {
                constexpr double margin = 7.0;
                const double span = std::max(1.0, static_cast<double>(width()) - 2.0 * margin);
                const double norm = std::clamp((x - margin) / span, 0.0, 1.0);
                return minimum() +
                       static_cast<int>(std::lround(norm * static_cast<double>(maximum() - minimum())));
            }

          public:
            using QSlider::QSlider;

          protected:
            void mousePressEvent(QMouseEvent *event) override
            {
                if (event->button() == Qt::LeftButton)
                {
                    dragging = true;
                    setSliderDown(true);
                    setValue(valueForX(event->position().x()));
                    event->accept();
                    return;
                }
                QSlider::mousePressEvent(event);
            }

            void mouseMoveEvent(QMouseEvent *event) override
            {
                if (dragging && (event->buttons() & Qt::LeftButton))
                {
                    setValue(valueForX(event->position().x()));
                    event->accept();
                    return;
                }
                QSlider::mouseMoveEvent(event);
            }

            void mouseReleaseEvent(QMouseEvent *event) override
            {
                if (dragging && event->button() == Qt::LeftButton)
                {
                    dragging = false;
                    setSliderDown(false);
                    setValue(valueForX(event->position().x()));
                    event->accept();
                    return;
                }
                QSlider::mouseReleaseEvent(event);
            }
        };
    } // namespace

    QtWindow::QtWindow() = default;

    QtWindow::~QtWindow()
    {
        {
            std::lock_guard<std::mutex> lock(appMutex);
            shuttingDown = true;
            if (aliveToken)
            {
                aliveToken->store(false);
            }
        }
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
        QGuiApplication::setApplicationName(QStringLiteral("Cuewire"));
        QGuiApplication::setApplicationDisplayName(QStringLiteral("Cuewire"));
        QGuiApplication::setApplicationVersion(QStringLiteral(SOUNDUX_VERSION));
        QGuiApplication::setDesktopFileName(QStringLiteral("cuewire"));
        app->setWindowIcon(loadAppIcon());

        applyTheme();
        buildUi();
        setupTray();

        appKeyFilter = new AppKeyFilter(
            mainWindow.get(),
            [this] {
                toggleSoundPlayback();
                for (const auto &ps : Globals::gAudio.getPlayingSounds())
                {
                    if (!isGroupedRemoteSound(ps.id))
                    {
                        updatePlayingRowProgress(ps);
                    }
                }
                updateLiveAndPlaybackControls();
                updateMixerStyles();
            },
            app.get());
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
        bool isDark = QApplication::palette().color(QPalette::Window).lightness() < 128;
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        if (auto *hints = QGuiApplication::styleHints())
        {
            switch (Globals::gSettings.theme)
            {
                case Enums::Theme::Dark:
                    hints->setColorScheme(Qt::ColorScheme::Dark);
                    isDark = true;
                    break;
                case Enums::Theme::Light:
                    hints->setColorScheme(Qt::ColorScheme::Light);
                    isDark = false;
                    break;
                case Enums::Theme::System:
                default:
                    hints->unsetColorScheme();
                    if (hints->colorScheme() == Qt::ColorScheme::Dark)
                    {
                        isDark = true;
                    }
                    else if (hints->colorScheme() == Qt::ColorScheme::Light)
                    {
                        isDark = false;
                    }
                    break;
            }
        }
#endif
        const QString preferredIcons = isDark ? QStringLiteral("breeze-dark") : QStringLiteral("breeze");
        if (QDir(QStringLiteral("/usr/share/icons/") + preferredIcons).exists())
        {
            QIcon::setThemeName(preferredIcons);
            if (QDir(QStringLiteral("/usr/share/icons/breeze")).exists())
            {
                QIcon::setFallbackThemeName(QStringLiteral("breeze"));
            }
        }
        updateMixerStyles();
        if (mainWindow)
        {
            QTimer::singleShot(0, mainWindow.get(), [this] {
                if (!shuttingDown)
                {
                    updateMixerStyles();
                    if (mainWindow)
                    {
                        for (auto *btn : mainWindow->findChildren<QAbstractButton *>())
                        {
                            const QString name = btn->icon().name();
                            if (!name.isEmpty())
                            {
                                btn->setIcon(QIcon::fromTheme(name));
                            }
                        }
                        for (auto *act : mainWindow->findChildren<QAction *>())
                        {
                            const QString name = act->icon().name();
                            if (!name.isEmpty())
                            {
                                act->setIcon(QIcon::fromTheme(name));
                            }
                        }
                    }
                }
            });
        }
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
                if (!Globals::gData.isOnFavorites && !Globals::gData.getTabs().empty())
                {
                    if (auto tab = Globals::gData.getTab(Globals::gSettings.selectedTab))
                    {
                        QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(tab->path)));
                    }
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
            themeOrStandardIcon(QStringLiteral("media-record"), QStyle::SP_MediaPlay, mainWindow.get()),
            QObject::tr("&Audio Recorder..."), [this] { openRecorderDialog(); });
        toolsMenu->addAction(QObject::tr("&Hotkey Overview..."), QKeySequence(QStringLiteral("Ctrl+K")),
                             [this] { openHotkeyOverview(); });
        toolsMenu->addAction(
            themeOrStandardIcon(QStringLiteral("download"), QStyle::SP_ArrowDown, mainWindow.get()),
            QObject::tr("&Downloader (yt-dlp)..."), [this] {
                if (!downloaderDialog)
                {
                    downloaderDialog = new DownloaderDialog(this, mainWindow.get());
                }
                downloaderDialog->refreshTargetTab();
                downloaderDialog->show();
                downloaderDialog->raise();
                downloaderDialog->activateWindow();
            });

        auto *helpMenu = mb->addMenu(QObject::tr("&Help"));
        helpMenu->addAction(QObject::tr("Releases Page"), [] {
            QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/7pxvr/Cuewire/releases")));
        });
        helpMenu->addAction(QObject::tr("About && Cuewire Info..."), [this] {
            if (!settingsDialog)
            {
                settingsDialog = new SettingsDialog(this, trayAvailable, mainWindow.get());
            }
            settingsDialog->refreshValues();
            settingsDialog->selectTab(3);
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
                    trayShowHideAction->setText(visible ? QObject::tr("Hide Cuewire") : QObject::tr("Show Cuewire"));
                }
            },
            [this](const QList<QUrl> &urls) { handleDroppedUrls(urls); },
            [this] { updateMixerStyles(); });

        mainWindow->setWindowTitle(QStringLiteral("Cuewire"));
        mainWindow->setWindowIcon(loadAppIcon());
        mainWindow->setMinimumSize(680, 460);
        mainWindow->resize(std::max(720, Globals::gData.width), std::max(480, Globals::gData.height));

        buildMenuBar();

        // ---- Toolbar ----
        auto *toolbar = mainWindow->addToolBar(QObject::tr("Main"));
        toolbar->setMovable(false);
        toolbar->setFloatable(false);
        toolbar->setToolButtonStyle(Qt::ToolButtonIconOnly);
        toolbar->setIconSize(QSize(18, 18));

        searchEdit = new QLineEdit(toolbar);
        searchEdit->setPlaceholderText(QObject::tr("Search sounds... (Ctrl+F)"));
        searchEdit->setClearButtonEnabled(true);
        searchEdit->setMinimumWidth(130);
        searchEdit->setMaximumWidth(260);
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
        sequenceModeCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
        sequenceModeCombo->setToolTip(QObject::tr("Playback sequence mode"));
        toolbar->addWidget(sequenceModeCombo);

        sortModeCombo = new QComboBox(toolbar);
        sortModeCombo->addItems({QObject::tr("Newest"), QObject::tr("Oldest"), QObject::tr("A → Z"),
                                 QObject::tr("Z → A"), QObject::tr("Custom")});
        sortModeCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
        sortModeCombo->setToolTip(QObject::tr("Sort sounds"));
        toolbar->addWidget(sortModeCombo);

        auto *viewGroup = new QButtonGroup(toolbar);
        viewGroup->setExclusive(true);

        auto makeViewBtn = [&](int id, const QString &iconName, QStyle::StandardPixmap fallback,
                               const QString &tip) {
            auto *btn = new QToolButton(toolbar);
            btn->setCheckable(true);
            btn->setAutoRaise(true);
            btn->setIcon(themeOrStandardIcon(iconName, fallback, toolbar));
            btn->setIconSize(QSize(16, 16));
            btn->setToolTip(tip);
            viewGroup->addButton(btn, id);
            toolbar->addWidget(btn);
            return btn;
        };

        viewListBtn = makeViewBtn(static_cast<int>(Enums::ViewMode::List), QStringLiteral("view-list-details"),
                                  QStyle::SP_FileDialogDetailedView, QObject::tr("List view"));
        viewGridBtn = makeViewBtn(static_cast<int>(Enums::ViewMode::Grid), QStringLiteral("view-list-icons"),
                                  QStyle::SP_FileDialogListView, QObject::tr("Grid view"));
        viewPadBtn = new QToolButton(toolbar);
        viewPadBtn->setCheckable(true);
        viewPadBtn->setAutoRaise(true);
        {
            QIcon padIcon = loadBreezeIcon(QStringLiteral("view-grid"));
            if (padIcon.isNull())
            {
                padIcon = QIcon::fromTheme(QStringLiteral("view-grid"));
            }
            if (padIcon.isNull())
            {
                padIcon = makePadGridIcon(toolbar->palette().color(QPalette::WindowText));
            }
            viewPadBtn->setIcon(padIcon);
        }
        viewPadBtn->setIconSize(QSize(16, 16));
        viewPadBtn->setToolTip(QObject::tr("Launchpad view"));
        viewGroup->addButton(viewPadBtn, static_cast<int>(Enums::ViewMode::EmulatedLaunchpad));
        toolbar->addWidget(viewPadBtn);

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
        passthroughAct->setToolTip(QObject::tr("App Passthrough (Ctrl+G)"));
        auto *downloadAct =
            toolbar->addAction(themeOrStandardIcon(QStringLiteral("download"), QStyle::SP_ArrowDown, mainWindow.get()),
                               QObject::tr("Download"));
        downloadAct->setToolTip(QObject::tr("Download audio (yt-dlp)"));
        auto *settingsAct = toolbar->addAction(
            themeOrStandardIcon(QStringLiteral("configure"), QStyle::SP_FileDialogDetailedView, mainWindow.get()),
            QObject::tr("Settings"));
        settingsAct->setToolTip(QObject::tr("Preferences"));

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
            downloaderDialog->refreshTargetTab();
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
            QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/7pxvr/Cuewire/releases")));
        });
        QObject::connect(updDismiss, &QToolButton::clicked, updateBanner, &QWidget::hide);

        // PulseAudio switch-on-connect banner
        switchOnConnectBanner = new QFrame(central);
        switchOnConnectBanner->setFrameShape(QFrame::StyledPanel);
        switchOnConnectBanner->setVisible(false);
        auto *socLayout = new QHBoxLayout(switchOnConnectBanner);
        socLayout->setContentsMargins(8, 4, 8, 4);
        auto *socLabel = new QLabel(
            QObject::tr("PulseAudio module-switch-on-connect is loaded and may interfere with Cuewire routing."),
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
        tabBar->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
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

        auto canReorderSounds = [this]() -> bool {
            return !Globals::gData.isOnFavorites && !Globals::gData.getTabs().empty() &&
                   searchEdit && searchEdit->text().trimmed().isEmpty();
        };
        auto onSoundsReordered = [this](const std::vector<std::uint32_t> &orderedIds) {
            if (Globals::gData.isOnFavorites || Globals::gData.getTabs().empty())
            {
                return;
            }
            reorderTabSounds(Globals::gSettings.selectedTab, orderedIds);
            if (sortModeCombo)
            {
                const bool old = sortModeCombo->blockSignals(true);
                sortModeCombo->setCurrentIndex(4);
                sortModeCombo->blockSignals(old);
            }
            updateSoundPlayingIndicators();
        };
        auto onViewUrlDrop = [this](const QList<QUrl> &urls) { handleDroppedUrls(urls); };

        // List View (ReorderableTreeWidget)
        listTree = new ReorderableTreeWidget(canReorderSounds, onSoundsReordered, onViewUrlDrop, viewStack);
        listTree->setColumnCount(5);
        listTree->setHeaderLabels({QObject::tr("Sound"), QObject::tr("Duration"), QObject::tr("Hotkey"),
                                   QObject::tr("Volume"), QStringLiteral("★")});
        listTree->setRootIsDecorated(false);
        listTree->setAlternatingRowColors(true);
        listTree->setSelectionMode(QAbstractItemView::SingleSelection);
        listTree->setUniformRowHeights(true);
        listTree->setContextMenuPolicy(Qt::CustomContextMenu);
        listTree->header()->setStretchLastSection(false);
        listTree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        listTree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        listTree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        listTree->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
        listTree->header()->setSectionResizeMode(4, QHeaderView::Fixed);
        listTree->header()->resizeSection(4, 34);
        viewStack->addWidget(listTree);

        // Grid / Launchpad View (ReorderableListWidget)
        gridList = new ReorderableListWidget(canReorderSounds, onSoundsReordered, onViewUrlDrop, viewStack);
        gridList->setSelectionMode(QAbstractItemView::SingleSelection);
        gridList->setContextMenuPolicy(Qt::CustomContextMenu);
        gridList->setStyleSheet(QStringLiteral(
            "QListWidget { outline: 0; padding: 4px; }"
            "QListWidget::item { background: palette(alternate-base); border: 1px solid palette(mid); "
            "border-radius: 6px; padding: 6px; }"
            "QListWidget::item:hover { border-color: palette(highlight); }"
            "QListWidget::item:selected { background: palette(highlight); color: palette(highlighted-text); "
            "border-color: palette(highlight); }"));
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

        // ---- Bottom Deck (Column 1: Routing | Column 2: Stacked Mixer | Column 3: Transport) ----
        auto *bottomFrame = new QFrame(central);
        bottomFrame->setFrameShape(QFrame::StyledPanel);
        auto *bottomLayout = new QHBoxLayout(bottomFrame);
        bottomLayout->setContentsMargins(10, 8, 10, 8);
        bottomLayout->setSpacing(10);

        // Column 1: Routing (Output Picker + Refresh over Route Mode)
        auto *leftGrid = new QGridLayout();
        leftGrid->setContentsMargins(0, 0, 0, 0);
        leftGrid->setHorizontalSpacing(6);
        leftGrid->setVerticalSpacing(6);

        outputsHeaderLabel = new QLabel(QObject::tr("Output:"), bottomFrame);
        leftGrid->addWidget(outputsHeaderLabel, 0, 0);

        outputTargetBtn = new QPushButton(QObject::tr("Default Mic (All Apps)"), bottomFrame);
        outputTargetBtn->setIcon(
            themeOrStandardIcon(QStringLiteral("audio-input-microphone"), QStyle::SP_MediaVolume, bottomFrame));
        outputTargetBtn->setIconSize(QSize(16, 16));
        outputTargetBtn->setMinimumWidth(160);
        outputTargetBtn->setMaximumWidth(215);
        outputTargetBtn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        outputTargetBtn->setToolTip(QObject::tr("Select Default Mic or specific recording applications"));
        outputTargetMenu = new StayOpenMenu(outputTargetBtn);
        outputTargetBtn->setMenu(outputTargetMenu);
        QObject::connect(outputTargetMenu, &QMenu::aboutToShow, mainWindow.get(),
                         [this] { refreshAudioApps(true); });
        leftGrid->addWidget(outputTargetBtn, 0, 1);

        auto *refreshOutputsBtn = new QToolButton(bottomFrame);
        refreshOutputsBtn->setIcon(
            themeOrStandardIcon(QStringLiteral("view-refresh"), QStyle::SP_BrowserReload, bottomFrame));
        refreshOutputsBtn->setToolTip(QObject::tr("Refresh audio applications"));
        refreshOutputsBtn->setAutoRaise(true);
        refreshOutputsBtn->setIconSize(QSize(16, 16));
        leftGrid->addWidget(refreshOutputsBtn, 0, 2);

        leftGrid->addWidget(new QLabel(QObject::tr("Route:"), bottomFrame), 1, 0);

        routingModeCombo = new QComboBox(bottomFrame);
        routingModeCombo->addItems(
            {QObject::tr("Speakers + Mic"), QObject::tr("Speakers Only"), QObject::tr("Mic Only")});
        routingModeCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
        routingModeCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        routingModeCombo->setMinimumWidth(routingModeCombo->sizeHint().width());
        routingModeCombo->setToolTip(QObject::tr("Where sounds are routed (Shift+Click or Middle-Click previews locally)"));
        leftGrid->addWidget(routingModeCombo, 1, 1, 1, 2);

        bottomLayout->addLayout(leftGrid);

        auto *colDivider1 = new QFrame(bottomFrame);
        colDivider1->setFrameShape(QFrame::VLine);
        colDivider1->setFrameShadow(QFrame::Sunken);
        bottomLayout->addWidget(colDivider1);

        // Column 2: Stacked Mixer (Local over Remote + spanning Link toggle)
        auto *mixerGrid = new QGridLayout();
        mixerGrid->setContentsMargins(0, 0, 0, 0);
        mixerGrid->setHorizontalSpacing(6);
        mixerGrid->setVerticalSpacing(6);
        mixerGrid->setColumnStretch(1, 1);

        localMuteBtn = new QToolButton(bottomFrame);
        localMuteBtn->setText(QObject::tr("Local:"));
        localMuteBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        localMuteBtn->setCheckable(true);
        localMuteBtn->setAutoRaise(true);
        localMuteBtn->setCursor(Qt::PointingHandCursor);
        localMuteBtn->setToolTip(QObject::tr("Click to mute/unmute local playback"));
        localVolSlider = new VolumeSlider(Qt::Horizontal, bottomFrame);
        localVolSlider->setRange(0, 100);
        localVolSlider->setMinimumWidth(75);
        localVolSlider->setCursor(Qt::PointingHandCursor);
        localVolLabel = new QLabel(QStringLiteral("50%"), bottomFrame);
        localVolLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        localVolLabel->setMinimumWidth(36);

        remoteMuteBtn = new QToolButton(bottomFrame);
        remoteMuteBtn->setText(QObject::tr("Remote:"));
        remoteMuteBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        remoteMuteBtn->setCheckable(true);
        remoteMuteBtn->setAutoRaise(true);
        remoteMuteBtn->setCursor(Qt::PointingHandCursor);
        remoteMuteBtn->setToolTip(QObject::tr("Click to mute/unmute remote (call) playback"));
        remoteVolSlider = new VolumeSlider(Qt::Horizontal, bottomFrame);
        remoteVolSlider->setRange(0, 100);
        remoteVolSlider->setMinimumWidth(75);
        remoteVolSlider->setCursor(Qt::PointingHandCursor);
        remoteVolLabel = new QLabel(QStringLiteral("100%"), bottomFrame);
        remoteVolLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        remoteVolLabel->setMinimumWidth(36);

        const int muteBtnW =
            std::max(92, std::max(localMuteBtn->sizeHint().width(), remoteMuteBtn->sizeHint().width()) + 14);
        localMuteBtn->setFixedWidth(muteBtnW);
        remoteMuteBtn->setFixedWidth(muteBtnW);

        syncVolBtn = new QToolButton(bottomFrame);
        syncVolBtn->setCheckable(true);
        syncVolBtn->setAutoRaise(true);
        syncVolBtn->setIconSize(QSize(16, 16));
        syncVolBtn->setFixedWidth(30);
        syncVolBtn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
        syncVolBtn->setCursor(Qt::PointingHandCursor);
        syncVolBtn->setToolTip(QObject::tr("Sync local and remote volumes"));

        mixerGrid->addWidget(localMuteBtn, 0, 0);
        mixerGrid->addWidget(localVolSlider, 0, 1);
        mixerGrid->addWidget(localVolLabel, 0, 2);
        mixerGrid->addWidget(remoteMuteBtn, 1, 0);
        mixerGrid->addWidget(remoteVolSlider, 1, 1);
        mixerGrid->addWidget(remoteVolLabel, 1, 2);
        mixerGrid->addWidget(syncVolBtn, 0, 3, 2, 1);

        bottomLayout->addLayout(mixerGrid, 1);

        auto *colDivider2 = new QFrame(bottomFrame);
        colDivider2->setFrameShape(QFrame::VLine);
        colDivider2->setFrameShadow(QFrame::Sunken);
        bottomLayout->addWidget(colDivider2);

        // Column 3: Compact Icon-Above-Text Transport Tiles
        auto *transportRow = new QHBoxLayout();
        transportRow->setContentsMargins(0, 0, 0, 0);
        transportRow->setSpacing(6);

        pauseAllBtn = new QToolButton(bottomFrame);
        pauseAllBtn->setText(QObject::tr("Pause"));
        pauseAllBtn->setIcon(
            themeOrStandardIcon(QStringLiteral("media-playback-pause"), QStyle::SP_MediaPause, bottomFrame));
        pauseAllBtn->setIconSize(QSize(18, 18));
        pauseAllBtn->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        pauseAllBtn->setFixedSize(52, 52);
        pauseAllBtn->setEnabled(false);
        pauseAllBtn->setToolTip(QObject::tr("Pause / resume all playing sounds (Space)"));
        transportRow->addWidget(pauseAllBtn);

        stopAllBtn = new QToolButton(bottomFrame);
        stopAllBtn->setText(QObject::tr("Stop"));
        stopAllBtn->setIcon(
            themeOrStandardIcon(QStringLiteral("media-playback-stop"), QStyle::SP_MediaStop, bottomFrame));
        stopAllBtn->setIconSize(QSize(18, 18));
        stopAllBtn->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        stopAllBtn->setFixedSize(52, 52);
        stopAllBtn->setEnabled(false);
        stopAllBtn->setToolTip(QObject::tr("Stop all playing sounds"));
        transportRow->addWidget(stopAllBtn);

        bottomLayout->addLayout(transportRow);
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

        // ---- Signal Wiring ----
        QObject::connect(searchEdit, &QLineEdit::textChanged, mainWindow.get(), [this] { rebuildSounds(); });
        QObject::connect(searchAllTabsBtn, &QToolButton::toggled, mainWindow.get(), [this] { rebuildSounds(); });

        QObject::connect(sequenceModeCombo, qOverload<int>(&QComboBox::activated), mainWindow.get(), [this](int idx) {
            auto next = Globals::gSettings;
            next.sequenceMode = static_cast<Enums::SequenceMode>(idx);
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
        QObject::connect(pauseAllBtn, &QToolButton::clicked, mainWindow.get(), [this] {
            toggleSoundPlayback();
            for (const auto &ps : Globals::gAudio.getPlayingSounds())
            {
                if (!isGroupedRemoteSound(ps.id))
                {
                    updatePlayingRowProgress(ps);
                }
            }
            updateLiveAndPlaybackControls();
            updateMixerStyles();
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

        auto *searchEscShortcut =
            new QShortcut(QKeySequence(Qt::Key_Escape), searchEdit, nullptr, nullptr, Qt::WidgetShortcut);
        QObject::connect(searchEscShortcut, &QShortcut::activated, searchEdit, [this] {
            if (!searchEdit->text().isEmpty())
            {
                searchEdit->clear();
            }
            if (viewStack && viewStack->currentIndex() == 1 && gridList)
            {
                gridList->setFocus();
            }
            else if (listTree)
            {
                listTree->setFocus();
            }
        });

        QObject::connect(viewGroup, &QButtonGroup::idClicked, mainWindow.get(), [this](int idx) {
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
            static constexpr Enums::SortMode mapModes[5] = {
                Enums::SortMode::ModifiedDate_Descending,
                Enums::SortMode::ModifiedDate_Ascending,
                Enums::SortMode::Alphabetical_Ascending,
                Enums::SortMode::Alphabetical_Descending,
                Enums::SortMode::Custom,
            };
            if (idx >= 0 && idx < 5)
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
                             if (column == 4)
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

        QObject::connect(syncVolBtn, &QToolButton::toggled, mainWindow.get(), [this](bool checked) {
            auto next = Globals::gSettings;
            next.syncVolumes = checked;
            if (checked)
            {
                next.remoteVolume = next.localVolume;
            }
            applySettingsFromUi(next);
        });

        QObject::connect(stopAllBtn, &QToolButton::clicked, mainWindow.get(), [this] {
            stopSounds();
            clearPlayingRows();
            syncPassthroughRows();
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
        trayShowHideAction = trayMenu->addAction(QObject::tr("Show Cuewire"), [this] {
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

        trayIcon = new QSystemTrayIcon(loadTrayIcon(), mainWindow.get());
        trayIcon->setToolTip(QStringLiteral("Cuewire"));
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
        menu.addSeparator();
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
        menu.addSeparator();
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
        row.nameLabel = new QLabel(row.container->fontMetrics().elidedText(rowTitle, Qt::ElideRight, 232), row.container);
        row.nameLabel->setMinimumWidth(140);
        row.nameLabel->setMaximumWidth(240);
        row.nameLabel->setToolTip(rowTitle);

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
        syncPassthroughRows();
    }

    void QtWindow::stopAllPassthroughFromUi()
    {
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
        syncPassthroughRows();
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
        if (rtn.autoRefreshAudioDevices != oldAutoRefresh || newSettings.audioBackend != oldBackend ||
            rtn.audioBackend != oldBackend)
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
