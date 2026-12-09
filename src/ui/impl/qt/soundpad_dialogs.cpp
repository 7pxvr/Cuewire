#if defined(SOUNDUX_UI_QT)
#include "soundpad_dialogs.hpp"
#include "qt_window.hpp"
#include <QAbstractItemView>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QProcess>
#include <QPushButton>
#include <QShortcut>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <core/global/globals.hpp>
#include <filesystem>
#include <helper/audio/audio.hpp>
#include <helper/misc/misc.hpp>
#include <map>
#include <set>
#include <sstream>
#include <thread>

namespace Soundux::Objects
{
    namespace
    {
        QString formatDurationSec(std::uint64_t ms)
        {
            const double sec = static_cast<double>(ms) / 1000.0;
            return QString::number(sec, 'f', 2) + QStringLiteral("s");
        }

        std::string trimWhitespace(std::string value)
        {
            while (!value.empty() && (value.back() == '\n' || value.back() == '\r' || value.back() == ' '))
            {
                value.pop_back();
            }
            std::size_t front = 0;
            while (front < value.size() && (value[front] == ' ' || value[front] == '\t'))
            {
                ++front;
            }
            return value.substr(front);
        }

        QString resolvePactlDescription(const char *kind, const std::string &nodeName)
        {
            if (nodeName.empty())
            {
                return {};
            }
            auto [listing, ok] = Helpers::getResultCompact("pactl", {"list", kind}, 5000);
            if (!ok || listing.empty())
            {
                return QString::fromStdString(nodeName);
            }
            std::istringstream iss(listing);
            std::string line;
            bool matched = false;
            while (std::getline(iss, line))
            {
                const auto trimmed = trimWhitespace(line);
                if (trimmed.rfind("Name: ", 0) == 0)
                {
                    matched = (trimmed.substr(6) == nodeName);
                }
                else if (matched && trimmed.rfind("Description: ", 0) == 0)
                {
                    const auto desc = trimWhitespace(trimmed.substr(13));
                    if (!desc.empty())
                    {
                        return QString::fromStdString(desc);
                    }
                    break;
                }
            }
            return QString::fromStdString(nodeName);
        }

        std::filesystem::path makeUniqueOutputPath(const std::filesystem::path &dir, const std::string &baseName,
                                                   const std::string &ext)
        {
            std::error_code ec;
            auto candidate = dir / (baseName + ext);
            if (!std::filesystem::exists(candidate, ec))
            {
                return candidate;
            }
            for (int i = 2; i < 1000; ++i)
            {
                candidate = dir / (baseName + "_" + std::to_string(i) + ext);
                if (!std::filesystem::exists(candidate, ec))
                {
                    return candidate;
                }
            }
            return dir / (baseName + "_copy" + ext);
        }

        QIcon resolveAppIcon(const std::string &iconSpec)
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

        class KeycapDelegate : public QStyledItemDelegate
        {
          public:
            using QStyledItemDelegate::QStyledItemDelegate;

            void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
            {
                const QString text = index.data(Qt::DisplayRole).toString().trimmed();
                if (text.isEmpty() || text == QObject::tr("Not set"))
                {
                    QStyledItemDelegate::paint(painter, option, index);
                    return;
                }

                QStyleOptionViewItem opt(option);
                initStyleOption(&opt, index);
                opt.text.clear();
                if (const QWidget *w = opt.widget; w && w->style())
                {
                    w->style()->drawControl(QStyle::CE_ItemViewItem, &opt, painter, w);
                }

                const QStringList parts = text.split(QStringLiteral("+"), Qt::SkipEmptyParts);
                painter->save();
                painter->setRenderHint(QPainter::Antialiasing, true);

                QFont capFont = opt.font;
                if (capFont.pointSize() > 9)
                {
                    capFont.setPointSize(capFont.pointSize() - 1);
                }
                capFont.setBold(true);
                painter->setFont(capFont);

                const QFontMetrics fm(capFont);
                const bool selected = (opt.state & QStyle::State_Selected);
                const QColor bgCol =
                    selected ? opt.palette.color(QPalette::Highlight).darker(125) : opt.palette.color(QPalette::Button);
                const QColor borderCol =
                    selected ? opt.palette.color(QPalette::HighlightedText) : opt.palette.color(QPalette::Mid);
                const QColor textCol =
                    selected ? opt.palette.color(QPalette::HighlightedText) : opt.palette.color(QPalette::ButtonText);
                const QColor plusCol =
                    selected ? opt.palette.color(QPalette::HighlightedText) : opt.palette.color(QPalette::PlaceholderText);

                int x = opt.rect.left() + 6;
                const int capH = std::min(opt.rect.height() - 6, fm.height() + 4);
                const int y = opt.rect.top() + (opt.rect.height() - capH) / 2;

                for (int i = 0; i < parts.size(); ++i)
                {
                    const QString cap = parts[i].trimmed();
                    if (cap.isEmpty())
                    {
                        continue;
                    }
                    if (i > 0)
                    {
                        const int plusW = fm.horizontalAdvance(QStringLiteral("+")) + 4;
                        painter->setPen(plusCol);
                        painter->drawText(QRect(x, y, plusW, capH), Qt::AlignCenter, QStringLiteral("+"));
                        x += plusW;
                    }
                    const int capW = std::max(22, fm.horizontalAdvance(cap) + 12);
                    const QRectF capRect(static_cast<qreal>(x) + 0.5, static_cast<qreal>(y) + 0.5,
                                         static_cast<qreal>(capW) - 1.0, static_cast<qreal>(capH) - 1.0);
                    painter->setPen(QPen(borderCol, 1.0));
                    painter->setBrush(bgCol);
                    painter->drawRoundedRect(capRect, 4.0, 4.0);
                    painter->setPen(textCol);
                    painter->drawText(capRect, Qt::AlignCenter, cap);
                    x += capW + 2;
                }

                painter->restore();
            }

            QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
            {
                QSize s = QStyledItemDelegate::sizeHint(option, index);
                const QString text = index.data(Qt::DisplayRole).toString().trimmed();
                if (!text.isEmpty() && text != QObject::tr("Not set"))
                {
                    const QStringList parts = text.split(QStringLiteral("+"), Qt::SkipEmptyParts);
                    int w = 12;
                    for (int i = 0; i < parts.size(); ++i)
                    {
                        if (i > 0)
                        {
                            w += option.fontMetrics.horizontalAdvance(QStringLiteral("+")) + 4;
                        }
                        w += std::max(22, option.fontMetrics.horizontalAdvance(parts[i].trimmed()) + 14) + 2;
                    }
                    s.setWidth(std::max(s.width(), w));
                }
                s.setHeight(std::max(s.height(), 28));
                return s;
            }
        };
    } // namespace

    // ======================== WaveformWidget ========================

    WaveformWidget::WaveformWidget(QWidget *parent) : QWidget(parent)
    {
        setMinimumSize(480, 164);
        setMouseTracking(true);
    }

    double WaveformWidget::visibleDurationMs() const
    {
        if (durationMs == 0)
        {
            return 1.0;
        }
        return static_cast<double>(durationMs) / std::clamp(zoom, 1.0, 6.0);
    }

    double WaveformWidget::viewStartMs() const
    {
        if (durationMs == 0 || zoom <= 1.0)
        {
            return 0.0;
        }
        const double maxOffset = std::max(0.0, static_cast<double>(durationMs) - visibleDurationMs());
        return std::clamp(viewOffsetMs, 0.0, maxOffset);
    }

    int WaveformWidget::msToX(std::uint64_t ms) const
    {
        const int usable = std::max(1, width() - 24);
        if (durationMs == 0)
        {
            return 12;
        }
        const double vs = viewStartMs();
        const double span = visibleDurationMs();
        const double ratio = (static_cast<double>(ms) - vs) / std::max(1.0, span);
        return 12 + static_cast<int>(std::round(ratio * usable));
    }

    std::uint64_t WaveformWidget::xToMs(int x) const
    {
        const int usable = std::max(1, width() - 24);
        const double ratio = static_cast<double>(x - 12) / static_cast<double>(usable);
        const double raw = viewStartMs() + ratio * visibleDurationMs();
        return static_cast<std::uint64_t>(std::round(std::clamp(raw, 0.0, static_cast<double>(durationMs))));
    }

    void WaveformWidget::setWaveform(std::vector<float> data, std::uint64_t totalDurationMs)
    {
        peaks = std::move(data);
        durationMs = totalDurationMs;
        if (endMs == 0 || endMs > durationMs)
        {
            endMs = durationMs;
        }
        if (startMs >= endMs)
        {
            startMs = 0;
        }
        update();
    }

    void WaveformWidget::setRangeMs(std::uint64_t start, std::uint64_t end)
    {
        startMs = std::min(start, durationMs);
        endMs = std::clamp(end, startMs, durationMs);
        update();
    }

    void WaveformWidget::setZoom(double z)
    {
        const double clamped = std::clamp(z, 1.0, 6.0);
        if (std::abs(clamped - zoom) > 0.001)
        {
            zoom = clamped;
            if (zoom <= 1.0)
            {
                viewOffsetMs = 0.0;
            }
            else
            {
                const double maxOffset = std::max(0.0, static_cast<double>(durationMs) - visibleDurationMs());
                viewOffsetMs = std::clamp(viewOffsetMs, 0.0, maxOffset);
            }
            update();
            emit zoomChanged(zoom);
        }
    }

    void WaveformWidget::setPlayheadMs(std::optional<std::uint64_t> ms)
    {
        playheadMs = ms;
        update();
    }

    void WaveformWidget::applyDragX(int x)
    {
        if (durationMs == 0 || dragTarget == DragTarget::None)
        {
            return;
        }

        const std::uint64_t minGap = std::min<std::uint64_t>(50, durationMs);
        const auto posMs = xToMs(x);
        if (dragTarget == DragTarget::Start)
        {
            startMs = (endMs > minGap) ? std::min(posMs, endMs - minGap) : 0;
        }
        else if (dragTarget == DragTarget::End)
        {
            endMs = std::clamp(posMs, std::min(durationMs, startMs + minGap), durationMs);
        }
        else if (dragTarget == DragTarget::Window)
        {
            const std::uint64_t winLen = (endMs > startMs) ? (endMs - startMs) : minGap;
            const std::int64_t delta = static_cast<std::int64_t>(posMs) - static_cast<std::int64_t>(dragAnchorMs);
            const std::int64_t maxStart = static_cast<std::int64_t>(durationMs > winLen ? (durationMs - winLen) : 0);
            const std::int64_t nextStart =
                std::clamp<std::int64_t>(static_cast<std::int64_t>(dragWindowStartMs) + delta, 0, maxStart);
            startMs = static_cast<std::uint64_t>(nextStart);
            endMs = std::min(durationMs, startMs + winLen);
        }
        update();
        emit rangeChanged(startMs, endMs);
    }

    void WaveformWidget::mousePressEvent(QMouseEvent *event)
    {
        if (event->button() == Qt::MiddleButton && durationMs > 0 && zoom > 1.0)
        {
            dragTarget = DragTarget::Pan;
            dragPanStartX = static_cast<int>(event->position().x());
            dragPanStartOffsetMs = viewStartMs();
            setCursor(Qt::ClosedHandCursor);
            return;
        }
        if (event->button() != Qt::LeftButton || durationMs == 0)
        {
            QWidget::mousePressEvent(event);
            return;
        }

        const int x = static_cast<int>(event->position().x());
        const int sx = msToX(startMs);
        const int ex = msToX(endMs);
        if (std::abs(x - sx) <= 10)
        {
            dragTarget = DragTarget::Start;
            applyDragX(x);
        }
        else if (std::abs(x - ex) <= 10)
        {
            dragTarget = DragTarget::End;
            applyDragX(x);
        }
        else if (x > sx + 10 && x < ex - 10)
        {
            dragTarget = DragTarget::Window;
            dragAnchorMs = xToMs(x);
            dragWindowStartMs = startMs;
            setCursor(Qt::ClosedHandCursor);
        }
        else
        {
            dragTarget = (std::abs(x - sx) <= std::abs(x - ex)) ? DragTarget::Start : DragTarget::End;
            applyDragX(x);
        }
    }

