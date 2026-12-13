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
#include <QHideEvent>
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
            QString desc = QtUi::resolvePactlDescription("sources", sourceName);
            if (!desc.isEmpty() && desc != QString::fromStdString(sourceName))
            {
                if (desc.size() > 34)
                {
                    desc = desc.left(31) + QStringLiteral("...");
                }
                return desc;
            }
            return formatMicShortName(sourceName);
        }
    } // namespace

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
            targetDbSpin->setKeyboardTracking(false);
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
                auto *portalGroup = new QGroupBox(tr("Wayland Global Shortcuts"), hotkeyScroll);
                auto *portalLayout = new QVBoxLayout(portalGroup);
                portalLayout->setSpacing(8);

                auto *portalRow = new QHBoxLayout();
                portalRow->setSpacing(8);
                auto *pDot = new StatusDot(portalGroup);
                portalDot = pDot;
                portalStatusLabel = new QLabel(portalGroup);
                portalStatusLabel->setWordWrap(true);
                portalRow->addWidget(pDot, 0, Qt::AlignVCenter);
                portalRow->addWidget(portalStatusLabel, 1);
                portalLayout->addLayout(portalRow);

                registerPortalBtn = new QPushButton(tr("Register in System Shortcuts..."), portalGroup);
                portalLayout->addWidget(registerPortalBtn, 0, Qt::AlignLeft);

                refreshPortalStatus();

                connect(registerPortalBtn, &QPushButton::clicked, this, [this] {
                    Globals::gHotKeys.refreshWaylandGlobalShortcuts(true);
                    refreshPortalStatus();
                });

                hotkeyLayout->addWidget(portalGroup);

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
            sysInfoText = new QPlainTextEdit(QString::fromStdString(SystemInfo::getSummary()), sysGroup);
            sysInfoText->setReadOnly(true);
            QFont monoFont = sysInfoText->font();
            monoFont.setStyleHint(QFont::Monospace);
            monoFont.setFamily(QStringLiteral("monospace"));
            sysInfoText->setFont(monoFont);
            sysInfoText->setMinimumHeight(210);
            sysLayout->addWidget(sysInfoText);
            aboutLayout->addWidget(sysGroup, 1);

            connect(copyBtn, &QPushButton::clicked, this, [this] {
                if (auto *cb = QApplication::clipboard(); cb && sysInfoText)
                {
                    cb->setText(sysInfoText->toPlainText());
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
            const auto gen = ++calibGeneration;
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
            std::thread([guard, alive, gen, ownerPtr = this->owner] {
                auto measured = Audio::measureMicLoudnessDb(3000);
                if (alive && alive->load() && ownerPtr)
                {
                    ownerPtr->invokeOnMainThread([guard, alive, gen, measured, ownerPtr] {
                        if (!alive->load() || !guard || guard->calibGeneration != gen)
                        {
                            return;
                        }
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
                        if (measured)
                        {
                            auto next = Globals::gSettings;
                            next.normalizeVolume = true;
                            next.normalizeTargetDb = *measured;
                            ownerPtr->applySettingsFromUi(next);
                            guard->syncFromGlobal();
                            if (guard->calibStatusLabel)
                            {
                                guard->calibStatusLabel->setText(
                                    tr("Calibrated: %1 dB").arg(*measured, 0, 'f', 1));
                            }
                            ownerPtr->showStatusMessage(
                                QObject::tr("Calibrated target loudness to %1 dB").arg(*measured, 0, 'f', 1), false);
                        }
                        else
                        {
                            if (guard->calibStatusLabel)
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
        refreshPortalStatus();
    }

    void SettingsDialog::hideEvent(QHideEvent *event)
    {
        ++calibGeneration;
        if (calibAnimTimer && calibAnimTimer->isActive())
        {
            calibAnimTimer->stop();
            if (calibProgress)
            {
                calibProgress->setVisible(false);
            }
            if (calibrateMicBtn)
            {
                calibrateMicBtn->setEnabled(true);
                calibrateMicBtn->setText(tr("Calibrate from Mic (3s)..."));
            }
            if (calibStatusLabel)
            {
                calibStatusLabel->clear();
            }
        }
        QDialog::hideEvent(event);
    }

    void SettingsDialog::refreshPortalStatus()
    {
        auto *dot = static_cast<StatusDot *>(portalDot);
        if (!dot || !portalStatusLabel || !registerPortalBtn)
        {
            return;
        }
        const bool avail = Globals::gHotKeys.isWaylandPortalAvailable();
        const auto count = Globals::gHotKeys.waylandRegisteredShortcutCount();
        registerPortalBtn->setEnabled(avail);
        if (!avail)
        {
            dot->setState(StatusDot::State::Warn);
            portalStatusLabel->setText(tr("Global Shortcuts portal is not available on this Wayland compositor."));
        }
        else if (count > 0)
        {
            dot->setState(StatusDot::State::Ok);
            portalStatusLabel->setText(
                tr("Active (%1 shortcut(s) registered via XDG GlobalShortcuts portal).").arg(count));
        }
        else
        {
            dot->setState(StatusDot::State::Ok);
            portalStatusLabel->setText(
                tr("Portal available. Bind a hotkey above or register actions for your compositor."));
        }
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
        refreshPortalStatus();
        if (sysInfoText)
        {
            sysInfoText->setPlainText(QString::fromStdString(SystemInfo::getSummary()));
        }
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
    }
} // namespace Soundux::Objects
#endif
