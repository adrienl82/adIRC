// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QChar>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <memory>

class QLocale;
class SpellBackend;

// The spelling of what the user writes (InputBar), with a dictionary of the
// system (SpellBackend): the words that are not in it, and what they could
// be. Right too: the nicks of the conversation, the words added to the
// dictionary (spelling/words in adIRC.ini) and those ignored until adIRC
// quits. The words checked are those SpellText gives.
class SpellChecker : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Client.spelling")
    // A dictionary to check with
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    // The dictionary chosen ("fr-FR"), "" for that of the interface's language
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY languageChanged)
    // The one used, and its name ("Français (France)")
    Q_PROPERTY(QString current READ current NOTIFY languageChanged)
    Q_PROPERTY(QString currentName READ currentName NOTIFY languageChanged)
    // The name of that of the interface's language
    Q_PROPERTY(QString defaultName READ defaultName NOTIFY languageChanged)
    // The dictionaries, {tag, name}, by name
    Q_PROPERTY(QVariantList languages READ languages CONSTANT)
    // The words added, as written
    Q_PROPERTY(QStringList words READ words WRITE setWords NOTIFY wordsChanged)
    // Another each time a word may go from right to wrong or back: what is
    // written is checked again
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)

public:
    // Whether a word is a name in a conversation (`context`): a nick there
    using NameFinder = std::function<bool(QObject *context, const QString &word)>;

    SpellChecker(const QString &settingsFile, std::unique_ptr<SpellBackend> backend, QObject *parent = nullptr);
    ~SpellChecker() override;

    bool available() const;
    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);
    QString language() const { return m_language; }
    void setLanguage(const QString &tag);
    QString current() const { return m_current; }
    QString currentName() const;
    QString defaultName() const;
    QVariantList languages() const { return m_languages; }
    QStringList words() const { return m_words; }
    void setWords(const QStringList &words);
    int revision() const { return m_revision; }

    void setNameFinder(NameFinder finder) { m_nameFinder = std::move(finder); }
    // The language of the interface ("fr"): that of the dictionary by default
    void setInterfaceLanguage(const QString &code);

    // The words wrong in `text`, as {start, length}; the one being written,
    // which ends at `cursor`, is left alone
    Q_INVOKABLE QVariantList check(const QString &text, int cursor = -1, QObject *context = nullptr);
    // What a word could be, the likeliest first
    Q_INVOKABLE QStringList suggestions(const QString &word);
    // Right from now on: kept in the dictionary, or until adIRC quits
    Q_INVOKABLE void addWord(const QString &word);
    Q_INVOKABLE void ignoreWord(const QString &word);

    // A word alone, as SpellText::words gives them
    bool isCorrect(const QString &word, QObject *context = nullptr);

    // The dictionary for the language of the interface among `available`:
    // that of the system's country, of the language's own, the language
    // alone; else one of the system's language, else the first
    static QString defaultLanguage(const QStringList &available, const QString &interfaceLanguage,
                                   const QLocale &system);
    // "Français (France)", "English"
    static QString languageName(const QString &tag);

signals:
    void enabledChanged();
    void languageChanged();
    void wordsChanged();
    void revisionChanged();

private:
    void updateCurrent();
    void load();
    bool known(const QString &word);
    bool inDictionary(const QString &word);
    bool elides(const QString &before);
    void changed();
    void saveWords();

    QString m_settingsFile;
    std::unique_ptr<SpellBackend> m_backend;
    QStringList m_available;
    QVariantList m_languages;
    bool m_enabled = true;
    QString m_language;
    QString m_interfaceLanguage = QStringLiteral("en");
    // The dictionary used, and whether it is loaded and could be
    QString m_current;
    bool m_loaded = false;
    bool m_ready = false;
    // Its alphabet: a word written in another is not of its language
    QChar::Script m_script = QChar::Script_Unknown;
    QStringList m_words;
    // In small letters
    QSet<QString> m_added;
    QSet<QString> m_ignored;
    QHash<QString, bool> m_cache;
    NameFinder m_nameFinder;
    int m_revision = 0;
};