    void WaveformWidget::mouseMoveEvent(QMouseEvent *event)
    {
        if (dragTarget == DragTarget::Pan)
        {
            const int usable = std::max(1, width() - 24);
            const int dx = static_cast<int>(event->position().x()) - dragPanStartX;
            const double deltaMs = (static_cast<double>(dx) / static_cast<double>(usable)) * visibleDurationMs();
            const double maxOffset = std::max(0.0, static_cast<double>(durationMs) - visibleDurationMs());
            viewOffsetMs = std::clamp(dragPanStartOffsetMs - deltaMs, 0.0, maxOffset);
            update();
            return;
        }
        if (dragTarget != DragTarget::None)
        {
            applyDragX(static_cast<int>(event->position().x()));
            return;
        }

        if (durationMs > 0)
        {
            const int x = static_cast<int>(event->position().x());
            const int sx = msToX(startMs);
            const int ex = msToX(endMs);
            if (std::abs(x - sx) <= 10 || std::abs(x - ex) <= 10)
            {
                setCursor(Qt::SizeHorCursor);
            }
            else if (x > sx + 10 && x < ex - 10)
            {
                setCursor(Qt::OpenHandCursor);
            }
            else
            {
                unsetCursor();
            }
        }
    }

    void WaveformWidget::mouseReleaseEvent(QMouseEvent *event)
    {
        if ((event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) &&
            dragTarget != DragTarget::None)
        {
            dragTarget = DragTarget::None;
            unsetCursor();
            update();
            return;
        }
        QWidget::mouseReleaseEvent(event);
    }

    void WaveformWidget::wheelEvent(QWheelEvent *event)
    {
        if (durationMs == 0)
        {
            QWidget::wheelEvent(event);
            return;
        }
        const int deltaY = event->angleDelta().y();
        const int deltaX = event->angleDelta().x();
        if (event->modifiers() & Qt::ControlModifier)
        {
            if (deltaY != 0)
            {
                const int usable = std::max(1, width() - 24);
                const double ratio =
                    std::clamp((event->position().x() - 12.0) / static_cast<double>(usable), 0.0, 1.0);
                const double anchorMs = viewStartMs() + ratio * visibleDurationMs();
                const double nextZoom = std::clamp(zoom + (deltaY > 0 ? 0.5 : -0.5), 1.0, 6.0);
                if (std::abs(nextZoom - zoom) > 0.001)
                {
                    zoom = nextZoom;
                    const double nextSpan = visibleDurationMs();
                    const double maxOffset = std::max(0.0, static_cast<double>(durationMs) - nextSpan);
                    viewOffsetMs = (zoom <= 1.0) ? 0.0 : std::clamp(anchorMs - ratio * nextSpan, 0.0, maxOffset);
                    update();
                    emit zoomChanged(zoom);
                }
                event->accept();
                return;
            }
        }
        else if (zoom > 1.0 && (deltaX != 0 || deltaY != 0))
        {
            const int panDelta = (deltaX != 0) ? deltaX : deltaY;
            const double span = visibleDurationMs();
            const double step = span * 0.15;
            const double maxOffset = std::max(0.0, static_cast<double>(durationMs) - span);
            viewOffsetMs = std::clamp(viewStartMs() - (panDelta > 0 ? step : -step), 0.0, maxOffset);
            update();
            event->accept();
            return;
        }
        QWidget::wheelEvent(event);
    }

    void WaveformWidget::paintEvent(QPaintEvent *)
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRectF frameRect = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.setPen(QPen(palette().color(QPalette::Mid), 1.0));
        p.setBrush(palette().color(QPalette::Base));
        p.drawRoundedRect(frameRect, 4.0, 4.0);

        const QRect area = rect().adjusted(12, 26, -12, -12);
        if (peaks.empty() || durationMs == 0 || area.width() <= 0 || area.height() <= 0)
        {
            p.setPen(palette().color(QPalette::PlaceholderText));
            p.drawText(rect(), Qt::AlignCenter, tr("No waveform data"));
            return;
        }

        const int startX = std::clamp(msToX(startMs), area.left(), area.right());
        const int endX = std::clamp(msToX(endMs), area.left(), area.right());

        // Highlight active region
        QColor activeBg = palette().color(QPalette::Highlight);
        activeBg.setAlpha(28);
        if (endX > startX)
        {
            p.fillRect(QRect(startX, area.top(), endX - startX, area.height()), activeBg);
        }

        // Draw center axis
        const int midY = area.center().y();
        QColor axisCol = palette().color(QPalette::Mid);
        axisCol.setAlpha(110);
        p.setPen(QPen(axisCol, 1.0));
        p.drawLine(area.left(), midY, area.right(), midY);

        // Draw rounded peak bars
        const int halfH = std::max(3, area.height() / 2 - 4);
        const QColor activeWave = palette().color(QPalette::Highlight);
        QColor mutedWave = palette().color(QPalette::PlaceholderText);
        mutedWave.setAlpha(120);

        const double vs = viewStartMs();
        const double span = visibleDurationMs();
        constexpr int step = 4;
        p.setPen(Qt::NoPen);
        for (int px = area.left(); px <= area.right(); px += step)
        {
            const double norm = static_cast<double>(px - area.left()) / std::max(1, area.width());
            const double msAtX = vs + norm * span;
            const std::size_t idx = std::min<std::size_t>(
                peaks.size() - 1,
                static_cast<std::size_t>((msAtX / static_cast<double>(durationMs)) * static_cast<double>(peaks.size())));
            const int barH = std::max(2, static_cast<int>(std::round(peaks[idx] * static_cast<float>(halfH))));
            const bool inside = (msAtX >= static_cast<double>(startMs) && msAtX <= static_cast<double>(endMs));
            p.setBrush(inside ? activeWave : mutedWave);
            p.drawRoundedRect(QRectF(static_cast<qreal>(px) - 1.25, static_cast<qreal>(midY - barH), 2.5,
                                     static_cast<qreal>(barH * 2)),
                              1.25, 1.25);
        }

        // Dim outside regions
        QColor dimOverlay = palette().color(QPalette::Base);
        dimOverlay.setAlpha(115);
        if (startX > area.left())
        {
            p.fillRect(QRect(area.left(), area.top(), startX - area.left(), area.height()), dimOverlay);
        }
        if (endX < area.right())
        {
            p.fillRect(QRect(endX, area.top(), area.right() - endX, area.height()), dimOverlay);
        }

