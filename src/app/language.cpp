// SPDX-License-Identifier: GPL-3.0-or-later
#include "language.h"

#include <QCoreApplication>
#include <QDir>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>

#include <memory>
#include <vector>

namespace {

QString &currentCode()
{
    static QString code = QStringLiteral("en");
    return code;
}

// The translators of the language in use
std::vector<std::unique_ptr<QTranslator>> &translators()
{
    static std::vector<std::unique_ptr<QTranslator>> installed;
    return installed;
}

} // namespace

QStringList Language::available()
{
    QStringList codes{QStringLiteral("en")};
    const QStringList files =
        QDir(QStringLiteral(":/i18n")).entryList({QStringLiteral("adirc_*.qm")}, QDir::Files, QDir::Name);
    for (const QString &file : files)
        codes << file.mid(6, file.size() - 9); // adirc_<code>.qm
    return codes;
}

QString Language::systemLanguage()
{
    const QStringList codes = available();
    // In the order of the user's preferences: "fr-FR", "fr", "en-US"...
    for (const QString &name : QLocale::system().uiLanguages()) {
        const QString code = name.section(u'-', 0, 0).section(u'_', 0, 0).toLower();
        if (codes.contains(code))
            return code;
    }
    return QStringLiteral("en");
}

QString Language::resolve(const QString &setting)
{
    return available().contains(setting) ? setting : systemLanguage();
}

QString Language::nativeName(const QString &code)
{
    // QLocale would say "American English"
    if (code == QLatin1String("en"))
        return QStringLiteral("English");
    QString name = QLocale(code).nativeLanguageName();
    if (name.isEmpty())
        return code;
    name[0] = name.at(0).toUpper();
    return name;
}

QString Language::apply(const QString &setting)
{
    const QString code = resolve(setting);
    for (const auto &translator : translators())
        QCoreApplication::removeTranslator(translator.get());
    translators().clear();
    currentCode() = code;
    if (code == QLatin1String("en"))
        return code;

    const auto install = [](const QString &file, const QString &folder) {
        auto translator = std::make_unique<QTranslator>();
        if (translator->load(file, folder) && QCoreApplication::installTranslator(translator.get()))
            translators().push_back(std::move(translator));
    };
    // Qt's own texts (names of keys, standard dialogs), where Qt was
    // installed or deployed with its translations
    install(QStringLiteral("qt_") + code, QLibraryInfo::path(QLibraryInfo::TranslationsPath));
    install(QStringLiteral("adirc_") + code, QStringLiteral(":/i18n"));
    return code;
}

QString Language::current()
{
    return currentCode();
}

void Language::removeTranslationsOf(const QObject *owner)
{
    for (QTranslator *translator : owner->findChildren<QTranslator *>())
        QCoreApplication::removeTranslator(translator);
}
