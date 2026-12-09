#pragma once
#if defined(SOUNDUX_UI_QT)
#include <QIcon>
#include <QString>
#include <QStyle>
#include <filesystem>
#include <string>

class QWidget;

namespace Soundux::Objects::QtUi
{
    bool isDarkUiTheme();
    QIcon loadBreezeIcon(const QString &themeName);
    QIcon uiIcon(const QString &themeName);
    QIcon themeOrStandardIcon(const QString &themeName, QStyle::StandardPixmap fallback, QWidget *widget = nullptr);
    QIcon iconFromSpec(const std::string &iconSpec);
    std::string trimWhitespace(std::string value);
    QString resolvePactlDescription(const char *kind, const std::string &nodeName);
    std::filesystem::path makeUniqueOutputPath(const std::filesystem::path &dir, const std::string &baseName,
                                               const std::string &ext);
} // namespace Soundux::Objects::QtUi
#endif