        // Draw Start / End handles with floating timestamp pills
        QFont pillFont = font();
        if (pillFont.pointSize() > 9)
        {
            pillFont.setPointSize(pillFont.pointSize() - 1);
        }
        pillFont.setBold(true);
        p.setFont(pillFont);
        const QFontMetrics fm(pillFont);

        auto drawHandle = [&](int hx, const QString &tag, std::uint64_t msVal, bool alignRight) {
            const QColor lineCol = palette().color(QPalette::Highlight);
            p.setPen(QPen(lineCol, 2.0));
            p.drawLine(hx, area.top(), hx, area.bottom());

            const QString label = QStringLiteral("%1 %2").arg(tag, formatDurationSec(msVal));
            const int pw = fm.horizontalAdvance(label) + 12;
            const int ph = 18;
            int bx = alignRight ? (hx - pw) : hx;
            bx = std::clamp(bx, area.left(), std::max(area.left(), area.right() - pw));
            const QRectF pill(bx, 4, pw, ph);
            p.setPen(Qt::NoPen);
            p.setBrush(lineCol);
            p.drawRoundedRect(pill, 4.0, 4.0);
            p.setPen(palette().color(QPalette::HighlightedText));
            p.drawText(pill, Qt::AlignCenter, label);
        };

        drawHandle(startX, QStringLiteral("S"), startMs, false);
        drawHandle(endX, QStringLiteral("E"), endMs, true);

