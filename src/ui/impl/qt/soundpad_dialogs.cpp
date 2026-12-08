#if defined(SOUNDUX_UI_QT)
#include "soundpad_dialogs.hpp"
#include "qt_window.hpp"
#include <QAbstractItemView>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QProcess>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <core/global/globals.hpp>
#include <filesystem>
#include <helper/audio/audio.hpp>
#include <helper/misc/misc.hpp>
#include <map>
#include <set>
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
    } // namespace

    // ======================== WaveformWidget ========================

    WaveformWidget::WaveformWidget(QWidget *parent) : QWidget(parent)
    {
        setMinimumSize(460, 140);
        setMouseTracking(true);
    }

    int WaveformWidget::msToX(std::uint64_t ms) const
    {
        const int usable = std::max(1, width() - 16);
        if (durationMs == 0)
        {
            return 8;
        }
        const double ratio = std::clamp(static_cast<double>(ms) / static_cast<double>(durationMs), 0.0, 1.0);
        return 8 + static_cast<int>(std::round(ratio * usable));
    }

    std::uint64_t WaveformWidget::xToMs(int x) const
    {
        const int usable = std::max(1, width() - 16);
        const double ratio = std::clamp(static_cast<double>(x - 8) / static_cast<double>(usable), 0.0, 1.0);
        return static_cast<std::uint64_t>(std::round(ratio * static_cast<double>(durationMs)));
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
        update();
        emit rangeChanged(startMs, endMs);
    }

    void WaveformWidget::mousePressEvent(QMouseEvent *event)
    {
        if (event->button() != Qt::LeftButton || durationMs == 0)
        {
            QWidget::mousePressEvent(event);
            return;
        }

        const int x = static_cast<int>(event->position().x());
        const int sx = msToX(startMs);
        const int ex = msToX(endMs);
        dragTarget = (std::abs(x - sx) <= std::abs(x - ex)) ? DragTarget::Start : DragTarget::End;
        applyDragX(x);
    }

    void WaveformWidget::mouseMoveEvent(QMouseEvent *event)
    {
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
            if (std::abs(x - sx) <= 8 || std::abs(x - ex) <= 8)
            {
                setCursor(Qt::SizeHorCursor);
            }
            else
            {
                unsetCursor();
            }
        }
    }

    void WaveformWidget::mouseReleaseEvent(QMouseEvent *event)
    {
        if (event->button() == Qt::LeftButton && dragTarget != DragTarget::None)
        {
            dragTarget = DragTarget::None;
            update();
            return;
        }
        QWidget::mouseReleaseEvent(event);
    }

    void WaveformWidget::paintEvent(QPaintEvent *)
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, false);

        const QRect area = rect().adjusted(8, 8, -8, -8);
        p.fillRect(rect(), palette().color(QPalette::Base));
        p.setPen(palette().color(QPalette::Mid));
        p.drawRect(rect().adjusted(0, 0, -1, -1));

        if (peaks.empty() || durationMs == 0 || area.width() <= 0 || area.height() <= 0)
        {
            p.setPen(palette().color(QPalette::PlaceholderText));
            p.drawText(rect(), Qt::AlignCenter, tr("No waveform data"));
            return;
        }

        const int startX = msToX(startMs);
        const int endX = msToX(endMs);

        // Highlight active region
        QColor activeBg = palette().color(QPalette::Highlight);
        activeBg.setAlpha(35);
        if (endX > startX)
        {
            p.fillRect(QRect(startX, area.top(), endX - startX, area.height()), activeBg);
        }

        // Draw center axis
        const int midY = area.center().y();
        p.setPen(palette().color(QPalette::Midlight));
        p.drawLine(area.left(), midY, area.right(), midY);

        // Draw peak bars
        const int halfH = std::max(2, area.height() / 2 - 4);
        const QColor activeWave = palette().color(QPalette::Highlight);
        const QColor mutedWave = palette().color(QPalette::Mid);

        const int barCount = static_cast<int>(peaks.size());
        for (int i = 0; i < area.width(); ++i)
        {
            const std::size_t idx = std::min<std::size_t>(
                peaks.size() - 1, static_cast<std::size_t>((i * barCount) / std::max(1, area.width())));
            const int px = area.left() + i;
            const int barH = std::max(1, static_cast<int>(std::round(peaks[idx] * static_cast<float>(halfH))));
            const bool inside = (px >= startX && px <= endX);
            p.setPen(inside ? activeWave : mutedWave);
            p.drawLine(px, midY - barH, px, midY + barH);
        }

        // Draw Start / End handles
        auto drawHandle = [&](int hx, const QString &tag, bool alignRight) {
            QColor lineCol = palette().color(QPalette::Highlight).darker(115);
            p.setPen(QPen(lineCol, 2));
            p.drawLine(hx, area.top(), hx, area.bottom());

            QRect flag(alignRight ? hx - 16 : hx, area.top(), 16, 14);
            p.fillRect(flag, lineCol);
            p.setPen(palette().color(QPalette::HighlightedText));
            p.drawText(flag, Qt::AlignCenter, tag);
        };

        drawHandle(startX, QStringLiteral("S"), false);
        drawHandle(endX, QStringLiteral("E"), true);
    }

    // ======================== TrimDialog ========================

    TrimDialog::TrimDialog(QtWindow *ownerWindow, const Sound &targetSound, QWidget *parent)
        : QDialog(parent), owner(ownerWindow), sound(targetSound)
    {
        setWindowTitle(tr("Trim / Clip Editor - %1").arg(QString::fromStdString(sound.name)));
        setModal(true);
        setMinimumWidth(540);

        auto *layout = new QVBoxLayout(this);

        statusLabel = new QLabel(tr("Loading waveform..."), this);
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
        resetBtn = new QPushButton(tr("Reset Trim"), this);
        exportBtn = new QPushButton(tr("Export Trimmed Copy..."), this);
        ffmpegAvailable = Helpers::run("ffmpeg", {"-version"});
        exportBtn->setEnabled(false);
        if (!ffmpegAvailable)
        {
            exportBtn->setToolTip(tr("Requires ffmpeg in PATH"));
        }

        actionRow->addWidget(previewBtn);
        actionRow->addWidget(resetBtn);
        actionRow->addWidget(exportBtn);
        actionRow->addStretch(1);
        layout->addLayout(actionRow);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
        QPushButton *saveBtn = buttons->button(QDialogButtonBox::Save);
        if (saveBtn)
        {
            saveBtn->setEnabled(false);
        }
        layout->addWidget(buttons);

        previewTimer = new QTimer(this);
        previewTimer->setInterval(100);
        connect(previewTimer, &QTimer::timeout, this, [this] {
            if (!previewPlayingId)
            {
                previewTimer->stop();
                return;
            }
            bool stillPlaying = false;
            for (const auto &ps : Globals::gAudio.getPlayingSounds())
            {
                if (ps.id == *previewPlayingId)
                {
                    stillPlaying = true;
                    break;
                }
            }
            if (!stillPlaying)
            {
                previewPlayingId.reset();
                previewTimer->stop();
                previewBtn->setText(tr("Preview Selection"));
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
                return;
            }
            Sound draft = sound;
            draft.startMs = selectedStartMs();
            draft.endMs = selectedEndMs();
            if (auto ps = Globals::gAudio.play(draft, std::nullopt, true))
            {
                previewPlayingId = ps->id;
                previewBtn->setText(tr("Stop Preview"));
                previewTimer->start();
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

            QStringList args = {QStringLiteral("-y")};
            if (startOpt && *startOpt > 0)
            {
                args << QStringLiteral("-ss") << QString::number(static_cast<double>(*startOpt) / 1000.0, 'f', 3);
            }
            if (endOpt && *endOpt > 0)
            {
                args << QStringLiteral("-to") << QString::number(static_cast<double>(*endOpt) / 1000.0, 'f', 3);
            }
            args << QStringLiteral("-i") << QString::fromStdString(sound.path)
                 << QString::fromStdString(destPath.u8string());

            exportBtn->setEnabled(false);
            statusLabel->setText(tr("Exporting %1...").arg(QString::fromStdString(destPath.filename().u8string())));

            QPointer<TrimDialog> guard(this);
            auto alive = owner ? owner->lifetimeToken() : nullptr;
            std::thread([guard, alive, args, destPath, ownerPtr = owner] {
                QProcess proc;
                proc.start(QStringLiteral("ffmpeg"), args);
                const bool ok = proc.waitForStarted(5000) && proc.waitForFinished(-1) &&
                                proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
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
                    guard->exportBtn->setEnabled(guard->ffmpegAvailable);
                    if (saveBtnGuard)
                    {
                        saveBtnGuard->setEnabled(true);
                    }

                    guard->waveform->setWaveform(std::move(peaks), totalMs);
                    guard->waveform->setRangeMs(initStart, initEnd);
                    guard->syncFromWaveform(initStart, initEnd);
                    guard->statusLabel->setText(tr("Drag Start (S) / End (E) markers or adjust timestamps below"));
                });
            }
        }).detach();
    }

    TrimDialog::~TrimDialog()
    {
        stopPreview();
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
        if (previewBtn)
        {
            previewBtn->setText(tr("Preview Selection"));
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
        showUnboundCheck = new QCheckBox(tr("Show sounds without hotkeys"), this);
        topRow->addWidget(filterEdit, 1);
        topRow->addWidget(showUnboundCheck);
        layout->addLayout(topRow);

        tree = new QTreeWidget(this);
        tree->setColumnCount(4);
        tree->setHeaderLabels({tr("Action / Sound"), tr("Tab"), tr("Hotkey"), tr("Status")});
        tree->setRootIsDecorated(false);
        tree->setAlternatingRowColors(true);
        tree->setUniformRowHeights(true);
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

        tree->clear();
        for (const auto &e : entries)
        {
            if (e.kind == QLatin1String("sound") && e.keys.empty() && !showUnbound)
            {
                continue;
            }
            if (!filter.isEmpty() && !e.label.toLower().contains(filter) && !e.tabName.toLower().contains(filter) &&
                !e.seq.toLower().contains(filter))
            {
                continue;
            }

            auto *item = new QTreeWidgetItem(tree);
            item->setText(0, e.label);
            item->setText(1, e.tabName);
            item->setText(2, e.seq.isEmpty() ? tr("Not set") : e.seq);

            const bool isWaylandPtt = (e.kind == QLatin1String("ptt") && Helpers::isWaylandSession());
            if (isWaylandPtt)
            {
                item->setText(3, tr("Unavailable on Wayland"));
                item->setForeground(3, palette().brush(QPalette::Disabled, QPalette::Text));
                const QString note =
                    tr("Synthetic Push-to-Talk key simulation is unavailable on Wayland (XTest is unavailable)");
                item->setToolTip(0, note);
                item->setToolTip(3, note);
            }
            else
            {
                const bool hasConflict = !e.seq.isEmpty() && seqCounts[e.seq] > 1;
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
        setMinimumWidth(460);

        auto *layout = new QVBoxLayout(this);
        auto *form = new QFormLayout();

        auto *sourceRow = new QHBoxLayout();
        sourceRow->setContentsMargins(0, 0, 0, 0);
        sourceRow->setSpacing(4);
        sourceCombo = new QComboBox(this);
        sourceCombo->setMaxVisibleItems(15);
        if (auto *popupView = sourceCombo->view())
        {
            popupView->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        }
        refreshSourcesBtn = new QToolButton(this);
        refreshSourcesBtn->setIcon(QIcon::fromTheme(QStringLiteral("view-refresh")));
        refreshSourcesBtn->setAutoRaise(true);
        refreshSourcesBtn->setToolTip(tr("Refresh audio sources and running apps"));
        connect(refreshSourcesBtn, &QToolButton::clicked, this, &RecorderDialog::populateSources);
        populateSources();
        sourceRow->addWidget(sourceCombo, 1);
        sourceRow->addWidget(refreshSourcesBtn);
        form->addRow(tr("Input Source:"), sourceRow);

        ffmpegAvailable = Helpers::run("ffmpeg", {"-version"});

        formatCombo = new QComboBox(this);
        formatCombo->addItem(tr("OGG Vorbis (.ogg)"), QStringLiteral(".ogg"));
        formatCombo->addItem(tr("WAV (.wav)"), QStringLiteral(".wav"));
        formatCombo->addItem(tr("MP3 (.mp3)"), QStringLiteral(".mp3"));
        formatCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        form->addRow(tr("Format:"), formatCombo);

        nameEdit = new QLineEdit(this);
        nameEdit->setText(QStringLiteral("Recording %1").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss"))));
        form->addRow(tr("File Name:"), nameEdit);

        targetTabLabel = new QLabel(this);
        form->addRow(tr("Target Tab:"), targetTabLabel);

        layout->addLayout(form);

        auto *timerRow = new QHBoxLayout();
        timerLabel = new QLabel(QStringLiteral("00:00"), this);
        QFont tf = timerLabel->font();
        tf.setBold(true);
        tf.setPointSize(tf.pointSize() + 4);
        timerLabel->setFont(tf);
        statusLabel = new QLabel(this);
        timerRow->addWidget(timerLabel);
        timerRow->addSpacing(12);
        timerRow->addWidget(statusLabel, 1);
        layout->addLayout(timerRow);

        auto *btnRow = new QHBoxLayout();
        recordBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("media-record")), tr("Start Recording"), this);
        trimBtn = new QPushButton(tr("Trim Recording..."), this);
        trimBtn->setEnabled(false);
        auto *closeBtn = new QPushButton(tr("Close"), this);

        btnRow->addWidget(recordBtn);
        btnRow->addWidget(trimBtn);
        btnRow->addStretch(1);
        btnRow->addWidget(closeBtn);
        layout->addLayout(btnRow);

        process = new QProcess(this);
        process->setProcessChannelMode(QProcess::MergedChannels);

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

                    if (status == QProcess::NormalExit && (exitCode == 0 || exitCode == 255))
                    {
                        for (const auto &t : Globals::gData.getTabs())
                        {
                            std::error_code ec;
                            if (t.path == targetTabPath || std::filesystem::equivalent(t.path, targetTabPath, ec))
                            {
                                owner->refreshTabById(t.id);
                                break;
                            }
                        }
                        trimBtn->setEnabled(!lastRecordedPath.empty());
                        statusLabel->setText(tr("Saved recording to tab"));
                        nameEdit->setText(QStringLiteral("Recording %1")
                                              .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss"))));
                    }
                    else
                    {
                        lastRecordedPath.clear();
                        trimBtn->setEnabled(false);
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

        connect(trimBtn, &QPushButton::clicked, this, [this] {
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
        });

        connect(closeBtn, &QPushButton::clicked, this, &QDialog::close);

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

    void RecorderDialog::populateSources()
    {
        const QString prevData = sourceCombo->currentData().toString();
        const bool oldBlocked = sourceCombo->blockSignals(true);
        sourceCombo->clear();

        auto [defaultSink, sinkOk] = Helpers::getResultCompact("pactl", {"get-default-sink"});
        defaultSink = trimWhitespace(defaultSink);
        if (sinkOk && !defaultSink.empty())
        {
            sourceCombo->addItem(QIcon::fromTheme(QStringLiteral("audio-speakers")),
                                 tr("Desktop Audio (Default Output Monitor)"),
                                 QStringLiteral("pulse:") + QString::fromStdString(defaultSink + ".monitor"));
        }

        auto [defaultSrc, srcOk] = Helpers::getResultCompact("pactl", {"get-default-source"});
        defaultSrc = trimWhitespace(defaultSrc);
        if (srcOk && !defaultSrc.empty())
        {
            sourceCombo->addItem(QIcon::fromTheme(QStringLiteral("audio-input-microphone")),
                                 tr("Microphone (Default Input)"),
                                 QStringLiteral("pulse:") + QString::fromStdString(defaultSrc));
        }

        sourceCombo->addItem(QIcon::fromTheme(QStringLiteral("audio-input-microphone")),
                             tr("System Default Capture"), QStringLiteral("pulse:default"));

#if defined(__linux__)
        if (owner && Globals::gAudioBackend && Globals::gAudioBackend->supportsAppCapture())
        {
            const auto apps = owner->fetchPlaybackApps();
            std::set<std::string> seenApps;
            bool addedSeparator = false;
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
                if (!addedSeparator)
                {
                    sourceCombo->insertSeparator(sourceCombo->count());
                    addedSeparator = true;
                }
                QIcon icon = resolveAppIcon(app->appIcon);
                if (icon.isNull())
                {
                    icon = QIcon::fromTheme(QStringLiteral("audio-x-generic"));
                }
                const QString label = tr("App: %1").arg(QString::fromStdString(app->name));
                const QString spec = QStringLiteral("app:") + QString::fromStdString(app->application);
                sourceCombo->addItem(icon, label, spec);
            }
        }
#endif

        int restoreIdx = prevData.isEmpty() ? -1 : sourceCombo->findData(prevData);
        if (restoreIdx < 0 && sourceCombo->count() > 0)
        {
            restoreIdx = 0;
        }
        if (restoreIdx >= 0)
        {
            sourceCombo->setCurrentIndex(restoreIdx);
        }
        sourceCombo->blockSignals(oldBlocked);
    }

    void RecorderDialog::refresh()
    {
        if (!recording)
        {
            populateSources();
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
        const auto tab = Globals::gData.getTabs().empty() ? std::optional<Tab>{}
                                                          : Globals::gData.getTab(Globals::gSettings.selectedTab);
        const bool hasTab = tab.has_value() && !Globals::gData.isOnFavorites;
        if (hasTab)
        {
            targetTabLabel->setText(QString::fromStdString(tab->name));
        }
        else
        {
            targetTabLabel->setText(tr("Select a folder tab first"));
        }

        sourceCombo->setEnabled(!recording && ffmpegOk);
        if (refreshSourcesBtn)
        {
            refreshSourcesBtn->setEnabled(!recording && ffmpegOk);
        }
        formatCombo->setEnabled(!recording && ffmpegOk);
        nameEdit->setEnabled(!recording && ffmpegOk);
        recordBtn->setEnabled(ffmpegOk && (recording || hasTab));
        recordBtn->setText(recording ? tr("Stop Recording") : tr("Start Recording"));
        recordBtn->setIcon(QIcon::fromTheme(
            recording ? QStringLiteral("media-playback-stop") : QStringLiteral("media-record")));

        if (!ffmpegOk)
        {
            statusLabel->setText(tr("ffmpeg is required for recording"));
        }
    }

    void RecorderDialog::startRecording()
    {
        auto tab = Globals::gData.getTab(Globals::gSettings.selectedTab);
        if (!tab || Globals::gData.isOnFavorites)
        {
            statusLabel->setText(tr("Select a folder tab first"));
            return;
        }

        const QString sourceSpec = sourceCombo->currentData().toString();
        if (sourceSpec.isEmpty())
        {
            statusLabel->setText(tr("No input source selected"));
            return;
        }

        QString pulseInput;
        if (sourceSpec.startsWith(QStringLiteral("app:")))
        {
#if defined(__linux__)
            const std::string appId = sourceSpec.mid(4).toStdString();
            auto app = Globals::gAudioBackend ? Globals::gAudioBackend->getPlaybackApp(appId) : nullptr;
            if (!app)
            {
                statusLabel->setText(tr("Selected app is no longer playing audio"));
                populateSources();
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
        else if (sourceSpec.startsWith(QStringLiteral("pulse:")))
        {
            pulseInput = sourceSpec.mid(6);
        }
        else
        {
            pulseInput = sourceSpec;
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

        targetTabPath = tab->path;
        lastRecordedPath = outPath.u8string();
        trimBtn->setEnabled(false);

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
        process->write("q\n");
        process->closeWriteChannel();
        if (!process->waitForFinished(2500))
        {
            process->terminate();
            if (!process->waitForFinished(1500))
            {
                process->kill();
                process->waitForFinished(1500);
            }
        }
        cleanupAppCapture();
        updateTimerStyle();
    }

    void RecorderDialog::closeEvent(QCloseEvent *event)
    {
        if (recording)
        {
            stopRecording();
        }
        QDialog::closeEvent(event);
    }
} // namespace Soundux::Objects
#endif
