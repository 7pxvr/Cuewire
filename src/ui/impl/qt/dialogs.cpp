#if defined(SOUNDUX_UI_QT)
#include "dialogs.hpp"
#include "qt_window.hpp"
#include "ui_helpers.hpp"
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QShowEvent>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <core/global/globals.hpp>
#include <filesystem>
#include <helper/audio/audio.hpp>
#include <helper/misc/misc.hpp>
#include <helper/systeminfo/systeminfo.hpp>
#include <helper/ytdl/youtube-dl.hpp>
#include <thread>

namespace Soundux::Objects
{
    namespace
    {
        class DialogVolumeSlider : public QSlider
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

        void applySlimSliderStyle(QSlider *slider, const QPalette &pal)
        {
            const bool dark = pal.color(QPalette::Window).lightness() < 128;
            const QString trackCol = (dark ? QColor(QStringLiteral("#35393e"))
                                           : pal.color(QPalette::Mid).lighter(115))
                                         .name(QColor::HexRgb);
            const QString fillCol = pal.color(QPalette::Highlight).name(QColor::HexRgb);
            const QString handleCol =
                (dark ? QColor(QStringLiteral("#eff0f1")) : QColor(QStringLiteral("#ffffff"))).name(QColor::HexRgb);
            slider->setStyleSheet(QStringLiteral(
                "QSlider::groove:horizontal { height: 6px; background: %1; border-radius: 3px; }"
                "QSlider::sub-page:horizontal { height: 6px; background: %2; border-radius: 3px; }"
                "QSlider::add-page:horizontal { height: 6px; background: %1; border-radius: 3px; }"
                "QSlider::handle:horizontal { width: 14px; height: 14px; margin: -4px 0; border-radius: 7px; "
                "background: %3; border: 2px solid %2; }")
                                      .arg(trackCol, fillCol, handleCol));
        }

        class KeycapStripWidget : public QFrame
        {
            QString sequenceText;
            QString placeholderText;

          public:
            explicit KeycapStripWidget(const QString &placeholder, QWidget *parent = nullptr)
                : QFrame(parent), placeholderText(placeholder)
            {
                setFrameShape(QFrame::StyledPanel);
                setFrameShadow(QFrame::Sunken);
                setMinimumHeight(46);
            }

            void setSequence(const QString &seq)
            {
                sequenceText = seq.trimmed();
                update();
            }

          protected:
            void paintEvent(QPaintEvent *event) override
            {
                QFrame::paintEvent(event);
                QPainter p(this);
                p.setRenderHint(QPainter::Antialiasing, true);

                if (sequenceText.isEmpty())
                {
                    p.setPen(palette().color(QPalette::PlaceholderText));
                    p.drawText(contentsRect(), Qt::AlignCenter, placeholderText);
                    return;
                }

                const QStringList parts = sequenceText.split(QStringLiteral("+"), Qt::SkipEmptyParts);
                QFont capFont = font();
                capFont.setBold(true);
                p.setFont(capFont);
                const QFontMetrics fm(capFont);

                const int plusW = fm.horizontalAdvance(QStringLiteral("+")) + 10;
                const int capH = std::min(contentsRect().height() - 10, fm.height() + 10);
                int totalW = 0;
                std::vector<int> widths;
                widths.reserve(static_cast<std::size_t>(parts.size()));
                for (int i = 0; i < parts.size(); ++i)
                {
                    const int w = std::max(30, fm.horizontalAdvance(parts[i].trimmed()) + 16);
                    widths.push_back(w);
                    totalW += w;
                    if (i > 0)
                    {
                        totalW += plusW;
                    }
                }

                int x = contentsRect().left() + std::max(8, (contentsRect().width() - totalW) / 2);
                const int y = contentsRect().top() + (contentsRect().height() - capH) / 2;

                const QColor bgCol = palette().color(QPalette::Button);
                const QColor borderCol = palette().color(QPalette::Mid);
                const QColor textCol = palette().color(QPalette::ButtonText);
                const QColor plusCol = palette().color(QPalette::PlaceholderText);

                for (int i = 0; i < parts.size(); ++i)
                {
                    if (i > 0)
                    {
                        p.setPen(plusCol);
                        p.drawText(QRect(x, y, plusW, capH), Qt::AlignCenter, QStringLiteral("+"));
                        x += plusW;
                    }
                    const int w = widths[static_cast<std::size_t>(i)];
                    const QRectF r(static_cast<qreal>(x) + 0.5, static_cast<qreal>(y) + 0.5,
                                   static_cast<qreal>(w) - 1.0, static_cast<qreal>(capH) - 1.0);
                    p.setPen(QPen(borderCol, 1.0));
                    p.setBrush(bgCol);
                    p.drawRoundedRect(r, 5.0, 5.0);
                    p.setPen(textCol);
                    p.drawText(r, Qt::AlignCenter, parts[i].trimmed());
                    x += w;
                }
            }
        };

