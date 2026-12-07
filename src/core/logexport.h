// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "logstore.h"

#include <QLocale>
#include <QString>
#include <QTextStream>

class QIODevice;

// A conversation of the logs written out, as plain text or as a web page:
// its name and its period at the top, then for each day a line with the
// date and the lines of that day with their time, and a footer.
namespace LogExport {

enum Format { Text, Html };

struct Options
{
    Format format = Text;
    // The arrivals, departures and nick changes (LogRange::arrivals)
    bool arrivals = true;
    // The language of the dates and of the page
    QLocale locale;
    // As the conversations show it (QDateTime::toString)
    QString timeFormat = QStringLiteral("HH:mm");
    QString conversation;
    QString network;
    // The period, from the first line to the last: "From %1 to %2", and
    // "On %1" when they are on the same day
    QString fromTo = QStringLiteral("From %1 to %2");
    QString onDay = QStringLiteral("On %1");
    QString footer;
    // A message deleted, by its author or by someone else (%1)
    QString deleted = QStringLiteral("Message deleted");
    QString deletedBy = QStringLiteral("Message deleted by %1");
};

// The arrivals, departures and nick changes
bool isArrival(int kind);

// A date as the period gives it (no weekday), in this language
QString date(const QDate &date, const QLocale &locale);

class Writer
{
public:
    Writer(QIODevice *device, const Options &options);

    // The top, with the period from the first line to the last (invalid:
    // none)
    void begin(const QDateTime &first, const QDateTime &last);
    // A line, after those of before; false when it is left out
    bool add(const LogEntry &entry);
    // The bottom; false when the device could not be written
    bool end();

    qint64 lines() const { return m_lines; }

private:
    void startDay(const QDate &day);

    QTextStream m_out;
    Options m_options;
    QDate m_day;
    qint64 m_lines = 0;
};

} // namespace LogExport
