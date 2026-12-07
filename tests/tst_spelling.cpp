// SPDX-License-Identifier: GPL-3.0-or-later
#include "spellbackend.h"
#include "spellchecker.h"
#include "spelltext.h"

#include <QLocale>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

namespace {

using Dictionaries = QHash<QString, QSet<QString>>;

// Dictionaries made for the tests: a word in small letters is right with a
// capital too, as in a real one
class FakeBackend : public SpellBackend
{
public:
    explicit FakeBackend(Dictionaries dictionaries)
        : m_dictionaries(std::move(dictionaries))
    {
    }

    QStringList languages() const override
    {
        QStringList tags = m_dictionaries.keys();
        tags.sort();
        return tags;
    }

    bool setLanguage(const QString &tag) override
    {
        ++loads;
        if (!m_dictionaries.contains(tag))
            return false;
        language = tag;
        return true;
    }

    bool isCorrect(const QString &word) override
    {
        ++checks;
        const QSet<QString> words = m_dictionaries.value(language);
        return words.contains(word) || (word.at(0).isUpper() && words.contains(word.at(0).toLower() + word.mid(1)));
    }

    QStringList suggestions(const QString &word) override { return suggest.value(word); }

    QString language;
    int loads = 0;
    int checks = 0;
    QHash<QString, QStringList> suggest;

private:
    Dictionaries m_dictionaries;
};

Dictionaries dictionaries()
{
    return {
        {u"en-US"_s,
         {u"hello"_s, u"world"_s, u"how"_s, u"are"_s, u"you"_s, u"the"_s, u"idea"_s, u"arc"_s, u"en"_s, u"ciel"_s}},
        {u"fr-FR"_s,
         {u"bonjour"_s, u"historique"_s, u"aujourd'hui"_s, u"ici"_s, u"jusque"_s, u"peut"_s, u"être"_s, u"arc"_s,
          u"en"_s, u"ciel"_s}},
    };
}

// The words of a text, each where it is said to be
QStringList wordsOf(const QString &text)
{
    QStringList out;
    for (const SpellText::Word &word : SpellText::words(text)) {
        if (text.mid(word.start, word.length) != word.text)
            return {u"not at %1: %2"_s.arg(word.start).arg(word.text)};
        out << word.text;
    }
    return out;
}

// The words wrong, as "start:length"
QStringList ranges(const QVariantList &wrong)
{
    QStringList out;
    for (const QVariant &range : wrong) {
        const QVariantMap map = range.toMap();
        out << u"%1:%2"_s.arg(map.value(u"start"_s).toInt()).arg(map.value(u"length"_s).toInt());
    }
    return out;
}

} // namespace

class TestSpelling : public QObject
{
    Q_OBJECT

private slots:
    void words_data();
    void words();
    void positions();
    void defaultLanguage();
    void languageName();
    void checking();
    void frenchForms();
    void settings();
    void languages();
    void withoutDictionary();
    void systemChecker();
};

