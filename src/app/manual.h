// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QStringList>
#include <QUrl>

// The user manual (docs/manual: static pages, in English and in French),
// installed with adIRC; Help › Documentation opens it in the browser.
namespace Manual {

// Where it may be, from the folder of the executable: the Windows package
// (bin/../docs/manual), the macOS bundle (Contents/Resources/docs/manual),
// Linux (bin/../share/doc/adirc/manual), next to the executable, then the
// sources of a build that is not installed
QStringList candidates(const QString &appDir);
// The first of the candidates that holds the manual (its English home
// page), or empty
QString folder(const QString &appDir);
// Its home page in a language, the English one where that language has
// none; empty without a folder
QUrl page(const QString &folder, const QString &language);

} // namespace Manual
