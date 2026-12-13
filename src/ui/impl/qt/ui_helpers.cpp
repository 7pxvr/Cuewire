#if defined(SOUNDUX_UI_QT)
#include "ui_helpers.hpp"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QStyleHints>
#include <QWidget>
#include <core/global/globals.hpp>
#include <filesystem>
#include <helper/misc/misc.hpp>
#include <sstream>

namespace Soundux::Objects::QtUi
{
    bool isDarkUiTheme()
    {
        if (Globals::gSettings.theme == Enums::Theme::Dark)
        {
            return true;
        }
        if (Globals::gSettings.theme == Enums::Theme::Light)
        {
            return false;
        }
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        if (auto *hints = QGuiApplication::styleHints())
        {
            if (hints->colorScheme() == Qt::ColorScheme::Dark)
            {
                return true;
            }
            if (hints->colorScheme() == Qt::ColorScheme::Light)
            {
                return false;
            }
        }
#endif
        return QApplication::palette().color(QPalette::Window).lightness() < 128;
    }

    QIcon loadBreezeIcon(const QString &themeName)
    {
        if (themeName.isEmpty())
        {
            return {};
        }
        const QStringList roots = isDarkUiTheme()
                                      ? QStringList{QStringLiteral("/usr/share/icons/breeze-dark"),
                                                    QStringLiteral("/usr/share/icons/breeze")}
                                      : QStringList{QStringLiteral("/usr/share/icons/breeze"),
                                                    QStringLiteral("/usr/share/icons/breeze-dark")};
        static const QStringList categories = {
            QStringLiteral("actions"), QStringLiteral("devices"), QStringLiteral("status"),
            QStringLiteral("places"),  QStringLiteral("apps"),    QStringLiteral("categories"),
        };
        static const QStringList sizes = {
            QStringLiteral("22"), QStringLiteral("24"), QStringLiteral("16"), QStringLiteral("32"),
        };

        for (const QString &root : roots)
        {
            if (!QDir(root).exists())
            {
                continue;
            }
            for (const QString &cat : categories)
            {
                for (const QString &sz : sizes)
                {
                    const QString direct =
                        root + QLatin1Char('/') + cat + QLatin1Char('/') + sz + QLatin1Char('/') + themeName +
                        QStringLiteral(".svg");
                    if (QFile::exists(direct))
                    {
                        return QIcon(direct);
                    }
                }
            }
        }
        return {};
    }

    QIcon uiIcon(const QString &themeName)
    {
        QIcon icon = loadBreezeIcon(themeName);
        if (!icon.isNull())
        {
            return icon;
        }
        return QIcon::fromTheme(themeName);
    }

    QIcon themeOrStandardIcon(const QString &themeName, QStyle::StandardPixmap fallback, QWidget *widget)
    {
        QIcon icon = uiIcon(themeName);
        if (!icon.isNull())
        {
            return icon;
        }
        return widget ? widget->style()->standardIcon(fallback) : QIcon();
    }

    QIcon iconFromSpec(const std::string &iconSpec)
    {
        if (iconSpec.empty())
        {
            return {};
        }
        QIcon raw;
        std::error_code ec;
        if (std::filesystem::is_regular_file(iconSpec, ec))
        {
            raw = QIcon(QString::fromStdString(iconSpec));
        }
        else
        {
            raw = uiIcon(QString::fromStdString(iconSpec));
        }
        if (raw.isNull())
        {
            return {};
        }

        constexpr int targetSize = 64;
        QPixmap pm = raw.pixmap(targetSize, targetSize);
        if (pm.isNull())
        {
            return raw;
        }
        QPixmap scaled = pm.scaled(targetSize, targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QPixmap canvas(targetSize, targetSize);
        canvas.fill(Qt::transparent);
        QPainter p(&canvas);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawPixmap((targetSize - scaled.width()) / 2, (targetSize - scaled.height()) / 2, scaled);
        p.end();
        return QIcon(canvas);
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
            if (trimmed.rfind("Sink #", 0) == 0 || trimmed.rfind("Source #", 0) == 0)
            {
                matched = false;
            }
            else if (trimmed.rfind("Name: ", 0) == 0)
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
} // namespace Soundux::Objects::QtUi
#endif
