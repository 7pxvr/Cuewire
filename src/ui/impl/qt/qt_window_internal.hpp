#pragma once
#if defined(SOUNDUX_UI_QT)
#include "ui_helpers.hpp"
#include <QApplication>
#include <QByteArray>
#include <QColor>
#include <QIcon>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QSlider>
#include <QString>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <core/global/globals.hpp>
#include <core/objects/objects.hpp>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace Soundux::Objects::QtWinInternal
{
    inline constexpr auto kSoundIdsMime = "application/x-cuewire-sound-ids";

    inline QByteArray encodeSoundIdsMime(const std::vector<std::uint32_t> &ids)
    {
        QByteArray data;
        for (std::size_t i = 0; i < ids.size(); ++i)
        {
            if (i > 0)
            {
                data.append(',');
            }
            data.append(QByteArray::number(ids[i]));
        }
        return data;
    }

    inline std::vector<std::uint32_t> parseSoundIdsMime(const QMimeData *md)
    {
        std::vector<std::uint32_t> result;
        if (!md || !md->hasFormat(QLatin1String(kSoundIdsMime)))
        {
            return result;
        }
        const auto parts = md->data(QLatin1String(kSoundIdsMime)).split(',');
        for (const auto &part : parts)
        {
            bool ok = false;
            const auto id = part.trimmed().toUInt(&ok);
            if (ok && std::find(result.begin(), result.end(), id) == result.end())
            {
                result.push_back(id);
            }
        }
        return result;
    }

    inline QString formatMs(std::uint64_t ms)
    {
        const auto secsTotal = ms / 1000;
        const auto mins = secsTotal / 60;
        const auto secs = secsTotal % 60;
        return QStringLiteral("%1:%2").arg(mins).arg(secs, 2, 10, QLatin1Char('0'));
    }


    inline bool isSupportedAudioPath(const std::filesystem::path &path)
    {
        auto ext = path.extension().u8string();
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return ext == ".mp3" || ext == ".wav" || ext == ".flac" || ext == ".ogg";
    }

    inline bool isConvertibleAudioPath(const std::filesystem::path &path)
    {
        auto ext = path.extension().u8string();
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return ext == ".opus" || ext == ".m4a" || ext == ".aac" || ext == ".webm";
    }


    inline bool hasDroppableAudioUrl(const QList<QUrl> &urls)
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

    inline std::optional<std::uint64_t> effectiveSoundDurationMs(const Sound &sound)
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

    inline QString formatDurationLabel(std::uint64_t ms)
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

    inline QString buildGridItemText(const Sound &sound, const std::string &hk)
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

    inline QString buildSoundTooltip(const Sound &sound, const std::string &hk)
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
        tips << QObject::tr("Tip: Drag to reorder or onto a tab to move (Ctrl+Drag to copy) · Middle-click to preview");
        return tips.join(QLatin1Char('\n'));
    }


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

    inline QIcon makeLinkIcon(const QColor &color)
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

    inline QIcon makeMutedMicIcon(const QColor &color)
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

    inline QIcon makePadGridIcon(const QColor &color)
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
} // namespace Soundux::Objects::QtWinInternal
#endif
