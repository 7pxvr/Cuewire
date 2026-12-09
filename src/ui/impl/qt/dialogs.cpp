#if defined(SOUNDUX_UI_QT)
#include "dialogs.hpp"
#include "qt_window.hpp"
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

        class ElidedLabel : public QLabel
        {
          public:
            explicit ElidedLabel(const QString &text, QWidget *parent = nullptr) : QLabel(text, parent)
            {
                setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
                setMinimumWidth(0);
            }

            QSize minimumSizeHint() const override
            {
                QSize s = QLabel::minimumSizeHint();
                s.setWidth(0);
                return s;
            }

          protected:
            void paintEvent(QPaintEvent *) override
            {
                QPainter p(this);
                p.setPen(palette().color(foregroundRole()));
                p.setFont(font());
                const QString elided = fontMetrics().elidedText(text(), Qt::ElideRight, width());
                p.drawText(rect(), static_cast<int>(alignment()), elided);
            }
        };

        class StatusDot : public QWidget
        {
          public:
            enum class State
            {
                Ok,
                Warn,
                Error,
            };

          private:
            State currentState = State::Ok;

          public:
            explicit StatusDot(QWidget *parent = nullptr) : QWidget(parent) { setFixedSize(10, 10); }

            void setState(State next)
            {
                if (currentState != next)
                {
                    currentState = next;
                    update();
                }
            }

          protected:
            void paintEvent(QPaintEvent *) override
            {
                QPainter p(this);
                p.setRenderHint(QPainter::Antialiasing, true);
                QColor col(QStringLiteral("#27ae60"));
                if (currentState == State::Warn)
                {
                    col = QColor(QStringLiteral("#f67400"));
                }
                else if (currentState == State::Error)
                {
                    col = QColor(QStringLiteral("#da4453"));
                }
                p.setPen(Qt::NoPen);
                p.setBrush(col);
                p.drawEllipse(QRectF(1.0, 1.0, 8.0, 8.0));
            }
        };

        QString formatMicShortName(const std::string &raw)
        {
            QString s = QString::fromStdString(raw).trimmed();
            if (s.startsWith(QLatin1String("alsa_input.")))
            {
                s = s.mid(11);
            }
            const int dotIdx = s.lastIndexOf(QLatin1Char('.'));
            if (dotIdx > 0)
            {
                s = s.left(dotIdx);
            }
            if (s.startsWith(QLatin1String("usb-")))
            {
                s = s.mid(4);
            }
            s.replace(QLatin1Char('_'), QLatin1Char(' '));
            s.replace(QLatin1Char('-'), QLatin1Char(' '));
            s = s.simplified();
            if (s.size() > 34)
            {
                s = s.left(31) + QStringLiteral("...");
            }
            return s;
        }

        QString resolveDefaultSourceDescription(const std::string &sourceName)
        {
            auto [out, ok] = Helpers::getResultCompact("pactl", {"list", "sources"}, 5000);
            if (ok && !out.empty())
            {
                const auto lines = QString::fromStdString(out).split(QLatin1Char('\n'));
                const QString targetName = QString::fromStdString(sourceName);
                bool inTargetBlock = false;
                for (const QString &rawLine : lines)
                {
                    const QString line = rawLine.trimmed();
                    if (line.startsWith(QLatin1String("Source #")))
                    {
                        inTargetBlock = false;
                    }
                    else if (line.startsWith(QLatin1String("Name: ")))
                    {
                        inTargetBlock = (line.mid(6).trimmed() == targetName);
                    }
                    else if (inTargetBlock && line.startsWith(QLatin1String("Description: ")))
                    {
                        QString desc = line.mid(13).trimmed();
                        if (!desc.isEmpty())
                        {
                            if (desc.size() > 34)
                            {
                                desc = desc.left(31) + QStringLiteral("...");
                            }
                            return desc;
                        }
                        break;
                    }
                }
            }
            return formatMicShortName(sourceName);
        }
    } // namespace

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
        : QDialog(parent), targetName(targetLabel), currentKeys(initialKeys)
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
            if (label != targetName && !keys.empty() && Globals::gHotKeys.getKeySequence(keys) == seq)
            {
                conflicts << label;
            }
        };
        checkGlobal(tr("Stop All Sounds"), Globals::gSettings.stopHotkey);
        checkGlobal(tr("Play Random Sound"), Globals::gSettings.randomHotkey);
        if (!Helpers::isWaylandSession() && targetName != tr("Push-to-Talk") &&
            targetName != tr("Push-to-Talk Keys"))
        {
            checkGlobal(tr("Push-to-Talk"), Globals::gSettings.pushToTalkKeys);
        }

        for (const auto &tab : Globals::gData.getTabs())
        {
            for (const auto &s : tab.sounds)
            {
                const QString sName = QString::fromStdString(s.name);
                if (sName != targetName && !s.hotkeys.empty() && Globals::gHotKeys.getKeySequence(s.hotkeys) == seq)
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
        urlEdit->setEnabled(Globals::gYtdl.available());
        fetchButton = new QPushButton(tr("Fetch Info"), this);
        fetchButton->setEnabled(Globals::gYtdl.available());
        urlRow->addWidget(urlEdit, 1);
        urlRow->addWidget(fetchButton);
        layout->addLayout(urlRow);

        mediaInfoGroup = new QGroupBox(tr("Media Info"), this);
        mediaInfoGroup->setVisible(false);
        auto *infoLayout = new QVBoxLayout(mediaInfoGroup);
        infoLayout->setSpacing(2);
        infoTitleLabel = new QLabel(mediaInfoGroup);
        QFont itf = infoTitleLabel->font();
        itf.setBold(true);
        infoTitleLabel->setFont(itf);
        infoTitleLabel->setWordWrap(true);
        infoMetaLabel = new QLabel(mediaInfoGroup);
        infoMetaLabel->setForegroundRole(QPalette::PlaceholderText);
        infoMetaLabel->setWordWrap(true);
        infoLayout->addWidget(infoTitleLabel);
        infoLayout->addWidget(infoMetaLabel);
        layout->addWidget(mediaInfoGroup);

        auto *outputGroup = new QGroupBox(tr("Output"), this);
        auto *outForm = new QFormLayout(outputGroup);
        outForm->setVerticalSpacing(7);

        targetTabCombo = new QComboBox(outputGroup);
        targetTabCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        outForm->addRow(tr("Target Tab:"), targetTabCombo);

        filenameEdit = new QLineEdit(outputGroup);
        filenameEdit->setPlaceholderText(tr("Leave empty to use video title"));
        filenameEdit->setClearButtonEnabled(true);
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

                        if (guard->filenameEdit->text().trimmed().isEmpty())
                        {
                            guard->filenameEdit->setText(guard->pendingTitle);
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
                this->owner->showStatusMessage(tr("Add or select a folder tab first before downloading"), true);
                return;
            }
            const auto targetTabId = targetTabCombo->currentData().toUInt();
            auto tab = Globals::gData.getTab(targetTabId);
            if (!tab)
            {
                this->owner->showStatusMessage(tr("Selected folder tab no longer exists"), true);
                refreshTargetTab();
                return;
            }

            YoutubeDl::DownloadOptions opts;
            opts.targetDir = tab->path;
            opts.customFilename = filenameEdit->text().trimmed().toStdString();
            opts.startTime = startRangeEdit->text().trimmed().toStdString();
            opts.endTime = endRangeEdit->text().trimmed().toStdString();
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
                        guard->statusLabel->setVisible(false);
                        if (ok)
                        {
                            guard->urlEdit->clear();
                            guard->filenameEdit->clear();
                            guard->startRangeEdit->clear();
                            guard->endRangeEdit->clear();
                            guard->mediaInfoGroup->setVisible(false);
                            guard->pendingTitle.clear();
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

        int idx = prevTab.isValid() ? targetTabCombo->findData(prevTab) : -1;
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

    // ======================== SettingsDialog ========================

    SettingsDialog::SettingsDialog(QtWindow *owner, bool trayAvailable, QWidget *parent)
        : QDialog(parent), owner(owner)
    {
        setWindowTitle(tr("Preferences"));
        setMinimumSize(640, 500);
        resize(700, 540);

        auto *outerLayout = new QVBoxLayout(this);
        outerLayout->setContentsMargins(0, 0, 0, 0);
        outerLayout->setSpacing(0);

        auto *bodyRow = new QHBoxLayout();
        bodyRow->setContentsMargins(0, 0, 0, 0);
        bodyRow->setSpacing(0);

        auto *sidebarWidget = new QWidget(this);
        sidebarWidget->setFixedWidth(182);
        auto *sidebarLayout = new QVBoxLayout(sidebarWidget);
        sidebarLayout->setContentsMargins(8, 12, 8, 12);
        sidebarLayout->setSpacing(4);

        sidebarGroup = new QButtonGroup(this);
        sidebarGroup->setExclusive(true);

        auto addSidebarEntry = [this, sidebarWidget, sidebarLayout](int id, const QString &iconName,
                                                                    const QString &label) {
            auto *btn = new QToolButton(sidebarWidget);
            btn->setText(label);
            btn->setIcon(QIcon::fromTheme(iconName));
            btn->setIconSize(QSize(18, 18));
            btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            btn->setAutoRaise(true);
            btn->setCheckable(true);
            btn->setCursor(Qt::PointingHandCursor);
            btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            btn->setMinimumHeight(34);
            sidebarGroup->addButton(btn, id);
            sidebarLayout->addWidget(btn);
        };
        addSidebarEntry(0, QStringLiteral("preferences-system"), tr("General"));
        addSidebarEntry(1, QStringLiteral("audio-card"), tr("Audio && Routing"));
        addSidebarEntry(2, QStringLiteral("preferences-desktop-keyboard-shortcuts"), tr("Hotkeys"));
        addSidebarEntry(3, QStringLiteral("help-about"), tr("About && System Info"));
        sidebarLayout->addStretch(1);

        auto *vSep = new QFrame(this);
        vSep->setFrameShape(QFrame::VLine);
        vSep->setFrameShadow(QFrame::Sunken);

        pageStack = new QStackedWidget(this);

        auto makeScrollablePage = [this]() -> std::pair<QScrollArea *, QVBoxLayout *> {
            auto *scroll = new QScrollArea(this);
            scroll->setWidgetResizable(true);
            scroll->setFrameShape(QFrame::NoFrame);
            scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            scroll->viewport()->setAutoFillBackground(false);

            auto *container = new QWidget(scroll);
            container->setAutoFillBackground(false);
            auto *layout = new QVBoxLayout(container);
            layout->setContentsMargins(16, 14, 16, 16);
            layout->setSpacing(12);
            scroll->setWidget(container);
            return {scroll, layout};
        };

        // ---- Page 0: General ----
        auto [generalScroll, generalLayout] = makeScrollablePage();
        {
            auto *appearGroup = new QGroupBox(tr("Appearance"), generalScroll);
            auto *appearForm = new QFormLayout(appearGroup);
            appearForm->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
            appearForm->setVerticalSpacing(8);

            themeCombo = new QComboBox(appearGroup);
            themeCombo->addItems({tr("System"), tr("Dark"), tr("Light")});
            themeCombo->setMinimumWidth(180);
            appearForm->addRow(tr("Theme:"), themeCombo);

            viewModeCombo = new QComboBox(appearGroup);
            viewModeCombo->addItems({tr("List"), tr("Grid"), tr("Emulated Launchpad")});
            viewModeCombo->setMinimumWidth(180);
            appearForm->addRow(tr("View Mode:"), viewModeCombo);

            generalLayout->addWidget(appearGroup);

            auto *behaviorGroup = new QGroupBox(tr("Behavior"), generalScroll);
            auto *behaviorLayout = new QVBoxLayout(behaviorGroup);
            behaviorLayout->setSpacing(8);

            minimizeTrayCheck = new QCheckBox(tr("Minimize to system tray on close"), behaviorGroup);
            minimizeTrayCheck->setEnabled(trayAvailable);
            if (!trayAvailable)
            {
                minimizeTrayCheck->setToolTip(tr("No system tray detected in this session"));
            }
            behaviorLayout->addWidget(minimizeTrayCheck);

            deleteTrashCheck = new QCheckBox(tr("Move deleted files to Trash"), behaviorGroup);
            behaviorLayout->addWidget(deleteTrashCheck);

            generalLayout->addWidget(behaviorGroup);
            generalLayout->addStretch(1);
        }
        pageStack->addWidget(generalScroll);

        // ---- Page 1: Audio & Routing ----
        auto [audioScroll, audioLayout] = makeScrollablePage();
        {
            auto *diagRow = new QHBoxLayout();
            diagRow->setContentsMargins(2, 0, 2, 2);
            diagRow->setSpacing(8);

            auto *dot = new StatusDot(audioScroll);
            diagDot = dot;
            diagRow->addWidget(dot, 0, Qt::AlignVCenter);

            diagTitleLabel = new QLabel(tr("Checking..."), audioScroll);
            QFont dtf = diagTitleLabel->font();
            dtf.setBold(true);
            diagTitleLabel->setFont(dtf);
            diagRow->addWidget(diagTitleLabel, 0, Qt::AlignVCenter);

            diagSubLabel = new QLabel(audioScroll);
            diagSubLabel->setForegroundRole(QPalette::PlaceholderText);
            diagRow->addWidget(diagSubLabel, 0, Qt::AlignVCenter);

            diagMicBadge = new ElidedLabel(tr("Default mic: checking..."), audioScroll);
            diagMicBadge->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            diagMicBadge->setForegroundRole(QPalette::PlaceholderText);
            diagRow->addWidget(diagMicBadge, 1);
            audioLayout->addLayout(diagRow);

            auto *diagSep = new QFrame(audioScroll);
            diagSep->setFrameShape(QFrame::HLine);
            diagSep->setFrameShadow(QFrame::Sunken);
            audioLayout->addWidget(diagSep);

            auto *routingGroup = new QGroupBox(tr("Output Routing"), audioScroll);
            auto *routingForm = new QFormLayout(routingGroup);
            routingForm->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
            routingForm->setVerticalSpacing(7);

            backendCombo = new QComboBox(routingGroup);
            backendCombo->addItems({tr("None"), tr("PipeWire"), tr("PulseAudio")});
            backendCombo->setMinimumWidth(180);
            routingForm->addRow(tr("Audio Backend:"), backendCombo);

            useDefaultCheck = new QCheckBox(tr("Route to all active recording apps"), routingGroup);
            allowMultipleCheck = new QCheckBox(tr("Allow multiple output applications"), routingGroup);
            autoRefreshCheck = new QCheckBox(tr("Auto-refresh audio applications"), routingGroup);
            rememberAppsCheck = new QCheckBox(tr("Remember output application choices"), routingGroup);
            routingForm->addRow(useDefaultCheck);
            routingForm->addRow(allowMultipleCheck);
            routingForm->addRow(autoRefreshCheck);
            routingForm->addRow(rememberAppsCheck);
            audioLayout->addWidget(routingGroup);

            auto *playbackGroup = new QGroupBox(tr("Playback"), audioScroll);
            auto *playbackLayout = new QVBoxLayout(playbackGroup);
            playbackLayout->setSpacing(7);
            mutePlaybackCheck = new QCheckBox(tr("Mute microphone during playback"), playbackGroup);
            allowOverlapCheck = new QCheckBox(tr("Allow overlapping sounds"), playbackGroup);
            playbackLayout->addWidget(mutePlaybackCheck);
            playbackLayout->addWidget(allowOverlapCheck);
            audioLayout->addWidget(playbackGroup);

            auto *normGroup = new QGroupBox(tr("Volume Normalization"), audioScroll);
            auto *normForm = new QFormLayout(normGroup);
            normForm->setVerticalSpacing(7);

            normalizeCheck = new QCheckBox(tr("Normalize sound volumes (equalize loudness)"), normGroup);
            targetDbSpin = new QDoubleSpinBox(normGroup);
            targetDbSpin->setRange(-40.0, -6.0);
            targetDbSpin->setSingleStep(1.0);
            targetDbSpin->setDecimals(1);
            targetDbSpin->setSuffix(QStringLiteral(" dB"));
            targetDbSpin->setMinimumWidth(115);

            calibrateMicBtn = new QPushButton(tr("Calibrate from Mic (3s)..."), normGroup);
            analyzeAllBtn = new QPushButton(tr("Analyze All Sounds"), normGroup);
            calibStatusLabel = new QLabel(normGroup);
            calibStatusLabel->setForegroundRole(QPalette::PlaceholderText);
            calibStatusLabel->setWordWrap(true);

            auto *normToolsRow = new QHBoxLayout();
            normToolsRow->setContentsMargins(0, 0, 0, 0);
            normToolsRow->setSpacing(8);
            normToolsRow->addWidget(calibrateMicBtn);
            normToolsRow->addWidget(analyzeAllBtn);
            normToolsRow->addStretch(1);

            calibProgress = new QProgressBar(normGroup);
            calibProgress->setRange(0, 3000);
            calibProgress->setValue(0);
            calibProgress->setTextVisible(false);
            calibProgress->setFixedHeight(6);
            calibProgress->setVisible(false);

            normForm->addRow(normalizeCheck);
            normForm->addRow(tr("Target Loudness:"), targetDbSpin);
            normForm->addRow(QString(), normToolsRow);
            normForm->addRow(QString(), calibStatusLabel);
            normForm->addRow(QString(), calibProgress);
            audioLayout->addWidget(normGroup);
            audioLayout->addStretch(1);
        }
        pageStack->addWidget(audioScroll);

        // ---- Page 2: Hotkeys ----
        auto [hotkeyScroll, hotkeyLayout] = makeScrollablePage();
        {
            auto *hotkeyGroup = new QGroupBox(tr("Global Shortcuts"), hotkeyScroll);
            auto *hotkeyForm = new QFormLayout(hotkeyGroup);
            hotkeyForm->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
            hotkeyForm->setVerticalSpacing(8);

            stopHotkeyBtn = new QPushButton(hotkeyGroup);
            stopHotkeyBtn->setMinimumWidth(155);
            hotkeyForm->addRow(tr("Stop All Hotkey:"), stopHotkeyBtn);

            randomHotkeyBtn = new QPushButton(hotkeyGroup);
            randomHotkeyBtn->setMinimumWidth(155);
            hotkeyForm->addRow(tr("Play Random Sound Hotkey:"), randomHotkeyBtn);

            tabHotkeysCheck = new QCheckBox(tr("Trigger hotkeys for current tab only"), hotkeyGroup);
            hotkeyForm->addRow(tabHotkeysCheck);

            pttKeysBtn = new QPushButton(hotkeyGroup);
            pttKeysBtn->setMinimumWidth(155);
            const bool isWayland = Helpers::isWaylandSession();
            pttKeysBtn->setEnabled(!isWayland);
            hotkeyForm->addRow(tr("Push-to-Talk Keys:"), pttKeysBtn);

            auto *overviewBtn = new QPushButton(tr("Open Hotkey Overview..."), hotkeyGroup);
            hotkeyForm->addRow(QString(), overviewBtn);

            hotkeyLayout->addWidget(hotkeyGroup);

            if (isWayland)
            {
                auto *wlFrame = new QFrame(hotkeyScroll);
                wlFrame->setFrameShape(QFrame::StyledPanel);
                auto *wlLayout = new QHBoxLayout(wlFrame);
                wlLayout->setContentsMargins(10, 8, 10, 8);
                wlLayout->setSpacing(8);
                auto *wlDot = new StatusDot(wlFrame);
                wlDot->setState(StatusDot::State::Warn);
                wlLayout->addWidget(wlDot, 0, Qt::AlignTop);
                auto *waylandNote = new QLabel(
                    tr("Push-to-Talk key simulation is not supported on Wayland. "
                       "Use Voice Activity in your voice app or a compositor shortcut instead."),
                    wlFrame);
                waylandNote->setWordWrap(true);
                wlLayout->addWidget(waylandNote, 1);
                hotkeyLayout->addWidget(wlFrame);
            }

            hotkeyLayout->addStretch(1);

            connect(overviewBtn, &QPushButton::clicked, this, [this] { this->owner->openHotkeyOverview(); });
        }
        pageStack->addWidget(hotkeyScroll);

        // ---- Page 3: About & System Info ----
        auto [aboutScroll, aboutLayout] = makeScrollablePage();
        {
            auto *hdrRow = new QHBoxLayout();
            hdrRow->setContentsMargins(2, 0, 2, 2);
            hdrRow->setSpacing(12);

            QIcon appIcon(QStringLiteral(":/assets/soundux.png"));
            if (appIcon.isNull())
            {
                appIcon = QIcon::fromTheme(QStringLiteral("audio-card"));
            }
            auto *iconLbl = new QLabel(aboutScroll);
            iconLbl->setPixmap(appIcon.pixmap(36, 36));
            hdrRow->addWidget(iconLbl, 0, Qt::AlignVCenter);

            auto *titleCol = new QVBoxLayout();
            titleCol->setContentsMargins(0, 0, 0, 0);
            titleCol->setSpacing(2);
            auto *versionLabel = new QLabel(tr("Cuewire %1").arg(QStringLiteral(SOUNDUX_VERSION)), aboutScroll);
            QFont vf = versionLabel->font();
            vf.setBold(true);
            vf.setPointSize(vf.pointSize() + 1);
            versionLabel->setFont(vf);
            auto *descLabel = new QLabel(tr("Native Linux soundboard and PipeWire audio router"), aboutScroll);
            descLabel->setForegroundRole(QPalette::PlaceholderText);
            titleCol->addWidget(versionLabel);
            titleCol->addWidget(descLabel);
            hdrRow->addLayout(titleCol, 1);

            auto *copyBtn =
                new QPushButton(QIcon::fromTheme(QStringLiteral("edit-copy")), tr("Copy System Info"), aboutScroll);
            auto *releasesBtn = new QPushButton(tr("Releases"), aboutScroll);
            hdrRow->addWidget(copyBtn);
            hdrRow->addWidget(releasesBtn);
            aboutLayout->addLayout(hdrRow);

            auto *sysGroup = new QGroupBox(tr("System Info"), aboutScroll);
            auto *sysLayout = new QVBoxLayout(sysGroup);
            auto *sysText = new QPlainTextEdit(QString::fromStdString(SystemInfo::getSummary()), sysGroup);
            sysText->setReadOnly(true);
            QFont monoFont = sysText->font();
            monoFont.setStyleHint(QFont::Monospace);
            monoFont.setFamily(QStringLiteral("monospace"));
            sysText->setFont(monoFont);
            sysText->setMinimumHeight(210);
            sysLayout->addWidget(sysText);
            aboutLayout->addWidget(sysGroup, 1);

            connect(copyBtn, &QPushButton::clicked, this, [this, sysText] {
                if (auto *cb = QApplication::clipboard())
                {
                    cb->setText(sysText->toPlainText());
                    this->owner->showStatusMessage(tr("System info copied to clipboard"), false);
                }
            });
            connect(releasesBtn, &QPushButton::clicked, this, [] {
                QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/7pxvr/Cuewire/releases")));
            });
        }
        pageStack->addWidget(aboutScroll);

        bodyRow->addWidget(sidebarWidget);
        bodyRow->addWidget(vSep);
        bodyRow->addWidget(pageStack, 1);
        outerLayout->addLayout(bodyRow, 1);

        auto *hSep = new QFrame(this);
        hSep->setFrameShape(QFrame::HLine);
        hSep->setFrameShadow(QFrame::Sunken);
        outerLayout->addWidget(hSep);

        auto *footerRow = new QHBoxLayout();
        footerRow->setContentsMargins(16, 10, 16, 12);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
        footerRow->addWidget(buttons);
        outerLayout->addLayout(footerRow);

        connect(sidebarGroup, &QButtonGroup::idClicked, this, [this](int id) {
            if (id >= 0 && id < pageStack->count())
            {
                pageStack->setCurrentIndex(id);
            }
        });
        selectTab(0);

        calibAnimTimer = new QTimer(this);
        calibAnimTimer->setInterval(75);
        connect(calibAnimTimer, &QTimer::timeout, this, [this] {
            calibElapsedMs = std::min(3000, calibElapsedMs + 75);
            if (calibProgress)
            {
                calibProgress->setValue(calibElapsedMs);
            }
            if (calibStatusLabel)
            {
                const double rem = std::max(0.0, static_cast<double>(3000 - calibElapsedMs) / 1000.0);
                calibStatusLabel->setText(tr("Listening... %1s").arg(rem, 0, 'f', 1));
            }
        });

        syncFromGlobal();
        refreshAudioDiagnostics();

        // Connections
        connect(themeCombo, qOverload<int>(&QComboBox::activated), this, [this](int idx) {
            applySetting([idx](Settings &s) { s.theme = static_cast<Enums::Theme>(idx); });
        });
        connect(viewModeCombo, qOverload<int>(&QComboBox::activated), this, [this](int idx) {
            applySetting([idx](Settings &s) { s.viewMode = static_cast<Enums::ViewMode>(idx); });
        });
        connect(backendCombo, qOverload<int>(&QComboBox::activated), this, [this](int idx) {
            applySetting([idx](Settings &s) { s.audioBackend = static_cast<Enums::BackendType>(idx); });
            refreshAudioDiagnostics();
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
            calibElapsedMs = 0;
            if (calibProgress)
            {
                calibProgress->setValue(0);
                calibProgress->setVisible(true);
            }
            if (calibStatusLabel)
            {
                calibStatusLabel->setText(tr("Listening... 3.0s"));
            }
            if (calibAnimTimer)
            {
                calibAnimTimer->start();
            }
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
                            if (guard->calibAnimTimer)
                            {
                                guard->calibAnimTimer->stop();
                            }
                            if (guard->calibProgress)
                            {
                                guard->calibProgress->setVisible(false);
                            }
                            guard->calibrateMicBtn->setEnabled(true);
                            guard->calibrateMicBtn->setText(tr("Calibrate from Mic (3s)..."));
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
                                if (guard->calibStatusLabel)
                                {
                                    guard->calibStatusLabel->setText(
                                        tr("Calibrated: %1 dB").arg(*measured, 0, 'f', 1));
                                }
                            }
                            ownerPtr->showStatusMessage(
                                QObject::tr("Calibrated target loudness to %1 dB").arg(*measured, 0, 'f', 1), false);
                        }
                        else
                        {
                            if (guard && guard->calibStatusLabel)
                            {
                                guard->calibStatusLabel->setText(tr("No speech detected"));
                            }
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
                if (calibStatusLabel)
                {
                    calibStatusLabel->setText(tr("All clips analyzed"));
                }
                this->owner->showStatusMessage(tr("All sounds already have analyzed loudness"), false);
                return;
            }
            analyzeAllBtn->setEnabled(false);
            analyzeAllBtn->setText(tr("Analyzing..."));
            if (calibStatusLabel)
            {
                calibStatusLabel->setText(tr("Scanning %1 clip(s)...").arg(targets.size()));
            }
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
                            guard->analyzeAllBtn->setText(tr("Analyze All Sounds"));
                            if (guard->calibStatusLabel)
                            {
                                guard->calibStatusLabel->setText(
                                    tr("Analyzed %1 clip(s)").arg(results.size()));
                            }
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
    }

    void SettingsDialog::showEvent(QShowEvent *event)
    {
        QDialog::showEvent(event);
        refreshAudioDiagnostics();
    }

    void SettingsDialog::refreshAudioDiagnostics()
    {
        auto *dot = static_cast<StatusDot *>(diagDot);
        if (dot && diagTitleLabel && diagSubLabel)
        {
            const auto backend = Globals::gSettings.audioBackend;
            if (backend == Enums::BackendType::None)
            {
                dot->setState(StatusDot::State::Warn);
                diagTitleLabel->setText(tr("Audio Routing Off"));
                diagSubLabel->setText(tr("Select a backend below."));
            }
            else if (backend == Enums::BackendType::PipeWire)
            {
                const bool connected = Globals::gAudioBackend && Globals::gAudioBackend->isConnected();
                dot->setState(connected ? StatusDot::State::Ok : StatusDot::State::Error);
                diagTitleLabel->setText(tr("PipeWire"));
                diagSubLabel->setText(connected ? tr("Connected") : tr("Reconnecting..."));
            }
            else
            {
                const bool ok = (Globals::gAudioBackend != nullptr);
                dot->setState(ok ? StatusDot::State::Ok : StatusDot::State::Warn);
                diagTitleLabel->setText(tr("PulseAudio"));
                diagSubLabel->setText(ok ? tr("Connected") : tr("Unavailable"));
            }
        }

        if (!owner || !diagMicBadge)
        {
            return;
        }
        QPointer<SettingsDialog> guard(this);
        auto alive = owner->lifetimeToken();
        auto *ownerPtr = owner;
        std::thread([guard, alive, ownerPtr] {
            auto [src, ok] = Helpers::getResultCompact("pactl", {"get-default-source"});
            while (!src.empty() && (src.back() == '\n' || src.back() == '\r' || src.back() == ' '))
            {
                src.pop_back();
            }
            QString friendly;
            if (ok && !src.empty())
            {
                friendly = resolveDefaultSourceDescription(src);
            }
            if (!alive || !alive->load() || !ownerPtr)
            {
                return;
            }
            ownerPtr->invokeOnMainThread([guard, alive, src = std::move(src), friendly = std::move(friendly), ok] {
                if (!alive || !alive->load() || !guard || !guard->diagMicBadge)
                {
                    return;
                }
                if (ok && !friendly.isEmpty())
                {
                    guard->diagMicBadge->setText(tr("Default mic: %1").arg(friendly));
                    guard->diagMicBadge->setToolTip(QString::fromStdString(src));
                }
                else
                {
                    guard->diagMicBadge->setText(tr("Default mic: Unavailable"));
                    guard->diagMicBadge->setToolTip(QString());
                }
            });
        }).detach();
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
        refreshAudioDiagnostics();
    }

    void SettingsDialog::selectTab(int index)
    {
        if (sidebarGroup && pageStack && index >= 0 && index < pageStack->count())
        {
            if (auto *btn = sidebarGroup->button(index))
            {
                btn->setChecked(true);
            }
            pageStack->setCurrentIndex(index);
        }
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