void TestSpelling::words_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<QStringList>("expected");

    QTest::newRow("text") << u"Hello wrold, how are you?"_s
                          << QStringList{u"Hello"_s, u"wrold"_s, u"how"_s, u"are"_s, u"you"_s};
    QTest::newRow("links, addresses, channels, paths")
        << u"see https://example.org/page and www.example.org or me@host.example, @alice in (#adirc) "
           u"/usr/bin ~/notes C:\\dir"_s
        << QStringList{u"see"_s, u"and"_s, u"or"_s, u"in"_s};
    QTest::newRow("digits, dots") << u"h264 2nd mp3 snake_case v1.2 3.5 e.g. example.org file.txt"_s
                                  << QStringList{};
    QTest::newRow("capitals") << u"IRC TLS adIRC WeeChat iPhone xD OK Ok Ça ÉTÉ l'IRC McDonald Jean-Pierre"_s
                              << QStringList{u"Ok"_s, u"Ça"_s, u"Jean-Pierre"_s};
    QTest::newRow("apostrophes, hyphens")
        << u"l'historique aujourd’hui peut-être 'quoted' students' -dash- rock'n'roll c'est-à-dire a--b"_s
        << QStringList{u"l'historique"_s, u"aujourd’hui"_s, u"peut-être"_s, u"quoted"_s, u"students"_s, u"dash"_s,
                       u"rock'n'roll"_s, u"c'est-à-dire"_s};
    QTest::newRow("one letter") << u"a b c y à I :D :p"_s << QStringList{};
    QTest::newRow("code") << u"run `make install` now and ``x`` too"_s
                          << QStringList{u"run"_s, u"now"_s, u"and"_s, u"too"_s};
    QTest::newRow("code not closed yet") << u"see `code here"_s << QStringList{u"see"_s, u"code"_s, u"here"_s};
    QTest::newRow("markers") << u"␂bold␂ and ␃04red␃ ␃4,12blue ␄FF8800orange␟under␟"_s
                             << QStringList{u"bold"_s, u"and"_s, u"red"_s, u"blue"_s, u"orange"_s, u"under"_s};
    QTest::newRow("unspaced scripts") << u"日本語 hello ไทย"_s << QStringList{u"hello"_s};
    QTest::newRow("other alphabets") << u"привет hello"_s << QStringList{u"привет"_s, u"hello"_s};
    QTest::newRow("emoji") << u"hello 😀world"_s << QStringList{u"hello"_s, u"world"_s};
    QTest::newRow("nick") << u"alice: hi there"_s << QStringList{u"alice"_s, u"hi"_s, u"there"_s};

    // Commands: only their text
    QTest::newRow("/join") << u"/join #adirc"_s << QStringList{};
    QTest::newRow("/me") << u"/me waves hello"_s << QStringList{u"waves"_s, u"hello"_s};
    QTest::newRow("/ME") << u"/ME shouts"_s << QStringList{u"shouts"_s};
    QTest::newRow("/me alone") << u"/me"_s << QStringList{};
    QTest::newRow("/msg") << u"/msg alice hello there"_s << QStringList{u"hello"_s, u"there"_s};
    QTest::newRow("/msg target only") << u"/msg alice"_s << QStringList{};
    QTest::newRow("/notice") << u"/notice bob sorry"_s << QStringList{u"sorry"_s};
    QTest::newRow("/query") << u"/query carol hi there"_s << QStringList{u"hi"_s, u"there"_s};
    QTest::newRow("/topic #channel") << u"/topic #adirc new topic"_s << QStringList{u"new"_s, u"topic"_s};
    QTest::newRow("/topic") << u"/topic new topic"_s << QStringList{u"new"_s, u"topic"_s};
    QTest::newRow("/part #channel") << u"/part #adirc see you"_s << QStringList{u"see"_s, u"you"_s};
    QTest::newRow("/kick") << u"/kick dave behave"_s << QStringList{u"behave"_s};
    QTest::newRow("/quit") << u"/quit good night"_s << QStringList{u"good"_s, u"night"_s};
    QTest::newRow("/away") << u"/away lunch"_s << QStringList{u"lunch"_s};
    QTest::newRow("/nick") << u"/nick newname"_s << QStringList{};
    QTest::newRow("/mode") << u"/mode +o alice"_s << QStringList{};
    QTest::newRow("//") << u"//usr is a path"_s << QStringList{u"is"_s, u"path"_s};
    QTest::newRow("lines") << u"first line\n/join #x\nsecond lign\n/me nods"_s
                           << QStringList{u"first"_s, u"line"_s, u"second"_s, u"lign"_s, u"nods"_s};
}

void TestSpelling::words()
{
    QFETCH(QString, text);
    QFETCH(QStringList, expected);
    QCOMPARE(wordsOf(text), expected);
}

void TestSpelling::positions()
{
    const QList<SpellText::Word> words = SpellText::words(u"first line\n/me waves\n😀 ok"_s);
    QCOMPARE(words.size(), 4);
    QCOMPARE(words.at(0), (SpellText::Word{0, 5, u"first"_s}));
    QCOMPARE(words.at(1), (SpellText::Word{6, 4, u"line"_s}));
    QCOMPARE(words.at(2), (SpellText::Word{15, 5, u"waves"_s}));
    // After the two halves of the emoji
    QCOMPARE(words.at(3), (SpellText::Word{24, 2, u"ok"_s}));
    QCOMPARE(words.at(3).end(), 26);

    QCOMPARE(SpellText::textStart(u"hello"), 0);
    QCOMPARE(SpellText::textStart(u"//x"), 1);
    QCOMPARE(SpellText::textStart(u"/me waves"), 3);
    QCOMPARE(SpellText::textStart(u"/msg alice hi"), 10);
    QCOMPARE(SpellText::textStart(u"/join #x"), -1);
    QCOMPARE(SpellText::textStart(u"/quit"), -1);
}

