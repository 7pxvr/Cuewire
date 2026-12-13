#if defined(SOUNDUX_UI_QT)
#include "soundpad_dialogs.hpp"
#include "qt_window.hpp"
#include "ui_helpers.hpp"
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QProcess>
#include <QPushButton>
#include <QShortcut>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <core/global/globals.hpp>
#include <filesystem>
#include <helper/audio/audio.hpp>
#include <helper/misc/misc.hpp>
#include <thread>

namespace Soundux::Objects
{
    namespace
    {
        using QtUi::makeUniqueOutputPath;

        QString formatDurationSec(std::uint64_t ms)
        {
            const double sec = static_cast<double>(ms) / 1000.0;
            return QString::number(sec, 'f', 2) + QStringLiteral("s");
        }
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
        const int leftEdge = 12;
        const int rightEdge = std::max(leftEdge, width() - 12);
        const bool startVisible = (sx >= leftEdge && sx <= rightEdge);
        const bool endVisible = (ex >= leftEdge && ex <= rightEdge);
        if (startVisible && std::abs(x - sx) <= 10)
        {
            dragTarget = DragTarget::Start;
            applyDragX(x);
        }
        else if (endVisible && std::abs(x - ex) <= 10)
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
            const int leftEdge = 12;
            const int rightEdge = std::max(leftEdge, width() - 12);
            const bool startVisible = (sx >= leftEdge && sx <= rightEdge);
            const bool endVisible = (ex >= leftEdge && ex <= rightEdge);
            if ((startVisible && std::abs(x - sx) <= 10) || (endVisible && std::abs(x - ex) <= 10))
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

        const int rawStartX = msToX(startMs);
        const int rawEndX = msToX(endMs);
        const int startX = std::clamp(rawStartX, area.left(), area.right());
        const int endX = std::clamp(rawEndX, area.left(), area.right());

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

        if (rawStartX >= area.left() && rawStartX <= area.right())
        {
            drawHandle(rawStartX, QStringLiteral("S"), startMs, false);
        }
        if (rawEndX >= area.left() && rawEndX <= area.right())
        {
            drawHandle(rawEndX, QStringLiteral("E"), endMs, true);
        }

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
        previewBtn = new QPushButton(QtUi::uiIcon(QStringLiteral("media-playback-start")),
                                     tr("Preview Selection"), this);
        previewBtn->setEnabled(false);
        loopBtn = new QPushButton(QtUi::uiIcon(QStringLiteral("media-playlist-repeat")), tr("Loop"), this);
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
                    previewBtn->setIcon(QtUi::uiIcon(QStringLiteral("media-playback-start")));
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
            previewBtn->setIcon(QtUi::uiIcon(QStringLiteral("media-playback-stop")));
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
            previewBtn->setIcon(QtUi::uiIcon(QStringLiteral("media-playback-start")));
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

} // namespace Soundux::Objects
#endif
