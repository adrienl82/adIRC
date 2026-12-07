// SPDX-License-Identifier: GPL-3.0-or-later
#include "spellbackend.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QStringEncoder>

#include <hunspell.h>

namespace {

// Where the dictionaries are: DICPATH, then the user's and the system's data
// folders (~/.local/share/hunspell, /usr/share/hunspell, /usr/share/myspell)
QStringList folders()
{
    QStringList out = qEnvironmentVariable("DICPATH").split(u':', Qt::SkipEmptyParts);
    for (const QString &data : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation)) {
        out << data + QLatin1String("/hunspell") << data + QLatin1String("/myspell")
            << data + QLatin1String("/myspell/dicts");
    }
    out.removeDuplicates();
    return out;
}

// "en_US" → "en-US", "de_DE_frami" → "de-DE", "fr" → "fr"; "" for a file
// that is not named after a language
QString languageTag(const QString &name)
{
    QString normalized = name;
    normalized.replace(u'-', u'_');
    const QStringList parts = normalized.split(u'_');
    const QString &language = parts.first();
    if (language.size() < 2 || language.size() > 3)
        return {};
    for (QChar c : language) {
        if (c < u'a' || c > u'z')
            return {};
    }
    if (parts.size() > 1 && parts.at(1).size() == 2 && parts.at(1).at(0).isUpper() && parts.at(1).at(1).isUpper())
        return language + u'-' + parts.at(1);
    return language;
}

// Hunspell's dictionaries (a .aff and a .dic): those of the packages of the
// system (hunspell-fr, hunspell-en-us...) or put in ~/.local/share/hunspell
class HunspellBackend final : public SpellBackend
{
public:
    HunspellBackend()
    {
        for (const QString &folder : folders()) {
            const QDir dir(folder);
            const QFileInfoList files = dir.entryInfoList({QStringLiteral("*.dic")}, QDir::Files | QDir::Readable, QDir::Name);
            for (const QFileInfo &dic : files) {
                const QString base = dic.completeBaseName();
                const QString tag = languageTag(base);
                // Not a dictionary of words (hyphenation): no .aff
                if (tag.isEmpty() || m_files.contains(tag) || !dir.exists(base + QLatin1String(".aff")))
                    continue;
                m_files.insert(tag, dir.filePath(base));
                m_tags << tag;
            }
        }
    }

    ~HunspellBackend() override { close(); }

    QStringList languages() const override { return m_tags; }

    bool setLanguage(const QString &tag) override
    {
        close();
        const QString base = m_files.value(tag);
        if (base.isEmpty())
            return false;
        const QByteArray aff = QFile::encodeName(base + QLatin1String(".aff"));
        const QByteArray dic = QFile::encodeName(base + QLatin1String(".dic"));
        m_handle = Hunspell_create(aff.constData(), dic.constData());
        if (!m_handle)
            return false;
        // The encoding of the dictionary: "UTF-8", "ISO8859-1", "microsoft-cp1251"...
        QByteArray encoding = Hunspell_get_dic_encoding(m_handle);
        if (encoding.startsWith("ISO8859"))
            encoding.insert(3, '-');
        else if (encoding.startsWith("microsoft-cp"))
            encoding = "windows-" + encoding.mid(12);
        m_encoder = QStringEncoder(encoding.constData());
        m_decoder = QStringDecoder(encoding.constData());
        if (!m_encoder.isValid() || !m_decoder.isValid()) {
            m_encoder = QStringEncoder(QStringConverter::Utf8);
            m_decoder = QStringDecoder(QStringConverter::Utf8);
        }
        return true;
    }

    bool isCorrect(const QString &word) override
    {
        if (!m_handle)
            return true;
        const QByteArray bytes = m_encoder.encode(word);
        // Letters the dictionary cannot write: not of its language
        if (m_encoder.hasError()) {
            m_encoder.resetState();
            return true;
        }
        return Hunspell_spell(m_handle, bytes.constData()) != 0;
    }

    QStringList suggestions(const QString &word) override
    {
        QStringList out;
        if (!m_handle)
            return out;
        const QByteArray bytes = m_encoder.encode(word);
        m_encoder.resetState();
        char **list = nullptr;
        const int count = Hunspell_suggest(m_handle, &list, bytes.constData());
        for (int i = 0; i < count; ++i)
            out << QString(m_decoder.decode(QByteArrayView(list[i])));
        m_decoder.resetState();
        if (count > 0)
            Hunspell_free_list(m_handle, &list, count);
        return out;
    }

private:
    void close()
    {
        if (m_handle)
            Hunspell_destroy(m_handle);
        m_handle = nullptr;
    }

    // By language tag: the path of its .aff and .dic, without the extension
    QHash<QString, QString> m_files;
    QStringList m_tags;
    Hunhandle *m_handle = nullptr;
    QStringEncoder m_encoder{QStringConverter::Utf8};
    QStringDecoder m_decoder{QStringConverter::Utf8};
};

} // namespace

std::unique_ptr<SpellBackend> SpellBackend::createSystem()
{
    auto backend = std::make_unique<HunspellBackend>();
    if (backend->languages().isEmpty())
        return nullptr;
    return backend;
}