void TestSpelling::defaultLanguage()
{
    const QStringList available{u"de"_s, u"en-GB"_s, u"en-US"_s, u"fr-CA"_s, u"fr-FR"_s};
    // That of the system's country
    QCOMPARE(SpellChecker::defaultLanguage(available, u"fr"_s, QLocale(u"fr_CA"_s)), u"fr-CA"_s);
    QCOMPARE(SpellChecker::defaultLanguage(available, u"en"_s, QLocale(u"en_GB"_s)), u"en-GB"_s);
    // That of the language's own country
    QCOMPARE(SpellChecker::defaultLanguage(available, u"fr"_s, QLocale(u"en_US"_s)), u"fr-FR"_s);
    QCOMPARE(SpellChecker::defaultLanguage(available, u"en"_s, QLocale(u"fr_FR"_s)), u"en-US"_s);
    // The language alone
    QCOMPARE(SpellChecker::defaultLanguage(available, u"de"_s, QLocale(u"de_AT"_s)), u"de"_s);
    QCOMPARE(SpellChecker::defaultLanguage({u"en"_s, u"en-GB"_s}, u"en"_s, QLocale(u"en_US"_s)), u"en"_s);
    // None in the interface's language: one in the system's, else the first
    QCOMPARE(SpellChecker::defaultLanguage(available, u"it"_s, QLocale(u"fr_BE"_s)), u"fr-FR"_s);
    QCOMPARE(SpellChecker::defaultLanguage({u"es-ES"_s}, u"it"_s, QLocale(u"de_DE"_s)), u"es-ES"_s);
    QCOMPARE(SpellChecker::defaultLanguage({}, u"en"_s, QLocale(u"en_US"_s)), QString());
}

void TestSpelling::languageName()
{
    QCOMPARE(SpellChecker::languageName(u"fr-FR"_s), u"Français (France)"_s);
    QCOMPARE(SpellChecker::languageName(u"en"_s), u"English"_s);
    QCOMPARE(SpellChecker::languageName(u"en-GB"_s), u"English (United Kingdom)"_s);
    QCOMPARE(SpellChecker::languageName(u"de-DE"_s), u"Deutsch (Deutschland)"_s);
    QCOMPARE(SpellChecker::languageName(u"xx-YY"_s), u"xx-YY"_s);
}

