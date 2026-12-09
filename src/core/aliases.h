// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <optional>

class QSettings;

// Personal commands (/alias), as mIRC's aliases and HexChat's user
// commands: a name and what it runs, one command or several separated by
// " | ", with $1..$9 for the words given, $1- for the words from the first
// on, $me for one's nick and $chan for the conversation. Kept in adIRC.ini
// ([aliases]); adIRC's own commands keep their names.
class Aliases : public QObject
{
    Q_OBJECT

public:
    struct Alias
    {
        QString name;
        QString expansion;
    };

    using QObject::QObject;

    const QList<Alias> &list() const { return m_aliases; }
    std::optional<QString> expansionOf(const QString &name) const;
    // False for a name that is not one (letters, digits, - and _)
    bool set(const QString &name, const QString &expansion);
    bool remove(const QString &name);
    static bool isValidName(const QString &name);

    // The commands an alias runs with these words: each one with its "/";
    // empty, with the number of the word missing, when one is missing
    static QStringList expand(const QString &expansion, const QString &args, const QString &me,
                              const QString &chan, int *missing = nullptr);

    // "name = expansion", a line each (Preferences)
    QString text() const;
    // Taken from that text: the lines that are not aliases
    QStringList setText(const QString &text);

    void load(QSettings &settings);
    void save(QSettings &settings) const;

signals:
    void changed();

private:
    QList<Alias> m_aliases;
};