        QString formatDurationSeconds(std::int64_t totalSec)
        {
            if (totalSec <= 0)
            {
                return {};
            }
            const auto h = totalSec / 3600;
            const auto m = (totalSec % 3600) / 60;
            const auto s = totalSec % 60;
            if (h > 0)
            {
                return QStringLiteral("%1:%2:%3")
                    .arg(h)
                    .arg(m, 2, 10, QLatin1Char('0'))
                    .arg(s, 2, 10, QLatin1Char('0'));
            }
            return QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
        }

    } // namespace

    QIcon iconFromSpec(const std::string &iconSpec)
    {
        return QtUi::iconFromSpec(iconSpec);
    }

    // ======================== HotkeyDialog ========================

    HotkeyDialog::HotkeyDialog(const QString &targetLabel, const std::vector<int> &initialKeys, QWidget *parent,
                               std::optional<std::uint32_t> targetSoundId)
        : QDialog(parent), targetName(targetLabel), targetSoundId(targetSoundId), currentKeys(initialKeys)
    {
        setWindowTitle(tr("Set Hotkey"));
        setModal(true);
        setMinimumWidth(400);

        auto *layout = new QVBoxLayout(this);

        promptLabel = new QLabel(tr("Press a key combination for \"%1\":").arg(targetLabel), this);
        promptLabel->setWordWrap(true);
        layout->addWidget(promptLabel);

        auto *strip = new KeycapStripWidget(tr("Listening for keys..."), this);
        keycapStrip = strip;
        layout->addWidget(strip);

        conflictLabel = new QLabel(this);
        conflictLabel->setWordWrap(true);
        conflictLabel->setVisible(false);
        conflictLabel->setStyleSheet(QStringLiteral("color: #da4453;"));
        layout->addWidget(conflictLabel);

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
        if (key == Qt::Key_Escape && event->modifiers() == Qt::NoModifier)
        {
            reject();
            return;
        }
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

    void HotkeyDialog::updateConflictWarning(const std::string &seq)
    {
        if (!conflictLabel)
        {
            return;
        }
        if (seq.empty())
        {
            conflictLabel->setVisible(false);
            return;
        }

        QStringList conflicts;
        const auto checkGlobal = [&](const QString &label, const std::vector<int> &keys) {
            if ((!targetSoundId && label == targetName) || keys.empty())
            {
                return;
            }
            if (Globals::gHotKeys.getKeySequence(keys) == seq)
            {
                conflicts << label;
            }
        };
        checkGlobal(tr("Stop All Sounds"), Globals::gSettings.stopHotkey);
        checkGlobal(tr("Play Random Sound"), Globals::gSettings.randomHotkey);
        if (!Helpers::isWaylandSession() &&
            (targetSoundId || (targetName != tr("Push-to-Talk") && targetName != tr("Push-to-Talk Keys"))))
        {
            checkGlobal(tr("Push-to-Talk"), Globals::gSettings.pushToTalkKeys);
        }

        for (const auto &tab : Globals::gData.getTabs())
        {
            for (const auto &s : tab.sounds)
            {
                if (targetSoundId && s.id == *targetSoundId)
                {
                    continue;
                }
                const QString sName = QString::fromStdString(s.name);
                if (!s.hotkeys.empty() && Globals::gHotKeys.getKeySequence(s.hotkeys) == seq)
                {
                    conflicts << QStringLiteral("\"%1\" (%2)").arg(sName, QString::fromStdString(tab.name));
                }
            }
        }

        if (conflicts.isEmpty())
        {
            conflictLabel->setVisible(false);
        }
        else
        {
            conflictLabel->setText(tr("Already used by: %1").arg(conflicts.join(QStringLiteral(", "))));
            conflictLabel->setVisible(true);
        }
    }

    void HotkeyDialog::setRecordedKeys(const std::vector<int> &keys)
    {
        currentKeys = keys;
        const auto seq = Globals::gHotKeys.getKeySequence(keys);
        if (auto *strip = static_cast<KeycapStripWidget *>(keycapStrip))
        {
            strip->setSequence(QString::fromStdString(seq));
        }
        updateConflictWarning(seq);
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
        localSlider = new DialogVolumeSlider(Qt::Horizontal, this);
        localSlider->setRange(0, 100);
        localSlider->setValue(sound.localVolume.value_or(Globals::gSettings.localVolume));
        localSlider->setCursor(Qt::PointingHandCursor);
        applySlimSliderStyle(localSlider, palette());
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
        remoteSlider = new DialogVolumeSlider(Qt::Horizontal, this);
        remoteSlider->setRange(0, 100);
        remoteSlider->setValue(sound.remoteVolume.value_or(Globals::gSettings.remoteVolume));
        remoteSlider->setCursor(Qt::PointingHandCursor);
        applySlimSliderStyle(remoteSlider, palette());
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

    void CustomVolumeDialog::changeEvent(QEvent *event)
    {
        QDialog::changeEvent(event);
        if (event && event->type() == QEvent::PaletteChange)
        {
            if (localSlider)
            {
                applySlimSliderStyle(localSlider, palette());
            }
            if (remoteSlider)
            {
                applySlimSliderStyle(remoteSlider, palette());
            }
        }
    }

    // ======================== PassthroughDialog ========================

    PassthroughDialog::PassthroughDialog(QtWindow *owner, QWidget *parent) : QDialog(parent), owner(owner)
    {
        setWindowTitle(tr("App Passthrough"));
        setMinimumSize(420, 340);

        auto *layout = new QVBoxLayout(this);
        auto *desc = new QLabel(
            tr("Route audio from a running playback application through your selected Cuewire output."), this);
        desc->setWordWrap(true);
        layout->addWidget(desc);

        appList = new QListWidget(this);
        appList->setIconSize(QSize(24, 24));
        appList->setAlternatingRowColors(true);
        layout->addWidget(appList);

        auto *btnRow = new QHBoxLayout();
        toggleButton = new QPushButton(tr("Pass Through"), this);
        toggleButton->setEnabled(false);
        stopAllButton = new QPushButton(tr("Stop All"), this);
        stopAllButton->setEnabled(false);
        auto *refreshBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("view-refresh")), tr("Refresh"), this);
        auto *closeBtn = new QPushButton(tr("Close"), this);

        btnRow->addWidget(toggleButton);
        btnRow->addWidget(stopAllButton);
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
        connect(stopAllButton, &QPushButton::clicked, this, [this] {
            if (this->owner)
            {
                this->owner->stopAllPassthroughFromUi();
            }
            else if (Globals::gAudioBackend)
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

        if (stopAllButton)
        {
            stopAllButton->setEnabled(!active.empty());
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
        setWindowTitle(tr("Downloader (yt-dlp)"));
        setMinimumWidth(500);

        auto *layout = new QVBoxLayout(this);
        layout->setSpacing(10);
        layout->setSizeConstraint(QLayout::SetMinimumSize);

        if (!Globals::gYtdl.available())
        {
            auto *warn = new QLabel(
                tr("yt-dlp and ffmpeg are not installed. Install both to download audio."), this);
            warn->setWordWrap(true);
            warn->setFrameShape(QFrame::StyledPanel);
            warn->setMargin(8);
            layout->addWidget(warn);
        }

        auto *urlRow = new QHBoxLayout();
        urlEdit = new QLineEdit(this);
        urlEdit->setPlaceholderText(tr("Paste media URL..."));
        urlEdit->setClearButtonEnabled(true);
        urlEdit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        urlEdit->setEnabled(Globals::gYtdl.available());
        fetchButton = new QPushButton(tr("Fetch Info"), this);
        fetchButton->setEnabled(Globals::gYtdl.available());
        urlRow->addWidget(urlEdit, 1);
        urlRow->addWidget(fetchButton);
        layout->addLayout(urlRow);

        mediaInfoGroup = new QGroupBox(tr("Media Info"), this);
        mediaInfoGroup->setVisible(false);
        mediaInfoGroup->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
        auto *infoLayout = new QVBoxLayout(mediaInfoGroup);
        infoLayout->setSpacing(2);
        infoTitleLabel = new QLabel(mediaInfoGroup);
        QFont itf = infoTitleLabel->font();
        itf.setBold(true);
        infoTitleLabel->setFont(itf);
        infoTitleLabel->setWordWrap(true);
        infoTitleLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        infoMetaLabel = new QLabel(mediaInfoGroup);
        infoMetaLabel->setForegroundRole(QPalette::PlaceholderText);
        infoMetaLabel->setWordWrap(true);
        infoMetaLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        infoLayout->addWidget(infoTitleLabel);
        infoLayout->addWidget(infoMetaLabel);
        layout->addWidget(mediaInfoGroup);

        auto *outputGroup = new QGroupBox(tr("Output"), this);
        outputGroup->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        auto *outForm = new QFormLayout(outputGroup);
        outForm->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
        outForm->setVerticalSpacing(7);

        targetTabCombo = new QComboBox(outputGroup);
        targetTabCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        outForm->addRow(tr("Target Tab:"), targetTabCombo);

        filenameEdit = new QLineEdit(outputGroup);
        filenameEdit->setPlaceholderText(tr("Leave empty to use video title"));
        filenameEdit->setClearButtonEnabled(true);
        filenameEdit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        outForm->addRow(tr("File Name:"), filenameEdit);

        auto *rangeRow = new QHBoxLayout();
        rangeRow->setContentsMargins(0, 0, 0, 0);
        rangeRow->setSpacing(6);
        startRangeEdit = new QLineEdit(outputGroup);
        startRangeEdit->setPlaceholderText(tr("00:00"));
        startRangeEdit->setMaximumWidth(90);
        startRangeEdit->setToolTip(tr("Optional start timestamp (e.g. 00:12 or 12)"));
        endRangeEdit = new QLineEdit(outputGroup);
        endRangeEdit->setPlaceholderText(tr("00:15"));
        endRangeEdit->setMaximumWidth(90);
        endRangeEdit->setToolTip(tr("Optional end timestamp (e.g. 00:16 or 16)"));
        rangeRow->addWidget(startRangeEdit);
        rangeRow->addWidget(new QLabel(QStringLiteral("–"), outputGroup));
        rangeRow->addWidget(endRangeEdit);
        rangeRow->addStretch(1);
        outForm->addRow(tr("Clip Range:"), rangeRow);

        openTrimCheck = new QCheckBox(tr("Open in Trim Editor when done"), outputGroup);
        outForm->addRow(QString(), openTrimCheck);
        layout->addWidget(outputGroup);

        progressBar = new QProgressBar(this);
        progressBar->setRange(0, 100);
        progressBar->setVisible(false);
        layout->addWidget(progressBar);

        statusLabel = new QLabel(this);
        statusLabel->setForegroundRole(QPalette::PlaceholderText);
        statusLabel->setWordWrap(true);
        statusLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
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

        connect(urlEdit, &QLineEdit::textChanged, this, [this](const QString &text) {
            if (text.trimmed().isEmpty())
            {
                pendingTitle.clear();
                if (filenameEdit && filenameEdit->text().trimmed() == lastAutoFilledTitle)
                {
                    filenameEdit->clear();
                }
                lastAutoFilledTitle.clear();
                if (mediaInfoGroup)
                {
                    mediaInfoGroup->setVisible(false);
                }
            }
        });
        connect(urlEdit, &QLineEdit::returnPressed, this, [this] {
            if (fetchButton && fetchButton->isEnabled())
            {
                fetchButton->click();
            }
        });

        connect(fetchButton, &QPushButton::clicked, this, [this] {
            const auto url = urlEdit->text().trimmed().toStdString();
            if (url.empty() || busy || !this->owner)
            {
                return;
            }
            setBusy(true, false);
            mediaInfoGroup->setVisible(false);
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
                        guard->infoTitleLabel->setText(guard->pendingTitle);
                        guard->infoTitleLabel->setToolTip(guard->pendingTitle);

                        QStringList metaParts;
                        if (info->contains("uploader") && (*info)["uploader"].is_string())
                        {
                            metaParts << QString::fromStdString((*info)["uploader"].get<std::string>());
                        }
                        if (info->contains("duration") && (*info)["duration"].is_number())
                        {
                            const QString dur = formatDurationSeconds((*info)["duration"].get<std::int64_t>());
                            if (!dur.isEmpty())
                            {
                                metaParts << tr("Duration %1").arg(dur);
                            }
                        }
                        guard->infoMetaLabel->setText(metaParts.join(QStringLiteral(" · ")));
                        guard->infoMetaLabel->setVisible(!metaParts.isEmpty());
                        guard->mediaInfoGroup->setVisible(true);

                        const QString curName = guard->filenameEdit->text().trimmed();
                        if (curName.isEmpty() || curName == guard->lastAutoFilledTitle)
                        {
                            guard->filenameEdit->setText(guard->pendingTitle);
                            guard->filenameEdit->setCursorPosition(0);
                            guard->lastAutoFilledTitle = guard->pendingTitle;
                        }

                        if (auto *lay = guard->layout())
                        {
                            lay->activate();
                            const int targetW = std::max(guard->width(), guard->minimumWidth());
                            const int targetH = lay->hasHeightForWidth() ? lay->totalHeightForWidth(targetW)
                                                                         : guard->sizeHint().height();
                            guard->resize(targetW, std::max(targetH, guard->minimumSizeHint().height()));
                        }
                    }
                    else
                    {
                        guard->statusLabel->setText(tr("Could not fetch media info — check URL or yt-dlp"));
                        guard->statusLabel->setVisible(true);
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
            if (!targetTabCombo || !targetTabCombo->currentData().isValid())
            {
                const QString msg = tr("Add or select a folder tab first before downloading");
                statusLabel->setText(msg);
                statusLabel->setVisible(true);
                this->owner->showStatusMessage(msg, true);
                return;
            }
            const auto targetTabId = targetTabCombo->currentData().toUInt();
            auto tab = Globals::gData.getTab(targetTabId);
            if (!tab)
            {
                const QString msg = tr("Selected folder tab no longer exists");
                statusLabel->setText(msg);
                statusLabel->setVisible(true);
                this->owner->showStatusMessage(msg, true);
                refreshTargetTab();
                return;
            }

            const QString startStr = startRangeEdit->text().trimmed();
            const QString endStr = endRangeEdit->text().trimmed();
            static const QRegularExpression tsRe(QStringLiteral("^([0-9]+:){0,2}[0-9]+(\\.[0-9]+)?$"));
            if ((!startStr.isEmpty() && !tsRe.match(startStr).hasMatch()) ||
                (!endStr.isEmpty() && !tsRe.match(endStr).hasMatch()))
            {
                statusLabel->setText(tr("Invalid clip range format (use SS or MM:SS, e.g. 00:12)"));
                statusLabel->setVisible(true);
                return;
            }

            YoutubeDl::DownloadOptions opts;
            opts.targetDir = tab->path;
            opts.customFilename = filenameEdit->text().trimmed().toStdString();
            opts.startTime = startStr.toStdString();
            opts.endTime = endStr.toStdString();
            const bool openTrim = openTrimCheck && openTrimCheck->isChecked();

            setBusy(true, true);
            progressBar->setRange(0, 0);
            progressBar->setVisible(true);
            statusLabel->setText(tr("Starting download..."));
            statusLabel->setVisible(true);
            const auto title = !opts.customFilename.empty() ? QString::fromStdString(opts.customFilename) : pendingTitle;

            QPointer<DownloaderDialog> guard(this);
            auto alive = this->owner->lifetimeToken();
            auto *ownerPtr = this->owner;
            std::thread([guard, alive, ownerPtr, url, opts, targetTabId, title, openTrim] {
                std::string savedPath;
                const bool ok = Globals::gYtdl.download(url, opts, &savedPath);
                if (!alive || !alive->load() || !ownerPtr)
                {
                    return;
                }
                ownerPtr->invokeOnMainThread([guard, alive, ownerPtr, ok, targetTabId, title, savedPath, openTrim] {
                    if (!alive || !alive->load())
                    {
                        return;
                    }
                    if (guard)
                    {
                        guard->setBusy(false);
                        guard->progressBar->setVisible(false);
                        if (ok)
                        {
                            guard->statusLabel->setVisible(false);
                            guard->urlEdit->clear();
                            guard->filenameEdit->clear();
                            guard->startRangeEdit->clear();
                            guard->endRangeEdit->clear();
                            guard->mediaInfoGroup->setVisible(false);
                            guard->pendingTitle.clear();
                            guard->lastAutoFilledTitle.clear();
                        }
                        else
                        {
                            guard->statusLabel->setText(QObject::tr("Download failed or cancelled — check URL or clip range"));
                            guard->statusLabel->setVisible(true);
                        }
                    }
                    if (ok)
                    {
                        ownerPtr->refreshTabById(targetTabId);
                        ownerPtr->showStatusMessage(
                            title.isEmpty() ? QObject::tr("Download completed")
                                            : QObject::tr("Downloaded: %1").arg(title),
                            false);
                        if (openTrim && !savedPath.empty())
                        {
                            if (auto refreshedTab = Globals::gData.getTab(targetTabId))
                            {
                                for (const auto &s : refreshedTab->sounds)
                                {
                                    if (s.path == savedPath)
                                    {
                                        ownerPtr->openTrimDialog(s);
                                        break;
                                    }
                                }
                            }
                        }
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
        refreshTargetTab();
    }

    void DownloaderDialog::showEvent(QShowEvent *event)
    {
        QDialog::showEvent(event);
        refreshTargetTab();
        if (urlEdit && urlEdit->text().trimmed().isEmpty() && !busy && Globals::gYtdl.available())
        {
            if (auto *cb = QApplication::clipboard())
            {
                const QString clip = cb->text().trimmed();
                if (!clip.contains(QLatin1Char('\n')) && !clip.contains(QLatin1Char('\r')) &&
                    (clip.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) ||
                     clip.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)))
                {
                    const QUrl parsed(clip);
                    if (parsed.isValid() && !parsed.host().isEmpty())
                    {
                        urlEdit->setText(clip);
                        urlEdit->selectAll();
                        urlEdit->setFocus();
                    }
                }
            }
        }
    }

    void DownloaderDialog::refreshTargetTab()
    {
        if (!targetTabCombo)
        {
            return;
        }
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

        const bool hasTab = targetTabCombo->count() > 0;
        targetTabCombo->setEnabled(Globals::gYtdl.available() && !busy && hasTab);
        if (downloadButton)
        {
            downloadButton->setEnabled(Globals::gYtdl.available() && !busy && hasTab);
        }
    }

    void DownloaderDialog::setBusy(bool state, bool cancellable)
    {
        busy = state;
        const bool avail = Globals::gYtdl.available();
        const bool hasTab = targetTabCombo && targetTabCombo->count() > 0;
        urlEdit->setEnabled(avail && !busy);
        fetchButton->setEnabled(avail && !busy);
        if (targetTabCombo)
        {
            targetTabCombo->setEnabled(avail && !busy && hasTab);
        }
        if (filenameEdit)
        {
            filenameEdit->setEnabled(avail && !busy);
        }
        if (startRangeEdit)
        {
            startRangeEdit->setEnabled(avail && !busy);
        }
        if (endRangeEdit)
        {
            endRangeEdit->setEnabled(avail && !busy);
        }
        if (openTrimCheck)
        {
            openTrimCheck->setEnabled(avail && !busy);
        }
        downloadButton->setEnabled(avail && !busy && hasTab);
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

} // namespace Soundux::Objects
#endif