void TestSpelling::checking()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString ini = dir.filePath(u"adIRC.ini"_s);
    auto backend = std::make_unique<FakeBackend>(dictionaries());
    FakeBackend *fake = backend.get();
    SpellChecker checker(ini, std::move(backend));
    checker.setInterfaceLanguage(u"en"_s);
    QVERIFY(checker.available());
    QVERIFY(checker.enabled());
    QCOMPARE(checker.current(), u"en-US"_s);
    QCOMPARE(checker.currentName(), u"English (United States)"_s);
    // The dictionary is read when a word is first checked
    QCOMPARE(fake->loads, 0);
    QCOMPARE(ranges(checker.check(u"42 :) #adirc https://example.org"_s)), QStringList{});
    QCOMPARE(fake->loads, 0);

    QCOMPARE(ranges(checker.check(u"Hello wrold, how are yuo?"_s)), (QStringList{u"6:5"_s, u"21:3"_s}));
    QCOMPARE(fake->loads, 1);
    QCOMPARE(fake->language, u"en-US"_s);
    // The word being written is left alone, not once finished
    QCOMPARE(ranges(checker.check(u"Hello wrold"_s, 11)), QStringList{});
    QCOMPARE(ranges(checker.check(u"Hello wrold "_s, 12)), QStringList{u"6:5"_s});
    QCOMPARE(ranges(checker.check(u"Hello wrold"_s, 3)), QStringList{u"6:5"_s});
    // A word is asked once
    const int checks = fake->checks;
    checker.check(u"Hello wrold, how are yuo?"_s);
    QCOMPARE(fake->checks, checks);

    // The names of the conversation
    QObject conversation;
    QObject other;
    checker.setNameFinder([&](QObject *context, const QString &word) {
        return context == &conversation && word.compare(u"zoltan"_s, Qt::CaseInsensitive) == 0;
    });
    QCOMPARE(ranges(checker.check(u"zoltan: hello"_s)), QStringList{u"0:6"_s});
    QCOMPARE(ranges(checker.check(u"zoltan: hello"_s, -1, &other)), QStringList{u"0:6"_s});
    QCOMPARE(ranges(checker.check(u"Zoltan: hello"_s, -1, &conversation)), QStringList{});
    QCOMPARE(ranges(checker.check(u"Zoltan's idea, zoltan’s"_s, -1, &conversation)), QStringList{});
    // After an elision
    QCOMPARE(ranges(checker.check(u"d'Zoltan l’zoltan"_s, -1, &conversation)), QStringList{});
    QCOMPARE(ranges(checker.check(u"hello's xyzab'zoltan"_s, -1, &conversation)), (QStringList{u"0:7"_s, u"8:12"_s}));

    // Added to the dictionary: kept, whatever the case
    QSignalSpy revisions(&checker, &SpellChecker::revisionChanged);
    QSignalSpy words(&checker, &SpellChecker::wordsChanged);
    checker.addWord(u"Wrold"_s);
    QCOMPARE(checker.words(), QStringList{u"Wrold"_s});
    QCOMPARE(words.size(), 1);
    QCOMPARE(revisions.size(), 1);
    QCOMPARE(ranges(checker.check(u"hello wrold WROLD-world"_s)), QStringList{});
    checker.addWord(u"wrold"_s);
    QCOMPARE(words.size(), 1);
    QCOMPARE(QSettings(ini, QSettings::IniFormat).value(u"spelling/words"_s).toStringList(), QStringList{u"Wrold"_s});

    // Ignored: until the checker goes, not kept
    checker.ignoreWord(u"yuo"_s);
    QCOMPARE(revisions.size(), 2);
    QCOMPARE(ranges(checker.check(u"Yuo"_s)), QStringList{});
    QCOMPARE(checker.words(), QStringList{u"Wrold"_s});

    // As the preferences give them: a line of several words, each once, by
    // the order of the alphabet
    checker.setWords({u"zeta"_s, u"alpha beta"_s, QString(), u"Alpha"_s});
    QCOMPARE(checker.words(), (QStringList{u"alpha"_s, u"beta"_s, u"zeta"_s}));
    QCOMPARE(words.size(), 2);
    QCOMPARE(revisions.size(), 3);
    QCOMPARE(ranges(checker.check(u"wrold zeta"_s)), QStringList{u"0:5"_s});
    checker.setWords({});
    QVERIFY(!QSettings(ini, QSettings::IniFormat).contains(u"spelling/words"_s));

    // What a word could be: not itself, each once, six at most
    fake->suggest.insert(u"wrold"_s, {u"world"_s, u"wrold"_s, u"world"_s, u"would"_s, u"wold"_s, u"word"_s,
                                      u"weld"_s, u"wield"_s, u"worlds"_s});
    QCOMPARE(checker.suggestions(u"wrold"_s),
             (QStringList{u"world"_s, u"would"_s, u"wold"_s, u"word"_s, u"weld"_s, u"wield"_s}));

    // Turned off: nothing is wrong
    QSignalSpy enabled(&checker, &SpellChecker::enabledChanged);
    checker.setEnabled(false);
    QCOMPARE(enabled.size(), 1);
    QCOMPARE(revisions.size(), 5);
    QCOMPARE(checker.check(u"wrold"_s), QVariantList());
    QCOMPARE(QSettings(ini, QSettings::IniFormat).value(u"spelling/enabled"_s).toBool(), false);
    checker.setEnabled(true);
    QCOMPARE(ranges(checker.check(u"wrold"_s)), QStringList{u"0:5"_s});
}

