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

        using QtUi::isDarkUiTheme;
        using QtUi::loadBreezeIcon;
        using QtUi::themeOrStandardIcon;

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
            QMimeData *mimeData(const QList<QTreeWidgetItem *> &items) const override
            {
                QMimeData *md = QTreeWidget::mimeData(items);
                if (!md)
                {
                    md = new QMimeData();
                }
                std::vector<std::uint32_t> ids;
                ids.reserve(static_cast<std::size_t>(items.size()));
                for (QTreeWidgetItem *it : items)
                {
                    if (it)
                    {
                        ids.push_back(it->data(0, Qt::UserRole).toUInt());
                    }
                }
                if (!ids.empty())
                {
                    md->setData(QLatin1String(kSoundIdsMime), encodeSoundIdsMime(ids));
                }
                return md;
            }

            void startDrag(Qt::DropActions /*supportedActions*/) override
            {
                internalDropCompleted = false;
                QPointer<ReorderableTreeWidget> self(this);
                QTreeWidget::startDrag(Qt::MoveAction | Qt::CopyAction);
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

                QList<QListWidgetItem *> dragItems = selectedItems();
                if (dragItems.isEmpty() || !dragItems.contains(item))
                {
                    dragItems = {item};
                }

                QMimeData *md = mimeData(dragItems);
                if (!md)
                {
                    md = new QMimeData();
                }
                std::vector<std::uint32_t> ids;
                ids.reserve(static_cast<std::size_t>(dragItems.size()));
                for (QListWidgetItem *it : dragItems)
                {
                    if (it)
                    {
                        ids.push_back(it->data(Qt::UserRole).toUInt());
                    }
                }
                if (!ids.empty())
                {
                    md->setData(QLatin1String(kSoundIdsMime), encodeSoundIdsMime(ids));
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
                drag->exec(Qt::MoveAction | Qt::CopyAction, Qt::MoveAction);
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
                    QListWidgetItem *target = itemAt(pos);
                    if (!target && count() > 0)
                    {
                        int bestDist = std::numeric_limits<int>::max();
                        for (int i = 0; i < count(); ++i)
                        {
                            QListWidgetItem *cand = item(i);
                            const QRect r = visualItemRect(cand);
                            if (!r.isValid())
                            {
                                continue;
                            }
                            const int dx = std::max({r.left() - pos.x(), 0, pos.x() - r.right()});
                            const int dy = std::max({r.top() - pos.y(), 0, pos.y() - r.bottom()});
                            const int dist = dy * 4 + dx;
                            if (dist < bestDist)
                            {
                                bestDist = dist;
                                target = cand;
                            }
                        }
                    }
                    if (target)
                    {
                        const int targetRow = row(target);
                        const QRect itemRect = visualItemRect(target);
                        const bool dropAfter =
                            (pos.y() > itemRect.bottom()) ||
                            (pos.y() >= itemRect.top() && pos.x() > itemRect.center().x());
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

        class DroppableTabBar : public QTabBar
        {
            std::function<void(const std::vector<std::uint32_t> &, int, bool)> soundDropFn;
            std::function<void(const QList<QUrl> &, int)> urlDropFn;
            int hoveredDropTab = -1;

          public:
            DroppableTabBar(std::function<void(const std::vector<std::uint32_t> &, int, bool)> onSoundDrop,
                            std::function<void(const QList<QUrl> &, int)> onUrlDrop, QWidget *parent = nullptr)
                : QTabBar(parent), soundDropFn(std::move(onSoundDrop)), urlDropFn(std::move(onUrlDrop))
            {
                setAcceptDrops(true);
            }

          protected:
            void dragEnterEvent(QDragEnterEvent *event) override { handleDrag(event); }
            void dragMoveEvent(QDragMoveEvent *event) override { handleDrag(event); }

            void dragLeaveEvent(QDragLeaveEvent *event) override
            {
                if (hoveredDropTab != -1)
                {
                    hoveredDropTab = -1;
                    update();
                }
                QTabBar::dragLeaveEvent(event);
            }

            void wheelEvent(QWheelEvent *event) override
            {
                if (count() > 1)
                {
                    const int delta = event->angleDelta().y() != 0 ? event->angleDelta().y() : event->angleDelta().x();
                    if (delta != 0)
                    {
                        const int step = delta > 0 ? -1 : 1;
                        const int next = (currentIndex() + step + count()) % count();
                        setCurrentIndex(next);
                        event->accept();
                        return;
                    }
                }
                QTabBar::wheelEvent(event);
            }

            void dropEvent(QDropEvent *event) override
            {
                const int idx = tabAt(event->position().toPoint());
                hoveredDropTab = -1;
                update();

                if (idx >= 0 && event->mimeData())
                {
                    if (event->mimeData()->hasFormat(QLatin1String(kSoundIdsMime)) && soundDropFn)
                    {
                        const auto ids = parseSoundIdsMime(event->mimeData());
                        if (!ids.empty())
                        {
                            const bool copyOnly = (event->modifiers() & Qt::ControlModifier) != 0;
                            soundDropFn(ids, idx, copyOnly);
                            // Always accept as CopyAction so source QTreeWidget never deletes rows behind our back.
                            event->setDropAction(Qt::CopyAction);
                            event->accept();
                            return;
                        }
                    }
                    else if (event->mimeData()->hasUrls() && hasDroppableAudioUrl(event->mimeData()->urls()) &&
                             urlDropFn)
                    {
                        urlDropFn(event->mimeData()->urls(), idx);
                        event->setDropAction(Qt::CopyAction);
                        event->accept();
                        return;
                    }
                }
                event->ignore();
            }

            void paintEvent(QPaintEvent *event) override
            {
                QTabBar::paintEvent(event);
                if (hoveredDropTab >= 0 && hoveredDropTab < count())
                {
                    QPainter p(this);
                    p.setRenderHint(QPainter::Antialiasing, true);
                    QColor hl = palette().color(QPalette::Highlight);
                    QColor fill = hl;
                    fill.setAlpha(45);
                    p.setBrush(fill);
                    p.setPen(QPen(hl, 2.0));
                    p.drawRoundedRect(tabRect(hoveredDropTab).adjusted(1, 1, -2, -2), 4.0, 4.0);
                }
            }

          private:
            template <typename DragEvt> void handleDrag(DragEvt *event)
            {
                const int idx = tabAt(event->position().toPoint());
                bool canAccept = false;
                if (idx >= 0 && event->mimeData())
                {
                    if (event->mimeData()->hasFormat(QLatin1String(kSoundIdsMime)))
                    {
                        const bool copyOnly = (event->modifiers() & Qt::ControlModifier) != 0;
                        event->setDropAction(copyOnly ? Qt::CopyAction : Qt::MoveAction);
                        canAccept = true;
                    }
                    else if (event->mimeData()->hasUrls() && hasDroppableAudioUrl(event->mimeData()->urls()))
                    {
                        event->setDropAction(Qt::CopyAction);
                        canAccept = true;
                    }
                }

                const int nextHover = canAccept ? idx : -1;
                if (hoveredDropTab != nextHover)
                {
                    hoveredDropTab = nextHover;
                    update();
                }

                if (canAccept)
                {
                    event->accept();
                }
                else
                {
                    event->ignore();
                }
            }
        };

        class DroppableFavoritesButton : public QToolButton
        {
            std::function<void(const std::vector<std::uint32_t> &)> soundDropFn;
            bool dropHovered = false;

          public:
            explicit DroppableFavoritesButton(std::function<void(const std::vector<std::uint32_t> &)> onSoundDrop,
                                              QWidget *parent = nullptr)
                : QToolButton(parent), soundDropFn(std::move(onSoundDrop))
            {
                setAcceptDrops(true);
            }

          protected:
            void dragEnterEvent(QDragEnterEvent *event) override
            {
                if (event->mimeData() && event->mimeData()->hasFormat(QLatin1String(kSoundIdsMime)))
                {
                    dropHovered = true;
                    update();
                    event->setDropAction(Qt::CopyAction);
                    event->accept();
                    return;
                }
                event->ignore();
            }

            void dragMoveEvent(QDragMoveEvent *event) override
            {
                if (event->mimeData() && event->mimeData()->hasFormat(QLatin1String(kSoundIdsMime)))
                {
                    event->setDropAction(Qt::CopyAction);
                    event->accept();
                    return;
                }
                event->ignore();
            }

            void dragLeaveEvent(QDragLeaveEvent *event) override
            {
                dropHovered = false;
                update();
                QToolButton::dragLeaveEvent(event);
            }

            void dropEvent(QDropEvent *event) override
            {
                dropHovered = false;
                update();
                if (event->mimeData() && event->mimeData()->hasFormat(QLatin1String(kSoundIdsMime)) && soundDropFn)
                {
                    const auto ids = parseSoundIdsMime(event->mimeData());
                    if (!ids.empty())
                    {
                        soundDropFn(ids);
                        event->setDropAction(Qt::CopyAction);
                        event->accept();
                        return;
                    }
                }
                event->ignore();
            }

            void paintEvent(QPaintEvent *event) override
            {
                QToolButton::paintEvent(event);
                if (dropHovered)
                {
                    QPainter p(this);
                    p.setRenderHint(QPainter::Antialiasing, true);
                    QColor hl = palette().color(QPalette::Highlight);
                    QColor fill = hl;
                    fill.setAlpha(45);
                    p.setBrush(fill);
                    p.setPen(QPen(hl, 2.0));
                    p.drawRoundedRect(rect().adjusted(1, 1, -2, -2), 4.0, 4.0);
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
            [this](int w, int h) {
                if (mainWindow && !mainWindow->isMaximized() && !mainWindow->isFullScreen() && w >= 400 && h >= 300)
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

        favoritesBtn = new DroppableFavoritesButton(
            [this](const std::vector<std::uint32_t> &ids) { favoriteSoundsUi(ids, true); }, central);
        favoritesBtn->setText(QObject::tr("Favorites"));
        favoritesBtn->setIcon(QIcon::fromTheme(QStringLiteral("starred")));
        favoritesBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        favoritesBtn->setCheckable(true);
        favoritesBtn->setAutoRaise(true);
        tabRow->addWidget(favoritesBtn);

        tabBar = new DroppableTabBar(
            [this](const std::vector<std::uint32_t> &ids, int tabIndex, bool copyOnly) {
                transferSoundsToTabUi(ids, static_cast<std::uint32_t>(tabIndex), copyOnly);
            },
            [this](const QList<QUrl> &urls, int tabIndex) {
                handleDroppedUrls(urls, static_cast<std::uint32_t>(tabIndex));
            },
            central);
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
        listTree->setSelectionMode(QAbstractItemView::ExtendedSelection);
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
        gridList->setSelectionMode(QAbstractItemView::ExtendedSelection);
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
        localVolSlider->setToolTip(QObject::tr("Local playback volume (middle-click to reset to 100%)"));
        localVolSlider->installEventFilter(new MiddleClickPlayFilter(
            [this](const QPoint &) {
                if (localVolSlider)
                {
                    localVolSlider->setValue(100);
                }
            },
            localVolSlider));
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
        remoteVolSlider->setToolTip(QObject::tr("Remote (call) playback volume (middle-click to reset to 100%)"));
        remoteVolSlider->installEventFilter(new MiddleClickPlayFilter(
            [this](const QPoint &) {
                if (remoteVolSlider)
                {
                    remoteVolSlider->setValue(100);
                }
            },
            remoteVolSlider));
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
            std::optional<std::uint32_t> firstId;
            if (viewStack && viewStack->currentIndex() == 1 && gridList && gridList->count() > 0)
            {
                firstId = gridList->item(0)->data(Qt::UserRole).toUInt();
            }
            else if (listTree && listTree->topLevelItemCount() > 0)
            {
                firstId = listTree->topLevelItem(0)->data(0, Qt::UserRole).toUInt();
            }
            if (firstId)
            {
                const auto modeOverride = (QApplication::keyboardModifiers() & Qt::ShiftModifier)
                                              ? std::optional<Enums::PlaybackMode>(Enums::PlaybackMode::LocalOnly)
                                              : std::nullopt;
                if (auto ps = playSound(*firstId, modeOverride))
                {
                    addOrUpdatePlayingRow(*ps);
                }
            }
        });

        auto *searchDownShortcut =
            new QShortcut(QKeySequence(Qt::Key_Down), searchEdit, nullptr, nullptr, Qt::WidgetShortcut);
        QObject::connect(searchDownShortcut, &QShortcut::activated, searchEdit, [this] {
            if (viewStack && viewStack->currentIndex() == 1 && gridList)
            {
                if (!gridList->currentItem() && gridList->count() > 0)
                {
                    gridList->setCurrentRow(0);
                }
                gridList->setFocus();
            }
            else if (listTree)
            {
                if (!listTree->currentItem() && listTree->topLevelItemCount() > 0)
                {
                    listTree->setCurrentItem(listTree->topLevelItem(0));
                }
                listTree->setFocus();
            }
        });

        auto *favTabShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_0), mainWindow.get());
        QObject::connect(favTabShortcut, &QShortcut::activated, mainWindow.get(), [this] {
            if (favoritesBtn)
            {
                favoritesBtn->click();
            }
        });
        for (int i = 0; i < 9; ++i)
        {
            auto *sc = new QShortcut(QKeySequence(Qt::CTRL | (Qt::Key_1 + i)), mainWindow.get());
            QObject::connect(sc, &QShortcut::activated, mainWindow.get(), [this, i] {
                if (tabBar && i < tabBar->count())
                {
                    if (Globals::gData.isOnFavorites)
                    {
                        setIsOnFavorites(false);
                        favoritesBtn->setChecked(false);
                        sortModeCombo->setEnabled(true);
                    }
                    tabBar->setCurrentIndex(i);
                    Globals::gSettings.selectedTab = static_cast<std::uint32_t>(i);
                    syncControlsFromSettings();
                    rebuildSounds();
                }
            });
        }
        auto cycleTab = [this](int delta) {
            if (!tabBar || tabBar->count() <= 1)
            {
                return;
            }
            if (Globals::gData.isOnFavorites)
            {
                setIsOnFavorites(false);
                favoritesBtn->setChecked(false);
                sortModeCombo->setEnabled(true);
            }
            const int next = (tabBar->currentIndex() + delta + tabBar->count()) % tabBar->count();
            tabBar->setCurrentIndex(next);
            Globals::gSettings.selectedTab = static_cast<std::uint32_t>(next);
            syncControlsFromSettings();
            rebuildSounds();
        };
        auto *nextTabSc = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Tab), mainWindow.get());
        auto *prevTabSc = new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Backtab), mainWindow.get());
        auto *prevTabScAlt = new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab), mainWindow.get());
        QObject::connect(nextTabSc, &QShortcut::activated, mainWindow.get(), [cycleTab] { cycleTab(1); });
        QObject::connect(prevTabSc, &QShortcut::activated, mainWindow.get(), [cycleTab] { cycleTab(-1); });
        QObject::connect(prevTabScAlt, &QShortcut::activated, mainWindow.get(), [cycleTab] { cycleTab(-1); });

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
            if (searchAllTabsBtn && searchAllTabsBtn->isChecked() && searchEdit && !searchEdit->text().isEmpty())
            {
                const bool oldBlock = searchEdit->blockSignals(true);
                searchEdit->clear();
                searchEdit->blockSignals(oldBlock);
            }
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
            if (searchAllTabsBtn && searchAllTabsBtn->isChecked() && searchEdit && !searchEdit->text().isEmpty())
            {
                const bool oldBlock = searchEdit->blockSignals(true);
                searchEdit->clear();
                searchEdit->blockSignals(oldBlock);
            }
            setIsOnFavorites(false);
            favoritesBtn->setChecked(false);
            sortModeCombo->setEnabled(true);
            if (Globals::gSettings.selectedTab != static_cast<std::uint32_t>(idx))
            {
                Globals::gSettings.selectedTab = static_cast<std::uint32_t>(idx);
                syncControlsFromSettings();
            }
            rebuildSounds();
        };

        QObject::connect(tabBar, &QTabBar::tabBarClicked, mainWindow.get(), [this, activateTabIndex](int idx) {
            if (idx >= 0 && (Globals::gData.isOnFavorites || idx == tabBar->currentIndex()))
            {
                activateTabIndex(idx);
            }
        });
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
                             const auto mods = QApplication::keyboardModifiers();
                             if (mods & Qt::ControlModifier)
                             {
                                 return;
                             }
                             if ((mods & Qt::ShiftModifier) && listTree->selectedItems().size() > 1)
                             {
                                 return;
                             }
                             const auto modeOverride =
                                 (mods & (Qt::ShiftModifier | Qt::AltModifier))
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
                if (!item->isSelected())
                {
                    listTree->clearSelection();
                    item->setSelected(true);
                    listTree->setCurrentItem(item);
                }
                openSoundContextMenu(item->data(0, Qt::UserRole).toUInt(), listTree->viewport()->mapToGlobal(pos));
            }
        });

        auto attachViewFileShortcuts = [this](QWidget *view) {
            auto *renameSc = new QShortcut(QKeySequence(Qt::Key_F2), view, nullptr, nullptr, Qt::WidgetShortcut);
            QObject::connect(renameSc, &QShortcut::activated, view, [this] {
                const auto ids = selectedSoundIds();
                if (ids.size() == 1)
                {
                    renameSoundUi(ids.front());
                }
            });
            auto *deleteSc = new QShortcut(QKeySequence::Delete, view, nullptr, nullptr, Qt::WidgetShortcut);
            QObject::connect(deleteSc, &QShortcut::activated, view, [this] {
                const auto ids = selectedSoundIds();
                if (!ids.empty())
                {
                    deleteSoundsUi(ids);
                }
            });
            auto *copySc = new QShortcut(QKeySequence::Copy, view, nullptr, nullptr, Qt::WidgetShortcut);
            QObject::connect(copySc, &QShortcut::activated, view, [this] {
                const auto ids = selectedSoundIds();
                if (!ids.empty())
                {
                    copySoundsToClipboard(ids, false);
                }
            });
            auto *cutSc = new QShortcut(QKeySequence::Cut, view, nullptr, nullptr, Qt::WidgetShortcut);
            QObject::connect(cutSc, &QShortcut::activated, view, [this] {
                const auto ids = selectedSoundIds();
                if (!ids.empty())
                {
                    copySoundsToClipboard(ids, true);
                }
            });
            auto *pasteSc = new QShortcut(QKeySequence::Paste, view, nullptr, nullptr, Qt::WidgetShortcut);
            QObject::connect(pasteSc, &QShortcut::activated, view, [this] { pasteFromClipboard(); });
        };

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
        attachViewFileShortcuts(listTree);

        QObject::connect(gridList, &QListWidget::itemClicked, mainWindow.get(), [this](QListWidgetItem *item) {
            if (!item)
            {
                return;
            }
            const auto mods = QApplication::keyboardModifiers();
            if (mods & Qt::ControlModifier)
            {
                return;
            }
            if ((mods & Qt::ShiftModifier) && gridList->selectedItems().size() > 1)
            {
                return;
            }
            const auto id = item->data(Qt::UserRole).toUInt();
            const auto modeOverride = (mods & (Qt::ShiftModifier | Qt::AltModifier))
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
        attachViewFileShortcuts(gridList);

        QObject::connect(gridList, &QWidget::customContextMenuRequested, mainWindow.get(), [this](const QPoint &pos) {
            if (auto *item = gridList->itemAt(pos))
            {
                if (!item->isSelected())
                {
                    gridList->clearSelection();
                    item->setSelected(true);
                    gridList->setCurrentItem(item);
                }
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
            if (mainWindow->isVisible() && !mainWindow->isMinimized())
            {
                mainWindow->hide();
            }
            else
            {
                if (mainWindow->isMinimized())
                {
                    mainWindow->showNormal();
                }
                else
                {
                    mainWindow->show();
                }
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
                             if (reason == QSystemTrayIcon::Trigger)
                             {
                                 if (trayShowHideAction)
                                 {
                                     trayShowHideAction->trigger();
                                 }
                             }
                             else if (reason == QSystemTrayIcon::DoubleClick)
                             {
                                 show();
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
        const bool routingChanged =
            (next.audioBackend != Globals::gSettings.audioBackend ||
             next.useAsDefaultDevice != Globals::gSettings.useAsDefaultDevice ||
             next.allowMultipleOutputs != Globals::gSettings.allowMultipleOutputs ||
             next.autoRefreshAudioDevices != Globals::gSettings.autoRefreshAudioDevices ||
             next.rememberApplications != Globals::gSettings.rememberApplications ||
             next.outputs != Globals::gSettings.outputs);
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
        if (routingChanged)
        {
            refreshAudioApps(true);
        }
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
                                                           QWidget *parent, std::optional<std::uint32_t> targetSoundId)
    {
        HotkeyDialog dlg(label, currentKeys, parent ? parent : mainWindow.get(), targetSoundId);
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
            if (mainWindow->isMinimized())
            {
                mainWindow->showNormal();
            }
            else
            {
                mainWindow->show();
            }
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
