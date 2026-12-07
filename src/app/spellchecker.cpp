// SPDX-License-Identifier: GPL-3.0-or-later
#include "spellchecker.h"

#include "language.h"
#include "spellbackend.h"
#include "spelltext.h"

#include <QLocale>
#include <QSettings>
#include <QVariantMap>

#include <algorithm>

namespace {

const QString settingsGroup = QStringLiteral("spelling/");

QString languageOf(const QString &tag)
{
    return tag.section(u'-', 0, 0).toLower();
}

QString countryOf(const QString &tag)
{
    return tag.section(u'-', 1, 1);
}

// The alphabet of a language, for those of a few: Unknown checks every word
QChar::Script scriptOf(const QString &tag)
{
    switch (QLocale(tag).script()) {
    case QLocale::LatinScript:
        return QChar::Script_Latin;
    case QLocale::CyrillicScript:
        return QChar::Script_Cyrillic;
    case QLocale::GreekScript:
        return QChar::Script_Greek;
    case QLocale::ArabicScript:
        return QChar::Script_Arabic;
    case QLocale::HebrewScript:
        return QChar::Script_Hebrew;
    default:
        return QChar::Script_Unknown;
    }
}

bool writtenIn(const QString &word, QChar::Script script)
{
    if (script == QChar::Script_Unknown)
        return true;
    return std::any_of(word.cbegin(), word.cend(), [script](QChar c) { return c.isLetter() && c.script() == script; });
}

qsizetype lastApostrophe(const QString &word)
{
    for (qsizetype i = word.size() - 1; i >= 0; --i) {
        if (SpellText::isApostrophe(word.at(i)))
            return i;
    }
    return -1;
}

// Each word once (whatever its case), in the order of the alphabet; a line
// of several words gives each
QStringList cleaned(const QStringList &words)
{
    QStringList out;
    QSet<QString> seen;
    for (const QString &line : words) {
        for (const QString &word : line.split(QChar(u' '), Qt::SkipEmptyParts)) {
            const QString w = word.trimmed();
            if (!w.isEmpty() && !seen.contains(w.toLower())) {
                seen.insert(w.toLower());
                out << w;
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) {
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });
    return out;
}

} // namespace

SpellChecker::SpellChecker(const QString &settingsFile, std::unique_ptr<SpellBackend> backend, QObject *parent)
    : QObject(parent)
    , m_settingsFile(settingsFile)
    , m_backend(std::move(backend))
{
    if (m_backend) {
        for (const QString &tag : m_backend->languages()) {
            // Not those of regions of the world: Windows has "fr-029" (the
            // Caribbean), "fr-015" (Northern Africa)...
            const QString country = countryOf(tag);
            if (!country.isEmpty()
                && std::all_of(country.cbegin(), country.cend(), [](QChar c) { return c.isDigit(); }))
                continue;
            if (!m_available.contains(tag))
                m_available << tag;
        }
    }
    for (const QString &tag : std::as_const(m_available))
        m_languages << QVariantMap{{QStringLiteral("tag"), tag}, {QStringLiteral("name"), languageName(tag)}};
    std::sort(m_languages.begin(), m_languages.end(), [](const QVariant &a, const QVariant &b) {
        return QString::localeAwareCompare(a.toMap().value(QStringLiteral("name")).toString(),
                                           b.toMap().value(QStringLiteral("name")).toString()) < 0;
    });

    const QSettings settings(m_settingsFile, QSettings::IniFormat);
    m_enabled = settings.value(settingsGroup + QLatin1String("enabled"), true).toBool();
    m_language = settings.value(settingsGroup + QLatin1String("language")).toString();
    m_words = cleaned(settings.value(settingsGroup + QLatin1String("words")).toStringList());
    for (const QString &word : std::as_const(m_words))
        m_added.insert(word.toLower());
    updateCurrent();
}

SpellChecker::~SpellChecker() = default;

bool SpellChecker::available() const
{
    return !m_available.isEmpty();
}

void SpellChecker::setEnabled(bool enabled)
{
    if (enabled == m_enabled)
        return;
    m_enabled = enabled;
    QSettings(m_settingsFile, QSettings::IniFormat).setValue(settingsGroup + QLatin1String("enabled"), enabled);
    emit enabledChanged();
    changed();
}

void SpellChecker::setLanguage(const QString &tag)
{
    if (tag == m_language)
        return;
    m_language = tag;
    QSettings settings(m_settingsFile, QSettings::IniFormat);
    if (tag.isEmpty())
        settings.remove(settingsGroup + QLatin1String("language"));
    else
        settings.setValue(settingsGroup + QLatin1String("language"), tag);
    const QString before = m_current;
    updateCurrent();
    // "" for the dictionary of the interface's language, or that one named:
    // the same dictionary, another setting
    if (m_current == before)
        emit languageChanged();
}

void SpellChecker::setInterfaceLanguage(const QString &code)
{
    if (code.isEmpty() || code == m_interfaceLanguage)
        return;
    m_interfaceLanguage = code;
    const QString before = m_current;
    updateCurrent();
    // Another by default, if not another used
    if (m_current == before)
        emit languageChanged();
}

QString SpellChecker::currentName() const
{
    return m_current.isEmpty() ? QString() : languageName(m_current);
}

QString SpellChecker::defaultName() const
{
    const QString tag = defaultLanguage(m_available, m_interfaceLanguage, QLocale::system());
    return tag.isEmpty() ? QString() : languageName(tag);
}

// The dictionary chosen if it is there, that of the interface's language else
void SpellChecker::updateCurrent()
{
    const QString tag = m_available.contains(m_language)
                            ? m_language
                            : defaultLanguage(m_available, m_interfaceLanguage, QLocale::system());
    if (tag == m_current)
        return;
    m_current = tag;
    m_loaded = false;
    emit languageChanged();
    changed();
}

// The dictionary, when a word is first checked: Hunspell reads a file of its
// own
void SpellChecker::load()
{
    if (m_loaded)
        return;
    m_loaded = true;
    m_cache.clear();
    m_ready = m_backend && !m_current.isEmpty() && m_backend->setLanguage(m_current);
    m_script = scriptOf(m_current);
}

void SpellChecker::setWords(const QStringList &words)
{
    const QStringList list = cleaned(words);
    if (list == m_words)
        return;
    m_words = list;
    m_added.clear();
    for (const QString &word : std::as_const(m_words))
        m_added.insert(word.toLower());
    saveWords();
    emit wordsChanged();
    changed();
}

void SpellChecker::addWord(const QString &word)
{
    const QString w = word.trimmed();
    if (w.isEmpty() || m_added.contains(w.toLower()))
        return;
    setWords(m_words + QStringList{w});
}

void SpellChecker::ignoreWord(const QString &word)
{
    const QString w = word.trimmed().toLower();
    if (w.isEmpty() || m_ignored.contains(w))
        return;
    m_ignored.insert(w);
    changed();
}

void SpellChecker::saveWords()
{
    QSettings settings(m_settingsFile, QSettings::IniFormat);
    if (m_words.isEmpty())
        settings.remove(settingsGroup + QLatin1String("words"));
    else
        settings.setValue(settingsGroup + QLatin1String("words"), m_words);
}

// What was right may no longer be, or the reverse
void SpellChecker::changed()
{
    m_cache.clear();
    ++m_revision;
    emit revisionChanged();
}

QVariantList SpellChecker::check(const QString &text, int cursor, QObject *context)
{
    QVariantList out;
    if (!m_enabled || !available())
        return out;
    for (const SpellText::Word &word : SpellText::words(text)) {
        if (word.end() == cursor)
            continue;
        if (!isCorrect(word.text, context))
            out << QVariantMap{{QStringLiteral("start"), int(word.start)}, {QStringLiteral("length"), int(word.length)}};
    }
    return out;
}

bool SpellChecker::isCorrect(const QString &word, QObject *context)
{
    load();
    if (!m_ready || !writtenIn(word, m_script) || known(word))
        return true;
    if (!m_nameFinder || !context)
        return false;
    if (m_nameFinder(context, word))
        return true;
    const qsizetype apostrophe = lastApostrophe(word);
    if (apostrophe <= 0 || apostrophe + 1 >= word.size())
        return false;
    const QString before = word.left(apostrophe);
    const QString after = word.mid(apostrophe + 1);
    // "alice's", "d'alice"
    return (after.compare(u"s", Qt::CaseInsensitive) == 0 && m_nameFinder(context, before))
           || (elides(before) && m_nameFinder(context, after));
}

// The start of an elision: a letter or two (l', d', qu'), or a word cut
// before a vowel ("jusqu'" of "jusque", "dell'" of "delle")
bool SpellChecker::elides(const QString &before)
{
    return before.size() <= 2 || m_backend->isCorrect(before + u'\'') || m_backend->isCorrect(before + u'e');
}

// In the dictionary, added or ignored
bool SpellChecker::known(const QString &word)
{
    const QString lower = word.toLower();
    return m_added.contains(lower) || m_ignored.contains(lower) || inDictionary(word);
}

bool SpellChecker::inDictionary(const QString &word)
{
    const auto cached = m_cache.constFind(word);
    if (cached != m_cache.cend())
        return *cached;

    bool right = m_backend->isCorrect(word);
    const qsizetype apostrophe = lastApostrophe(word);
    // The other apostrophe: "aujourd’hui" where the dictionary has "aujourd'hui"
    if (!right && apostrophe >= 0) {
        QString straight = word;
        straight.replace(QChar(0x2019), u'\'');
        QString curly = word;
        curly.replace(u'\'', QChar(0x2019));
        right = (straight != word && m_backend->isCorrect(straight)) || (curly != word && m_backend->isCorrect(curly));
    }
    // An elision: "l'historique", "qu'il", "jusqu'ici", "dell'anno"
    if (!right && apostrophe > 0 && apostrophe + 1 < word.size())
        right = known(word.mid(apostrophe + 1)) && elides(word.left(apostrophe));
    // Each part of "arc-en-ciel" in the dictionary
    if (!right) {
        QStringList parts;
        qsizetype start = 0;
        for (qsizetype i = 0; i <= word.size(); ++i) {
            if (i == word.size() || SpellText::isHyphen(word.at(i))) {
                parts << word.mid(start, i - start);
                start = i + 1;
            }
        }
        if (parts.size() > 1)
            right = std::all_of(parts.cbegin(), parts.cend(), [this](const QString &part) {
                return part.size() < 2 || known(part);
            });
    }

    if (m_cache.size() >= 20000)
        m_cache.clear();
    m_cache.insert(word, right);
    return right;
}

QStringList SpellChecker::suggestions(const QString &word)
{
    load();
    QStringList out;
    if (!m_ready)
        return out;
    // In the apostrophe of the word: "aujourd’hui" for "aujourd’hiu"
    const bool curly = word.contains(QChar(0x2019)) && !word.contains(u'\'');
    for (QString suggestion : m_backend->suggestions(word)) {
        if (curly)
            suggestion.replace(u'\'', QChar(0x2019));
        if (suggestion != word && !out.contains(suggestion))
            out << suggestion;
        if (out.size() == 6)
            break;
    }
    return out;
}

QString SpellChecker::defaultLanguage(const QStringList &available, const QString &interfaceLanguage,
                                      const QLocale &system)
{
    const auto pick = [&](const QString &language) -> QString {
        QStringList candidates;
        for (const QString &tag : available) {
            if (languageOf(tag) == language)
                candidates << tag;
        }
        if (candidates.isEmpty())
            return {};
        // That of the system's country: "fr-CA" in Canada
        const QString country = QLocale::territoryToCode(system.territory());
        for (const QString &tag : std::as_const(candidates)) {
            if (countryOf(tag).compare(country, Qt::CaseInsensitive) == 0)
                return tag;
        }
        // That of the language's own country: "fr-FR", "en-US"
        const QString own = QLocale::territoryToCode(QLocale(language).territory());
        for (const QString &tag : std::as_const(candidates)) {
            if (countryOf(tag).compare(own, Qt::CaseInsensitive) == 0)
                return tag;
        }
        // The language alone: "fr"
        for (const QString &tag : std::as_const(candidates)) {
            if (countryOf(tag).isEmpty())
                return tag;
        }
        return candidates.first();
    };
    QString tag = pick(interfaceLanguage.toLower());
    if (tag.isEmpty())
        tag = pick(QLocale::languageToCode(system.language()));
    if (tag.isEmpty() && !available.isEmpty())
        tag = available.first();
    return tag;
}

QString SpellChecker::languageName(const QString &tag)
{
    const QString language = languageOf(tag);
    const QLocale locale(tag);
    if (language.isEmpty() || locale.language() == QLocale::C)
        return tag;
    QString name = Language::nativeName(language);
    if (!countryOf(tag).isEmpty() && locale.territory() != QLocale::AnyTerritory) {
        const QString country = locale.nativeTerritoryName();
        if (!country.isEmpty())
            name += QLatin1String(" (") + country + u')';
    }
    return name;
}