// The apostrophes and hyphens of French, a word of another alphabet
void TestSpelling::frenchForms()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto backend = std::make_unique<FakeBackend>(dictionaries());
    FakeBackend *fake = backend.get();
    SpellChecker checker(dir.filePath(u"adIRC.ini"_s), std::move(backend));
    checker.setInterfaceLanguage(u"fr"_s);
    QCOMPARE(checker.current(), u"fr-FR"_s);

    QVERIFY(checker.isCorrect(u"Bonjour"_s));
    // The other apostrophe
    QVERIFY(checker.isCorrect(u"aujourd’hui"_s));
    // Elisions: a letter or two, or a word that ends with an "e"
    QVERIFY(checker.isCorrect(u"l'historique"_s));
    QVERIFY(checker.isCorrect(u"l’historique"_s));
    QVERIFY(checker.isCorrect(u"jusqu'ici"_s));
    QVERIFY(!checker.isCorrect(u"xyzab'ici"_s));
    QVERIFY(!checker.isCorrect(u"l'histoirque"_s));
    // The parts of a word with hyphens
    QVERIFY(checker.isCorrect(u"peut-être"_s));
    QVERIFY(checker.isCorrect(u"arc-en-ciel"_s));
    QVERIFY(!checker.isCorrect(u"arc-en-cile"_s));
    // Another alphabet: not French
    QVERIFY(checker.isCorrect(u"привет"_s));
    QCOMPARE(ranges(checker.check(u"bonjuor привет"_s)), QStringList{u"0:7"_s});

    // Suggested with the apostrophe of the word
    fake->suggest.insert(u"aujourd’hiu"_s, {u"aujourd'hui"_s});
    QCOMPARE(checker.suggestions(u"aujourd’hiu"_s), QStringList{u"aujourd’hui"_s});
    fake->suggest.insert(u"aujourd'hiu"_s, {u"aujourd'hui"_s});
    QCOMPARE(checker.suggestions(u"aujourd'hiu"_s), QStringList{u"aujourd'hui"_s});
}

void TestSpelling::settings()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString ini = dir.filePath(u"adIRC.ini"_s);
    {
        SpellChecker checker(ini, std::make_unique<FakeBackend>(dictionaries()));
        checker.setInterfaceLanguage(u"en"_s);
        QSignalSpy language(&checker, &SpellChecker::languageChanged);
        checker.setLanguage(u"fr-FR"_s);
        QCOMPARE(language.size(), 1);
        QCOMPARE(checker.current(), u"fr-FR"_s);
        checker.setEnabled(false);
        checker.addWord(u"adirc"_s);
    }
    QCOMPARE(QSettings(ini, QSettings::IniFormat).value(u"spelling/language"_s).toString(), u"fr-FR"_s);

    // Read back
    SpellChecker again(ini, std::make_unique<FakeBackend>(dictionaries()));
    again.setInterfaceLanguage(u"en"_s);
    QVERIFY(!again.enabled());
    QCOMPARE(again.language(), u"fr-FR"_s);
    QCOMPARE(again.current(), u"fr-FR"_s);
    QCOMPARE(again.words(), QStringList{u"adirc"_s});

    // Back to that of the interface: the setting goes
    QSignalSpy language(&again, &SpellChecker::languageChanged);
    again.setLanguage(QString());
    QCOMPARE(again.current(), u"en-US"_s);
    QCOMPARE(language.size(), 1);
    QVERIFY(!QSettings(ini, QSettings::IniFormat).contains(u"spelling/language"_s));
    // Named, it is the same dictionary: another setting all the same
    again.setLanguage(u"en-US"_s);
    QCOMPARE(language.size(), 2);
    QCOMPARE(again.current(), u"en-US"_s);
}

