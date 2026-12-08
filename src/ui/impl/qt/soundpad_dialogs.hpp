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

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QProcess;
class QPushButton;
class QTimer;
class QToolButton;
class QTreeWidget;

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
        };

        std::vector<float> peaks;
        std::uint64_t durationMs = 0;
        std::uint64_t startMs = 0;
        std::uint64_t endMs = 0;
        DragTarget dragTarget = DragTarget::None;

        int msToX(std::uint64_t ms) const;
        std::uint64_t xToMs(int x) const;
        void applyDragX(int x);

      protected:
        void paintEvent(QPaintEvent *event) override;
        void mousePressEvent(QMouseEvent *event) override;
        void mouseMoveEvent(QMouseEvent *event) override;
        void mouseReleaseEvent(QMouseEvent *event) override;

      public:
        explicit WaveformWidget(QWidget *parent = nullptr);

        void setWaveform(std::vector<float> data, std::uint64_t totalDurationMs);
        void setRangeMs(std::uint64_t start, std::uint64_t end);
        std::uint64_t rangeStartMs() const { return startMs; }
        std::uint64_t rangeEndMs() const { return endMs; }

      signals:
        void rangeChanged(std::uint64_t startMs, std::uint64_t endMs);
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
        QPushButton *resetBtn = nullptr;
        QPushButton *exportBtn = nullptr;

        QTimer *previewTimer = nullptr;
        std::optional<std::uint32_t> previewPlayingId;

        void syncFromWaveform(std::uint64_t startMs, std::uint64_t endMs);
        void updateSelectionLabel();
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
        QComboBox *sourceCombo = nullptr;
        QToolButton *refreshSourcesBtn = nullptr;
        QComboBox *formatCombo = nullptr;
        QLineEdit *nameEdit = nullptr;
        QLabel *targetTabLabel = nullptr;
        QLabel *timerLabel = nullptr;
        QLabel *statusLabel = nullptr;
        QPushButton *recordBtn = nullptr;
        QPushButton *trimBtn = nullptr;

        QProcess *process = nullptr;
        QTimer *elapsedTimer = nullptr;
        std::uint64_t elapsedSec = 0;
        std::string targetTabPath;
        std::string lastRecordedPath;
        bool recording = false;
        bool activeAppCapture = false;
        bool ffmpegAvailable = false;

        void populateSources();
        void updateControls();
        void updateTimerStyle();
        void startRecording();
        void stopRecording();
        void cleanupAppCapture();

      protected:
        void closeEvent(QCloseEvent *event) override;

      public:
        explicit RecorderDialog(QtWindow *owner, QWidget *parent = nullptr);
        ~RecorderDialog() override;
        void refresh();
    };
} // namespace Soundux::Objects
#endif
