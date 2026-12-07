// SPDX-License-Identifier: GPL-3.0-or-later
#include "spellbackend.h"

#include <QHash>

#import <AppKit/AppKit.h>

namespace {

// The spell checker of macOS (NSSpellChecker): its dictionaries, with the
// words the user taught it. Nothing is taught to it from here.
class MacSpellBackend final : public SpellBackend
{
public:
    MacSpellBackend()
        : m_document([NSSpellChecker uniqueSpellDocumentTag])
    {
        @autoreleasepool {
            for (NSString *name in [[NSSpellChecker sharedSpellChecker] availableLanguages]) {
                const QString native = QString::fromNSString(name);
                QString tag = native;
                tag.replace(u'_', u'-');
                if (!m_names.contains(tag)) {
                    m_names.insert(tag, native);
                    m_tags << tag;
                }
            }
        }
    }

    ~MacSpellBackend() override
    {
        if ([NSSpellChecker sharedSpellCheckerExists])
            [[NSSpellChecker sharedSpellChecker] closeSpellDocumentWithTag:m_document];
    }

    QStringList languages() const override { return m_tags; }

    bool setLanguage(const QString &tag) override
    {
        m_language = m_names.value(tag);
        return !m_language.isEmpty();
    }

    bool isCorrect(const QString &word) override
    {
        if (m_language.isEmpty())
            return true;
        bool right = true;
        @autoreleasepool {
            const NSRange wrong = [[NSSpellChecker sharedSpellChecker] checkSpellingOfString:word.toNSString()
                                                                                  startingAt:0
                                                                                    language:m_language.toNSString()
                                                                                        wrap:NO
                                                                      inSpellDocumentWithTag:m_document
                                                                                   wordCount:nullptr];
            right = wrong.location == NSNotFound || wrong.length == 0;
        }
        return right;
    }

    QStringList suggestions(const QString &word) override
    {
        QStringList out;
        if (m_language.isEmpty())
            return out;
        @autoreleasepool {
            NSString *string = word.toNSString();
            NSArray<NSString *> *guesses = [[NSSpellChecker sharedSpellChecker]
                guessesForWordRange:NSMakeRange(0, string.length)
                           inString:string
                           language:m_language.toNSString()
             inSpellDocumentWithTag:m_document];
            for (NSString *guess in guesses)
                out << QString::fromNSString(guess);
        }
        return out;
    }

private:
    NSInteger m_document;
    // As macOS names them: "en-GB" is "en_GB"
    QHash<QString, QString> m_names;
    QStringList m_tags;
    QString m_language;
};

} // namespace

std::unique_ptr<SpellBackend> SpellBackend::createSystem()
{
    auto backend = std::make_unique<MacSpellBackend>();
    if (backend->languages().isEmpty())
        return nullptr;
    return backend;
}