// The dictionary by default follows the language of the interface; one that
// is no longer there gives way to it
void TestSpelling::languages()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto backend = std::make_unique<FakeBackend>(dictionaries());
    FakeBackend *fake = backend.get();
    SpellChecker checker(dir.filePath(u"adIRC.ini"_s), std::move(backend));
    QCOMPARE(checker.languages().size(), 2);
    const QVariantMap first = checker.languages().first().toMap();
    QCOMPARE(first.value(u"tag"_s).toString(), u"en-US"_s);
    QCOMPARE(first.value(u"name"_s).toString(), u"English (United States)"_s);

    QSignalSpy language(&checker, &SpellChecker::languageChanged);
    QSignalSpy revisions(&checker, &SpellChecker::revisionChanged);
    checker.setInterfaceLanguage(u"fr"_s);
    QCOMPARE(checker.current(), u"fr-FR"_s);
    QCOMPARE(language.size(), 1);
    QCOMPARE(revisions.size(), 1);
    QVERIFY(checker.isCorrect(u"bonjour"_s));
    QCOMPARE(fake->language, u"fr-FR"_s);
    checker.setInterfaceLanguage(u"en"_s);
    QCOMPARE(checker.current(), u"en-US"_s);
    QVERIFY(!checker.isCorrect(u"bonjour"_s));
    QCOMPARE(fake->language, u"en-US"_s);

    // Chosen, whatever the interface's
    checker.setLanguage(u"fr-FR"_s);
    checker.setInterfaceLanguage(u"de"_s);
    QCOMPARE(checker.current(), u"fr-FR"_s);
    // Not there
    checker.setLanguage(u"pt-BR"_s);
    QCOMPARE(checker.language(), u"pt-BR"_s);
    QVERIFY(!checker.current().isEmpty());
    QVERIFY(checker.current() != u"pt-BR"_s);

    // Not those of regions of the world (Windows' "fr-029", the Caribbean)
    SpellChecker regions(dir.filePath(u"regions.ini"_s),
                         std::make_unique<FakeBackend>(Dictionaries{{u"fr-FR"_s, {}}, {u"fr-029"_s, {}}, {u"fr"_s, {}}}));
    QStringList tags;
    for (const QVariant &language : regions.languages())
        tags << language.toMap().value(u"tag"_s).toString();
    QCOMPARE(tags, (QStringList{u"fr"_s, u"fr-FR"_s}));
}

void TestSpelling::withoutDictionary()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    SpellChecker checker(dir.filePath(u"adIRC.ini"_s), nullptr);
    QVERIFY(!checker.available());
    QCOMPARE(checker.current(), QString());
    QCOMPARE(checker.currentName(), QString());
    QCOMPARE(checker.check(u"wrold"_s), QVariantList());
    QCOMPARE(checker.suggestions(u"wrold"_s), QStringList());
    QVERIFY(checker.isCorrect(u"wrold"_s));
}

// The system's own (Windows, macOS, Hunspell), where it has English; French
// too where it has it. Nothing is added to it.
void TestSpelling::systemChecker()
{
    std::unique_ptr<SpellBackend> backend = SpellBackend::createSystem();
    if (!backend)
        QSKIP("No spell checker on this system");
    const QStringList languages = backend->languages();
    qInfo() << "Dictionaries:" << languages;
    QString english;
    for (const QString &tag : languages) {
        if (tag == u"en-US" || (english.isEmpty() && tag.startsWith(u"en")))
            english = tag;
    }
    if (english.isEmpty())
        QSKIP("No English dictionary");
    QVERIFY(!backend->setLanguage(u"xx-XX"_s));
    QVERIFY(backend->setLanguage(english));
    QVERIFY(backend->isCorrect(u"hello"_s));
    QVERIFY(backend->isCorrect(u"Hello"_s));
    QVERIFY(!backend->isCorrect(u"recieve"_s));
    QVERIFY(backend->suggestions(u"recieve"_s).contains(u"receive"_s));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    SpellChecker checker(dir.filePath(u"adIRC.ini"_s), std::move(backend));
    checker.setLanguage(english);
    QCOMPARE(ranges(checker.check(u"I don't think it’s wrong, recieve it"_s)), QStringList{u"26:7"_s});
    QVERIFY(checker.suggestions(u"recieve"_s).contains(u"receive"_s));

    QString french;
    for (const QString &tag : languages) {
        if (tag == u"fr-FR" || (french.isEmpty() && tag.startsWith(u"fr")))
            french = tag;
    }
    if (french.isEmpty())
        QSKIP("No French dictionary");
    checker.setLanguage(french);
    QCOMPARE(ranges(checker.check(u"Aujourd'hui l'historique, aujourd’hui l’historique : c'est-à-dire "
                                  u"jusqu'ici, qu'il soit peut-être là, mais l'histoirque"_s)),
             QStringList{u"107:12"_s});
}

QTEST_GUILESS_MAIN(TestSpelling)
#include "tst_spelling.moc"
