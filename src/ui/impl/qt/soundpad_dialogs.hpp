#pragma once
#if defined(SOUNDUX_UI_QT)
#include <QDialog>
#include <QPointer>
#include <QString>
#include <QWidget>
#include <core/objects/objects.hpp>
#include <cstdint>
#include <optional>
#include <vector>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFrame;
class QLabel;
class QLineEdit;
class QListWidget;
class QProcess;
class QPushButton;
class QTimer;
class QToolButton;
class QTreeWidget;
class QWheelEvent;

namespace Soundux::Objects
{
    class QtWindow;

    class WaveformWidget : public QWidget
    {
        Q_OBJECT

      private:
        enum class DragTarget
        {
            None,
            Start,
            End,
            Window,
            Pan,
        };

        std::vector<float> peaks;
        std::uint64_t durationMs = 0;
        std::uint64_t startMs = 0;
        std::uint64_t endMs = 0;
        double zoom = 1.0;
        double viewOffsetMs = 0.0;
        std::optional<std::uint64_t> playheadMs;
        DragTarget dragTarget = DragTarget::None;
        std::uint64_t dragAnchorMs = 0;
        std::uint64_t dragWindowStartMs = 0;
        int dragPanStartX = 0;
        double dragPanStartOffsetMs = 0.0;

        double visibleDurationMs() const;
        double viewStartMs() const;
        int msToX(std::uint64_t ms) const;
        std::uint64_t xToMs(int x) const;
        void applyDragX(int x);

      protected:
        void paintEvent(QPaintEvent *event) override;
        void mousePressEvent(QMouseEvent *event) override;
        void mouseMoveEvent(QMouseEvent *event) override;
        void mouseReleaseEvent(QMouseEvent *event) override;
        void wheelEvent(QWheelEvent *event) override;

      public:
        explicit WaveformWidget(QWidget *parent = nullptr);

        void setWaveform(std::vector<float> data, std::uint64_t totalDurationMs);
        void setRangeMs(std::uint64_t start, std::uint64_t end);
        void setZoom(double z);
        double zoomFactor() const { return zoom; }
        void setPlayheadMs(std::optional<std::uint64_t> ms);
        const std::vector<float> &waveformPeaks() const { return peaks; }
        std::uint64_t rangeStartMs() const { return startMs; }
        std::uint64_t rangeEndMs() const { return endMs; }

      signals:
        void rangeChanged(std::uint64_t startMs, std::uint64_t endMs);
        void zoomChanged(double zoom);
    };

    class TrimDialog : public QDialog
    {
        Q_OBJECT

      private:
        QtWindow *owner = nullptr;
        Sound sound;
        std::uint64_t durationMs = 0;
        bool ffmpegAvailable = false;

        WaveformWidget *waveform = nullptr;
        QLabel *statusLabel = nullptr;
        QDoubleSpinBox *startSpin = nullptr;
        QDoubleSpinBox *endSpin = nullptr;
        QLabel *selectionLabel = nullptr;
        QPushButton *previewBtn = nullptr;
        QPushButton *loopBtn = nullptr;
        QPushButton *autoTrimBtn = nullptr;
        QPushButton *resetBtn = nullptr;
        QPushButton *exportBtn = nullptr;

        QTimer *previewTimer = nullptr;
        std::optional<std::uint32_t> previewPlayingId;

        void syncFromWaveform(std::uint64_t startMs, std::uint64_t endMs);
        void updateSelectionLabel();
        void startPreview();
        void stopPreview();

      public:
        TrimDialog(QtWindow *owner, const Sound &sound, QWidget *parent = nullptr);
        ~TrimDialog() override;

        std::optional<std::uint64_t> selectedStartMs() const;
        std::optional<std::uint64_t> selectedEndMs() const;
    };

    class HotkeyOverviewDialog : public QDialog
    {
        Q_OBJECT

      private:
        QtWindow *owner = nullptr;
        QLineEdit *filterEdit = nullptr;
        QCheckBox *conflictsOnlyCheck = nullptr;
        QCheckBox *showUnboundCheck = nullptr;
        QTreeWidget *tree = nullptr;
        QPushButton *editBtn = nullptr;
        QPushButton *clearBtn = nullptr;

        void rebuildList();
        void updateActionButtons();
        void editSelected();
        void clearSelected();

      public:
        explicit HotkeyOverviewDialog(QtWindow *owner, QWidget *parent = nullptr);
        void refresh();
    };

    class RecorderDialog : public QDialog
    {
        Q_OBJECT

      private:
        QtWindow *owner = nullptr;
        QButtonGroup *sourceModeGroup = nullptr;
        QPushButton *desktopSrcBtn = nullptr;
        QPushButton *micSrcBtn = nullptr;
        QPushButton *appSrcBtn = nullptr;
        QLabel *sourceDetailLabel = nullptr;
        QWidget *appPickerContainer = nullptr;
        QListWidget *appList = nullptr;
        QToolButton *refreshSourcesBtn = nullptr;
        QComboBox *targetTabCombo = nullptr;
        QComboBox *formatCombo = nullptr;
        QLineEdit *nameEdit = nullptr;
        QCheckBox *autoTrimCheck = nullptr;
        QLabel *timerLabel = nullptr;
        QLabel *statusLabel = nullptr;
        QFrame *postRecordFrame = nullptr;
        QLabel *postRecordLabel = nullptr;
        QPushButton *playLastBtn = nullptr;
        QPushButton *trimLastBtn = nullptr;
        QPushButton *deleteLastBtn = nullptr;
        QPushButton *recordBtn = nullptr;

        QString defaultSinkMonitorSpec;
        QString defaultSourceSpec;
        QString defaultSinkDesc;
        QString defaultSourceDesc;
        QProcess *process = nullptr;
        QTimer *elapsedTimer = nullptr;
        QTimer *previewTimer = nullptr;
        std::uint64_t elapsedSec = 0;
        std::string targetTabPath;
        std::uint32_t targetTabId = 0;
        std::string lastRecordedPath;
        std::optional<std::uint32_t> previewPlayingId;
        bool recording = false;
        bool stopping = false;
        bool activeAppCapture = false;
        bool ffmpegAvailable = false;

        void populateSources();
        void populateTargetTabs();
        void updateSourceModeUi();
        void updateControls();
        void updateTimerStyle();
        void startRecording();
        void stopRecording();
        void stopPreview();
        void cleanupAppCapture();
        void openLastRecordingInTrim();

      protected:
        void closeEvent(QCloseEvent *event) override;

      public:
        explicit RecorderDialog(QtWindow *owner, QWidget *parent = nullptr);
        ~RecorderDialog() override;
        void refresh();
    };
} // namespace Soundux::Objects
#endif
