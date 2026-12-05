// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QFlags>
#include <QList>
#include <QString>
#include <QStringList>

// The people whose messages are not shown, by nick!user@host mask with the
// * and ? wildcards, and what of theirs is ignored. In the settings, one
// line per person: "mask [type...]", e.g. "*!*@spam.example" (everything)
// or "bob!*@* private notice".
class IgnoreList
{
public:
    enum Type {
        Channel = 0x01, // their messages in channels
        Private = 0x02, // their private messages
        Notice = 0x04,
        Ctcp = 0x08,    // CTCP requests (not answered) and replies
        Invite = 0x10,
        Dcc = 0x20,
        All = 0x3f,
    };
    Q_DECLARE_FLAGS(Types, Type)

    struct Entry
    {
        QString mask;
        Types types = All;

        bool operator==(const Entry &other) const = default;
    };

    // A full mask: "nick" -> "nick!*@*", "user@host" -> "*!user@host",
    // "nick!user" -> "nick!user@*"; an empty part matches anything
    static QString normalizedMask(const QString &text);
    // The * and ? wildcards, case-insensitive the IRC way ([]\~ are the
    // capitals of {}|^); any other character stands for itself
    static bool matches(const QString &mask, const QString &address);

    // "mask [type...]": false without a mask. Unknown words are left out
    // (and listed in `unknown`); no type at all means everything.
    static bool parse(const QString &line, Entry *entry, QStringList *unknown = nullptr);
    // The words of the types: "channel private notice ctcp invite dcc"
    static QStringList typeNames();
    // "everything", or the types in words: "private notice"
    static QString describe(Types types);

    static IgnoreList fromLines(const QStringList &lines);
    QStringList toLines() const;

    QList<Entry> entries() const { return m_entries; }
    bool isEmpty() const { return m_entries.isEmpty(); }

    // Adds a mask, or changes the types of the same mask already there
    // (returns false when nothing changed)
    bool add(const Entry &entry);
    // Removes a mask (as normalizedMask writes it, any case)
    bool remove(const QString &mask);
    // Removes the masks that match someone's address; returns them
    QStringList removeMatching(const QString &address);

    // Whether this kind of message from nick!user@host is ignored
    bool ignores(const QString &address, Type type) const;
    // The masks that match an address, whatever their types
    QStringList matching(const QString &address) const;

private:
    qsizetype indexOf(const QString &mask) const;

    QList<Entry> m_entries;
};
Q_DECLARE_OPERATORS_FOR_FLAGS(IgnoreList::Types)