        // Draw live playhead
        if (playheadMs && *playheadMs >= static_cast<std::uint64_t>(vs) &&
            *playheadMs <= static_cast<std::uint64_t>(vs + span))
        {
            const int phX = std::clamp(msToX(*playheadMs), area.left(), area.right());
            p.setPen(QPen(QColor(QStringLiteral("#27ae60")), 2.0));
            p.drawLine(phX, area.top(), phX, area.bottom());
        }
    }

    // ======================== TrimDialog ========================

    TrimDialog::TrimDialog(QtWindow *ownerWindow, const Sound &targetSound, QWidget *parent)
        : QDialog(parent), owner(ownerWindow), sound(targetSound)
    {
        setWindowTitle(tr("Trim / Clip Editor - %1").arg(QString::fromStdString(sound.name)));
        setModal(true);
        setMinimumWidth(580);

        auto *layout = new QVBoxLayout(this);

        statusLabel = new QLabel(tr("Loading waveform..."), this);
        statusLabel->setForegroundRole(QPalette::PlaceholderText);
        layout->addWidget(statusLabel);

        waveform = new WaveformWidget(this);
        layout->addWidget(waveform);

        auto *controlsRow = new QHBoxLayout();
        controlsRow->addWidget(new QLabel(tr("Start (s):"), this));
        startSpin = new QDoubleSpinBox(this);
        startSpin->setDecimals(2);
        startSpin->setSingleStep(0.10);
        startSpin->setRange(0.0, 36000.0);
        startSpin->setEnabled(false);
        controlsRow->addWidget(startSpin);

        controlsRow->addWidget(new QLabel(tr("End (s):"), this));
        endSpin = new QDoubleSpinBox(this);
        endSpin->setDecimals(2);
        endSpin->setSingleStep(0.10);
        endSpin->setRange(0.0, 36000.0);
        endSpin->setEnabled(false);
        controlsRow->addWidget(endSpin);

        selectionLabel = new QLabel(this);
        controlsRow->addStretch(1);
        controlsRow->addWidget(selectionLabel);
        layout->addLayout(controlsRow);

        auto *actionRow = new QHBoxLayout();
        previewBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("media-playback-start")),
                                     tr("Preview Selection"), this);
        previewBtn->setEnabled(false);
        loopBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("media-playlist-repeat")), tr("Loop"), this);
        loopBtn->setCheckable(true);
        loopBtn->setEnabled(false);
        autoTrimBtn = new QPushButton(tr("Auto-Trim Silence"), this);
        autoTrimBtn->setEnabled(false);
        resetBtn = new QPushButton(tr("Reset"), this);
        exportBtn = new QPushButton(tr("Export Trimmed Copy..."), this);
        ffmpegAvailable = Helpers::run("ffmpeg", {"-version"});
        exportBtn->setEnabled(false);
        if (!ffmpegAvailable)
        {
            exportBtn->setToolTip(tr("Requires ffmpeg in PATH"));
        }

        actionRow->addWidget(previewBtn);
        actionRow->addWidget(loopBtn);
        actionRow->addWidget(autoTrimBtn);
        actionRow->addWidget(resetBtn);
        actionRow->addStretch(1);
        actionRow->addWidget(exportBtn);
        layout->addLayout(actionRow);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
        QPushButton *saveBtn = buttons->button(QDialogButtonBox::Save);
        if (saveBtn)
        {
            saveBtn->setEnabled(false);
        }
        layout->addWidget(buttons);

        previewTimer = new QTimer(this);
        previewTimer->setInterval(40);
        connect(previewTimer, &QTimer::timeout, this, [this] {
            if (!previewPlayingId)
            {
                previewTimer->stop();
                waveform->setPlayheadMs(std::nullopt);
                return;
            }
            bool stillPlaying = false;
            for (const auto &ps : Globals::gAudio.getPlayingSounds())
            {
                if (ps.id == *previewPlayingId)
                {
                    stillPlaying = true;
                    const std::uint64_t absMs = ps.readInMs.load();
                    waveform->setPlayheadMs(std::min(absMs, waveform->rangeEndMs()));
                    break;
                }
            }
            if (!stillPlaying)
            {
                previewPlayingId.reset();
                previewTimer->stop();
                waveform->setPlayheadMs(std::nullopt);
                if (loopBtn && loopBtn->isChecked() && isVisible())
                {
                    startPreview();
                }
                else
                {
                    previewBtn->setText(tr("Preview Selection"));
                    previewBtn->setIcon(QIcon::fromTheme(QStringLiteral("media-playback-start")));
                }
            }
        });

        connect(waveform, &WaveformWidget::rangeChanged, this, [this](std::uint64_t sMs, std::uint64_t eMs) {
            syncFromWaveform(sMs, eMs);
        });

        connect(startSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double val) {
            if (durationMs == 0)
            {
                return;
            }
            auto sMs = static_cast<std::uint64_t>(std::round(std::max(0.0, val) * 1000.0));
            auto eMs = waveform->rangeEndMs();
            if (sMs >= eMs)
            {
                sMs = (eMs > 50) ? (eMs - 50) : 0;
                const bool old = startSpin->blockSignals(true);
                startSpin->setValue(static_cast<double>(sMs) / 1000.0);
                startSpin->blockSignals(old);
            }
            waveform->setRangeMs(sMs, eMs);
            updateSelectionLabel();
        });

        connect(endSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double val) {
            if (durationMs == 0)
            {
                return;
            }
            auto eMs = std::min(durationMs, static_cast<std::uint64_t>(std::round(std::max(0.0, val) * 1000.0)));
            const auto sMs = waveform->rangeStartMs();
            if (eMs <= sMs)
            {
                eMs = std::min(durationMs, sMs + 50);
                const bool old = endSpin->blockSignals(true);
                endSpin->setValue(static_cast<double>(eMs) / 1000.0);
                endSpin->blockSignals(old);
            }
            waveform->setRangeMs(sMs, eMs);
            updateSelectionLabel();
        });

        connect(autoTrimBtn, &QPushButton::clicked, this, [this] {
            const auto &p = waveform->waveformPeaks();
            if (p.empty() || durationMs == 0)
            {
                return;
            }
            constexpr float threshold = 0.04f;
            std::size_t first = 0;
            while (first < p.size() && p[first] < threshold)
            {
                ++first;
            }
            std::size_t last = p.size();
            while (last > first && p[last - 1] < threshold)
            {
                --last;
            }
            if (first >= last)
            {
                return;
            }
            const auto rawStart =
                static_cast<std::uint64_t>((static_cast<double>(first) / static_cast<double>(p.size())) *
                                           static_cast<double>(durationMs));
            const auto rawEnd =
                static_cast<std::uint64_t>((static_cast<double>(last) / static_cast<double>(p.size())) *
                                           static_cast<double>(durationMs));
            const std::uint64_t pad = 40;
            const std::uint64_t sMs = (rawStart > pad) ? (rawStart - pad) : 0;
            const std::uint64_t eMs = std::min(durationMs, rawEnd + pad);
            if (eMs > sMs + 50)
            {
                waveform->setRangeMs(sMs, eMs);
                syncFromWaveform(sMs, eMs);
            }
        });

        connect(resetBtn, &QPushButton::clicked, this, [this] {
            if (durationMs > 0)
            {
                waveform->setRangeMs(0, durationMs);
                syncFromWaveform(0, durationMs);
            }
        });

        connect(previewBtn, &QPushButton::clicked, this, [this] {
            if (previewPlayingId)
            {
                stopPreview();
            }
            else
            {
                startPreview();
            }
        });

        auto *spaceShortcut = new QShortcut(QKeySequence(Qt::Key_Space), this);
        connect(spaceShortcut, &QShortcut::activated, this, [this] {
            if (previewBtn && previewBtn->isEnabled())
            {
                previewBtn->click();
            }
        });

        connect(exportBtn, &QPushButton::clicked, this, [this] {
            if (!ffmpegAvailable || durationMs == 0)
            {
                return;
            }
            const auto startOpt = selectedStartMs();
            const auto endOpt = selectedEndMs();
            const std::filesystem::path srcPath(sound.path);
            const auto destPath =
                makeUniqueOutputPath(srcPath.parent_path(), sound.name + "_trimmed", srcPath.extension().u8string());

            QStringList args = {QStringLiteral("-y"), QStringLiteral("-i"), QString::fromStdString(sound.path),
                                QStringLiteral("-vn")};
            if (startOpt && *startOpt > 0)
            {
                args << QStringLiteral("-ss") << QString::number(static_cast<double>(*startOpt) / 1000.0, 'f', 3);
            }
            if (endOpt && *endOpt > 0)
            {
                args << QStringLiteral("-to") << QString::number(static_cast<double>(*endOpt) / 1000.0, 'f', 3);
            }
            args << QString::fromStdString(destPath.u8string());

            exportBtn->setEnabled(false);
            statusLabel->setText(tr("Exporting %1...").arg(QString::fromStdString(destPath.filename().u8string())));
            statusLabel->show();

            QPointer<TrimDialog> guard(this);
            auto alive = owner ? owner->lifetimeToken() : nullptr;
            std::thread([guard, alive, args, destPath, ownerPtr = owner] {
                QProcess proc;
                proc.start(QStringLiteral("ffmpeg"), args);
                bool ok = proc.waitForStarted(5000);
                if (ok)
                {
                    proc.closeWriteChannel();
                    ok = proc.waitForFinished(120000) && proc.exitStatus() == QProcess::NormalExit &&
                         proc.exitCode() == 0;
                    if (!ok && proc.state() != QProcess::NotRunning)
                    {
                        proc.kill();
                        proc.waitForFinished(1000);
                    }
                }
                if (!ok)
                {
                    std::error_code rmEc;
                    std::filesystem::remove(destPath, rmEc);
                }
                if (alive && alive->load() && ownerPtr)
                {
                    ownerPtr->invokeOnMainThread([guard, alive, ok, destPath, ownerPtr] {
                        if (!alive->load())
                        {
                            return;
                        }
                        if (ok)
                        {
                            std::uint32_t tabToRefresh = Globals::gSettings.selectedTab;
                            const auto parentDir = destPath.parent_path();
                            const auto parentStr = parentDir.u8string();
                            for (const auto &tab : Globals::gData.getTabs())
                            {
                                std::error_code ec;
                                if (tab.path == parentStr || std::filesystem::equivalent(tab.path, parentDir, ec))
                                {
                                    tabToRefresh = tab.id;
                                    break;
                                }
                            }
                            ownerPtr->refreshTabById(tabToRefresh);
                            ownerPtr->showStatusMessage(
                                QObject::tr("Exported %1")
                                    .arg(QString::fromStdString(destPath.filename().u8string())),
                                false);
                        }
                        if (guard)
                        {
                            guard->exportBtn->setEnabled(guard->ffmpegAvailable);
                            guard->statusLabel->setText(
                                ok ? tr("Exported: %1").arg(QString::fromStdString(destPath.filename().u8string()))
                                   : tr("Export failed"));
                            guard->statusLabel->show();
                        }
                    });
                }
            }).detach();
        });

        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

        // Decode waveform peaks asynchronously so the dialog opens immediately.
        QPointer<TrimDialog> guard(this);
        QPointer<QPushButton> saveBtnGuard(saveBtn);
        auto alive = owner ? owner->lifetimeToken() : nullptr;
        const std::string pathCopy = sound.path;
        std::thread([guard, saveBtnGuard, alive, pathCopy, ownerPtr = owner] {
            std::uint64_t totalMs = 0;
            auto peaks = Audio::extractWaveformPeaks(pathCopy, 320, &totalMs);
            if (alive && alive->load() && ownerPtr)
            {
                ownerPtr->invokeOnMainThread([guard, saveBtnGuard, alive, peaks = std::move(peaks), totalMs]() mutable {
                    if (!alive->load() || !guard)
                    {
                        return;
                    }
                    guard->durationMs = totalMs;
                    if (peaks.empty() || totalMs == 0)
                    {
                        guard->statusLabel->setText(tr("Could not decode audio file"));
                        return;
                    }

                    const std::uint64_t initEnd =
                        (guard->sound.endMs && *guard->sound.endMs > 0 && *guard->sound.endMs < totalMs)
                            ? *guard->sound.endMs
                            : totalMs;
                    const std::uint64_t initStart =
                        (guard->sound.startMs && *guard->sound.startMs < initEnd) ? *guard->sound.startMs : 0;

                    guard->startSpin->setRange(0.0, static_cast<double>(totalMs) / 1000.0);
                    guard->endSpin->setRange(0.0, static_cast<double>(totalMs) / 1000.0);
                    guard->startSpin->setEnabled(true);
                    guard->endSpin->setEnabled(true);
                    guard->previewBtn->setEnabled(true);
                    guard->loopBtn->setEnabled(true);
                    guard->autoTrimBtn->setEnabled(true);
                    guard->exportBtn->setEnabled(guard->ffmpegAvailable);
                    if (saveBtnGuard)
                    {
                        saveBtnGuard->setEnabled(true);
                    }

                    guard->waveform->setWaveform(std::move(peaks), totalMs);
                    guard->waveform->setRangeMs(initStart, initEnd);
                    guard->syncFromWaveform(initStart, initEnd);
                    guard->statusLabel->hide();
                });
            }
        }).detach();
    }

    TrimDialog::~TrimDialog()
    {
        stopPreview();
    }

    void TrimDialog::startPreview()
    {
        Sound draft = sound;
        draft.startMs = selectedStartMs();
        draft.endMs = selectedEndMs();
        if (auto ps = Globals::gAudio.play(draft, std::nullopt, true))
        {
            previewPlayingId = ps->id;
            previewBtn->setText(tr("Stop Preview"));
            previewBtn->setIcon(QIcon::fromTheme(QStringLiteral("media-playback-stop")));
            waveform->setPlayheadMs(waveform->rangeStartMs());
            previewTimer->start();
        }
    }

    void TrimDialog::stopPreview()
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
        if (waveform)
        {
            waveform->setPlayheadMs(std::nullopt);
        }
        if (previewBtn)
        {
            previewBtn->setText(tr("Preview Selection"));
            previewBtn->setIcon(QIcon::fromTheme(QStringLiteral("media-playback-start")));
        }
    }

    void TrimDialog::syncFromWaveform(std::uint64_t startMs, std::uint64_t endMs)
    {
        const bool oldS = startSpin->blockSignals(true);
        const bool oldE = endSpin->blockSignals(true);
        startSpin->setValue(static_cast<double>(startMs) / 1000.0);
        endSpin->setValue(static_cast<double>(endMs) / 1000.0);
        startSpin->blockSignals(oldS);
        endSpin->blockSignals(oldE);
        updateSelectionLabel();
    }

    void TrimDialog::updateSelectionLabel()
    {
        if (durationMs == 0)
        {
            selectionLabel->clear();
            return;
        }
        const auto s = waveform->rangeStartMs();
        const auto e = waveform->rangeEndMs();
        const auto clipLen = (e > s) ? (e - s) : 0;
        selectionLabel->setText(
            tr("Clip: %1 / Total: %2").arg(formatDurationSec(clipLen), formatDurationSec(durationMs)));
    }

    std::optional<std::uint64_t> TrimDialog::selectedStartMs() const
    {
        const auto s = waveform->rangeStartMs();
        if (s == 0)
        {
            return std::nullopt;
        }
        return s;
    }

    std::optional<std::uint64_t> TrimDialog::selectedEndMs() const
    {
        const auto e = waveform->rangeEndMs();
        if (durationMs == 0 || e + 40 >= durationMs)
        {
            return std::nullopt;
        }
        return e;
    }

    // ======================== HotkeyOverviewDialog ========================

    HotkeyOverviewDialog::HotkeyOverviewDialog(QtWindow *ownerWindow, QWidget *parent)
        : QDialog(parent), owner(ownerWindow)
    {
        setWindowTitle(tr("Hotkey Overview"));
        setMinimumSize(640, 440);

        auto *layout = new QVBoxLayout(this);

        auto *topRow = new QHBoxLayout();
        filterEdit = new QLineEdit(this);
        filterEdit->setPlaceholderText(tr("Filter sounds or hotkeys..."));
        filterEdit->setClearButtonEnabled(true);
        conflictsOnlyCheck = new QCheckBox(tr("Conflicts only"), this);
        showUnboundCheck = new QCheckBox(tr("Show unbound"), this);
        topRow->addWidget(filterEdit, 1);
        topRow->addWidget(conflictsOnlyCheck);
        topRow->addWidget(showUnboundCheck);
        layout->addLayout(topRow);

        tree = new QTreeWidget(this);
        tree->setColumnCount(4);
        tree->setHeaderLabels({tr("Action / Sound"), tr("Tab"), tr("Hotkey"), tr("Status")});
        tree->setRootIsDecorated(false);
        tree->setAlternatingRowColors(true);
        tree->setUniformRowHeights(true);
        tree->setItemDelegateForColumn(2, new KeycapDelegate(tree));
        tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        tree->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
        layout->addWidget(tree, 1);

        auto *btnRow = new QHBoxLayout();
        editBtn = new QPushButton(tr("Edit Hotkey..."), this);
        clearBtn = new QPushButton(tr("Clear Hotkey"), this);
        auto *closeBtn = new QPushButton(tr("Close"), this);
        btnRow->addWidget(editBtn);
        btnRow->addWidget(clearBtn);
        btnRow->addStretch(1);
        btnRow->addWidget(closeBtn);
        layout->addLayout(btnRow);

        connect(filterEdit, &QLineEdit::textChanged, this, &HotkeyOverviewDialog::rebuildList);
        connect(conflictsOnlyCheck, &QCheckBox::toggled, this, &HotkeyOverviewDialog::rebuildList);
        connect(showUnboundCheck, &QCheckBox::toggled, this, &HotkeyOverviewDialog::rebuildList);
        connect(editBtn, &QPushButton::clicked, this, &HotkeyOverviewDialog::editSelected);
        connect(clearBtn, &QPushButton::clicked, this, &HotkeyOverviewDialog::clearSelected);
        connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *, int) { editSelected(); });
        connect(tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *, QTreeWidgetItem *) {
            updateActionButtons();
        });
        connect(closeBtn, &QPushButton::clicked, this, &QDialog::close);

        rebuildList();
    }

    void HotkeyOverviewDialog::updateActionButtons()
    {
        auto *cur = tree ? tree->currentItem() : nullptr;
        const bool isWaylandPtt =
            cur && cur->data(0, Qt::UserRole).toString() == QLatin1String("ptt") && Helpers::isWaylandSession();
        editBtn->setEnabled(cur != nullptr && !isWaylandPtt);
        clearBtn->setEnabled(cur != nullptr && (!isWaylandPtt || !Globals::gSettings.pushToTalkKeys.empty()));
    }

    void HotkeyOverviewDialog::refresh()
    {
        rebuildList();
    }

    void HotkeyOverviewDialog::rebuildList()
    {
        struct Entry
        {
            QString kind; // "stop", "random", "ptt", "sound"
            std::uint32_t soundId = 0;
            QString label;
            QString tabName;
            std::vector<int> keys;
            QString seq;
        };

        std::vector<Entry> entries;
        entries.push_back({QStringLiteral("stop"), 0, tr("Stop All Sounds"), tr("Global"),
                           Globals::gSettings.stopHotkey,
                           QString::fromStdString(Globals::gHotKeys.getKeySequence(Globals::gSettings.stopHotkey))});
        entries.push_back({QStringLiteral("random"), 0, tr("Play Random Sound"), tr("Global"),
                           Globals::gSettings.randomHotkey,
                           QString::fromStdString(Globals::gHotKeys.getKeySequence(Globals::gSettings.randomHotkey))});
        entries.push_back({QStringLiteral("ptt"), 0, tr("Push-to-Talk Keys"), tr("Global"),
                           Globals::gSettings.pushToTalkKeys,
                           QString::fromStdString(Globals::gHotKeys.getKeySequence(Globals::gSettings.pushToTalkKeys))});

        for (const auto &tab : Globals::gData.getTabs())
        {
            const QString tName = QString::fromStdString(tab.name);
            for (const auto &sound : tab.sounds)
            {
                const auto seq = QString::fromStdString(Globals::gHotKeys.getKeySequence(sound.hotkeys));
                entries.push_back({QStringLiteral("sound"), sound.id, QString::fromStdString(sound.name), tName,
                                   sound.hotkeys, seq});
            }
        }

        std::map<QString, int> seqCounts;
        for (const auto &e : entries)
        {
            if (!e.seq.isEmpty())
            {
                seqCounts[e.seq]++;
            }
        }

        const QString filter = filterEdit->text().trimmed().toLower();
        const bool showUnbound = showUnboundCheck->isChecked();
        const bool conflictsOnly = conflictsOnlyCheck && conflictsOnlyCheck->isChecked();

        tree->clear();
        for (const auto &e : entries)
        {
            const bool isWaylandPtt = (e.kind == QLatin1String("ptt") && Helpers::isWaylandSession());
            const bool hasConflict = !isWaylandPtt && !e.seq.isEmpty() && seqCounts[e.seq] > 1;

            if (conflictsOnly && !hasConflict)
            {
                continue;
            }
            if (!conflictsOnly && e.kind == QLatin1String("sound") && e.keys.empty() && !showUnbound)
            {
                continue;
            }
            if (!filter.isEmpty() && !e.label.toLower().contains(filter) && !e.tabName.toLower().contains(filter) &&
                !e.seq.toLower().contains(filter))
            {
                continue;
            }

            auto *item = new QTreeWidgetItem(tree);
            item->setSizeHint(0, QSize(0, 28));
            item->setText(0, e.label);
            item->setText(1, e.tabName);
            item->setText(2, e.seq.isEmpty() ? tr("Not set") : e.seq);

            if (isWaylandPtt)
            {
                item->setText(3, tr("Unavailable on Wayland"));
                item->setForeground(3, palette().brush(QPalette::Disabled, QPalette::Text));
                const QString note = tr("Push-to-Talk key simulation is not supported on Wayland.");
                item->setToolTip(0, note);
                item->setToolTip(3, note);
            }
            else
            {
                item->setText(3, hasConflict ? tr("Conflict") : (e.seq.isEmpty() ? QString() : tr("OK")));
                if (hasConflict)
                {
                    item->setForeground(3, QBrush(QColor(217, 83, 79)));
                }
            }
            item->setData(0, Qt::UserRole, e.kind);
            item->setData(0, Qt::UserRole + 1, static_cast<unsigned int>(e.soundId));
        }

        updateActionButtons();
    }

    void HotkeyOverviewDialog::editSelected()
    {
        auto *item = tree->currentItem();
        if (!item || !owner)
        {
            return;
        }
        const auto kind = item->data(0, Qt::UserRole).toString();
        const auto soundId = item->data(0, Qt::UserRole + 1).toUInt();
        if (kind == QLatin1String("ptt") && Helpers::isWaylandSession())
        {
            return;
        }

        std::vector<int> current;
        if (kind == QLatin1String("stop"))
        {
            current = Globals::gSettings.stopHotkey;
        }
        else if (kind == QLatin1String("random"))
        {
            current = Globals::gSettings.randomHotkey;
        }
        else if (kind == QLatin1String("ptt"))
        {
            current = Globals::gSettings.pushToTalkKeys;
        }
        else if (auto sound = Globals::gData.getSound(soundId))
        {
            current = sound->get().hotkeys;
        }

        if (auto keys = owner->promptHotkey(item->text(0), current, this))
        {
            if (kind == QLatin1String("sound"))
            {
                owner->setSoundHotkey(soundId, *keys);
                owner->rebuildSoundsFromExternal();
            }
            else
            {
                auto next = Globals::gSettings;
                if (kind == QLatin1String("stop"))
                {
                    next.stopHotkey = *keys;
                }
                else if (kind == QLatin1String("random"))
                {
                    next.randomHotkey = *keys;
                }
                else if (kind == QLatin1String("ptt"))
                {
                    next.pushToTalkKeys = *keys;
                }
                owner->applySettingsFromUi(next);
            }
            rebuildList();
        }
    }

    void HotkeyOverviewDialog::clearSelected()
    {
        auto *item = tree->currentItem();
        if (!item || !owner)
        {
            return;
        }
        const auto kind = item->data(0, Qt::UserRole).toString();
        const auto soundId = item->data(0, Qt::UserRole + 1).toUInt();

        if (kind == QLatin1String("sound"))
        {
            owner->setSoundHotkey(soundId, {});
            owner->rebuildSoundsFromExternal();
        }
        else
        {
            auto next = Globals::gSettings;
            if (kind == QLatin1String("stop"))
            {
                next.stopHotkey.clear();
            }
            else if (kind == QLatin1String("random"))
            {
                next.randomHotkey.clear();
            }
            else if (kind == QLatin1String("ptt"))
            {
                next.pushToTalkKeys.clear();
            }
            owner->applySettingsFromUi(next);
        }
        rebuildList();
    }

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
            auto *btn = new QPushButton(QIcon::fromTheme(iconName), label, sourceGroup);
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
        refreshSourcesBtn->setIcon(QIcon::fromTheme(QStringLiteral("view-refresh")));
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
        playLastBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("media-playback-start")), tr("Play"),
                                      postRecordFrame);
        trimLastBtn = new QPushButton(tr("Trim..."), postRecordFrame);
        deleteLastBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-delete")), tr("Delete && Retake"),
                                        postRecordFrame);
        postRow->addWidget(postRecordLabel, 1);
        postRow->addWidget(playLastBtn);
        postRow->addWidget(trimLastBtn);
        postRow->addWidget(deleteLastBtn);
        layout->addWidget(postRecordFrame);

        // ---- Bottom Controls ----
        auto *btnRow = new QHBoxLayout();
        recordBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("media-record")), tr("Start Recording"), this);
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
            Sound preview;
            preview.path = lastRecordedPath;
            preview.name = std::filesystem::path(lastRecordedPath).stem().u8string();
            Globals::gAudio.play(preview, std::nullopt, true);
        });

        connect(trimLastBtn, &QPushButton::clicked, this, [this] { openLastRecordingInTrim(); });

        connect(deleteLastBtn, &QPushButton::clicked, this, [this] {
            if (lastRecordedPath.empty())
            {
                return;
            }
            std::error_code ec;
            std::filesystem::remove(lastRecordedPath, ec);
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
        if (process)
        {
            process->disconnect(this);
        }
        stopRecording();
        cleanupAppCapture();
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

        int idx = -1;
        if (prevTab.isValid())
        {
            idx = targetTabCombo->findData(prevTab);
        }
        if (idx < 0)
        {
            idx = targetTabCombo->findData(static_cast<unsigned int>(Globals::gSettings.selectedTab));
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
                    icon = QIcon::fromTheme(QStringLiteral("audio-x-generic"));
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
        if (!recording)
        {
            populateSources();
            populateTargetTabs();
            updateSourceModeUi();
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
        const bool hasTab = targetTabCombo && targetTabCombo->count() > 0 && targetTabCombo->currentData().isValid();
        const int mode = sourceModeGroup ? sourceModeGroup->checkedId() : 0;
        const bool sourceReady = (mode != 2) || (appList && appList->currentItem() != nullptr);

        desktopSrcBtn->setEnabled(!recording && ffmpegOk);
        micSrcBtn->setEnabled(!recording && ffmpegOk);
        const bool supportsApp =
#if defined(__linux__)
            owner && Globals::gAudioBackend && Globals::gAudioBackend->supportsAppCapture();
#else
            false;
#endif
        appSrcBtn->setEnabled(!recording && ffmpegOk && supportsApp);
        if (appList)
        {
            appList->setEnabled(!recording && ffmpegOk);
        }
        if (refreshSourcesBtn)
        {
            refreshSourcesBtn->setEnabled(!recording && ffmpegOk);
        }
        targetTabCombo->setEnabled(!recording && ffmpegOk && hasTab);
        formatCombo->setEnabled(!recording && ffmpegOk);
        nameEdit->setEnabled(!recording && ffmpegOk);
        autoTrimCheck->setEnabled(!recording && ffmpegOk);
        recordBtn->setEnabled(ffmpegOk && (recording || (hasTab && sourceReady)));
        recordBtn->setText(recording ? tr("Stop Recording") : tr("Start Recording"));
        recordBtn->setIcon(QIcon::fromTheme(
            recording ? QStringLiteral("media-playback-stop") : QStringLiteral("media-record")));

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
        cleanupAppCapture();
        updateTimerStyle();
    }

    void RecorderDialog::closeEvent(QCloseEvent *event)
    {
        if (recording)
        {
            hide();
            stopRecording();
        }
        QDialog::closeEvent(event);
    }
} // namespace Soundux::Objects
#endif
