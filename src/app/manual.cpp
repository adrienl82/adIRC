// SPDX-License-Identifier: GPL-3.0-or-later
#include "manual.h"

#include <QDir>
#include <QFileInfo>

namespace {

QString homePage(const QString &folder, const QString &language)
{
    return QDir(folder).filePath(language + QStringLiteral("/index.html"));
}

} // namespace

QStringList Manual::candidates(const QString &appDir)
{
    const QDir dir(appDir);
    QStringList list{
        dir.filePath(QStringLiteral("../docs/manual")),
        dir.filePath(QStringLiteral("../Resources/docs/manual")),
        dir.filePath(QStringLiteral("../share/doc/adirc/manual")),
        dir.filePath(QStringLiteral("docs/manual")),
    };
#ifdef ADIRC_MANUAL_SOURCE
    list << QStringLiteral(ADIRC_MANUAL_SOURCE);
#endif
    for (QString &path : list)
        path = QDir::cleanPath(path);
    return list;
}

QString Manual::folder(const QString &appDir)
{
    for (const QString &path : candidates(appDir)) {
        if (QFileInfo(homePage(path, QStringLiteral("en"))).isFile())
            return path;
    }
    return {};
}

QUrl Manual::page(const QString &folder, const QString &language)
{
    if (folder.isEmpty())
        return {};
    const QString page = homePage(folder, language);
    return QUrl::fromLocalFile(QFileInfo(page).isFile() ? page : homePage(folder, QStringLiteral("en")));
}
