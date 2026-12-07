// SPDX-License-Identifier: GPL-3.0-or-later
#include "logexport.h"

#include "ircformatter.h"

#include <QIODevice>
#include <QRegularExpression>

namespace LogExport {

namespace {

// The colors of the page: dark text on white, as on paper
IrcFormatter::ThemeColors pageColors()
{
    IrcFormatter::ThemeColors c;
    c.link = QStringLiteral("#0969da");
    c.code = QStringLiteral("#1f2328");
    c.codeBackground = QStringLiteral("#eff1f3");
    c.text = QStringLiteral("#1f2328");
    c.background = QStringLiteral("#ffffff");
    return c;
}

// A nickname's color, from its name as in the conversations, readable on
// white
QString nickColor(const QString &nick)
{
    static const char *const palette[] = {
        "#c0392b", "#9a6700", "#1a7f37", "#0e7c86", "#0969da", "#8250df", "#bc4c00", "#2f7d4f",
        "#cf222e", "#3b5bdb", "#a333c8", "#8a6d00", "#0a6f8f", "#b62324", "#4d7c0f", "#c2410c",
    };
    constexpr quint32 count = sizeof(palette) / sizeof(palette[0]);
    quint32 hash = 5381;
    for (QChar c : nick.toLower())
        hash = hash * 33 + c.unicode();
    return QLatin1String(palette[hash % count]);
}

bool isArrivalIn(int kind)
{
    return kind == LogKind::Join || kind == LogKind::Netjoin;
}

bool isDeparture(int kind)
{
    return kind == LogKind::Part || kind == LogKind::Quit || kind == LogKind::Kick || kind == LogKind::Netsplit;
}

bool isSaid(int kind)
{
    return kind == LogKind::Message || kind == LogKind::Action || kind == LogKind::Notice;
}

// A day as a line of its own: with its weekday, a capital first
QString dayText(const QDate &day, const QLocale &locale)
{
    QString text = locale.toString(day, QLocale::LongFormat);
    if (!text.isEmpty())
        text[0] = text.at(0).toUpper();
    return text;
}

const char kStyle[] =
    ":root { color-scheme: light; }\n"
    "body { margin: 0; padding: 2rem 1rem; background: #f6f8fa; color: #1f2328;\n"
    "       font: 15px/1.5 system-ui, -apple-system, \"Segoe UI\", Roboto, \"Noto Sans\", sans-serif; }\n"
    "main { max-width: 64rem; margin: 0 auto; padding: 1.5rem 2rem 2rem; background: #fff;\n"
    "       border: 1px solid #d1d9e0; border-radius: 12px; }\n"
    "h1 { margin: 0; font-size: 1.5rem; }\n"
    ".sub { margin: .25rem 0 1rem; color: #59636e; }\n"
    "table { border-collapse: collapse; width: 100%; }\n"
    "td { padding: 2px 6px; vertical-align: top; }\n"
    "td.t { width: 1%; white-space: nowrap; color: #59636e; font-variant-numeric: tabular-nums; }\n"
    "td.n { width: 1%; white-space: nowrap; text-align: right; font-weight: 600; }\n"
    "td.m { overflow-wrap: anywhere; }\n"
    "tr.day td { padding: 1.25rem 6px .35rem; border-bottom: 1px solid #d1d9e0; color: #59636e; font-weight: 600; }\n"
    "tr.ev td { color: #59636e; font-size: .93em; }\n"
    "tr.ev td.n { font-weight: normal; }\n"
    "tr.ev td.in { color: #1a7f37; }\n"
    "tr.ev td.out { color: #cf222e; }\n"
    "tr.act td.m { font-style: italic; }\n"
    "tr.hl td { background: #fff8c5; }\n"
    ".who { font-weight: 600; }\n"
    "a { color: #0969da; }\n"
    "footer { margin-top: 1.5rem; color: #59636e; font-size: .9em; }\n"
    "@media print { body { padding: 0; background: #fff; } main { border: 0; padding: 0; max-width: none; } }\n";

} // namespace

bool isArrival(int kind)
{
    return kind == LogKind::Join || kind == LogKind::Part || kind == LogKind::Quit || kind == LogKind::Nick
           || kind == LogKind::Netsplit || kind == LogKind::Netjoin;
}

QString date(const QDate &day, const QLocale &locale)
{
    // The long format without its weekday: "December 7, 2026", "7 décembre 2026"
    static const QRegularExpression weekday(QStringLiteral("d{4}[,.]?\\s*"));
    QString format = locale.dateFormat(QLocale::LongFormat);
    format.remove(weekday);
    return locale.toString(day, format.trimmed());
}

Writer::Writer(QIODevice *device, const Options &options)
    : m_out(device)
    , m_options(options)
{
    m_out.setEncoding(QStringConverter::Utf8);
}

void Writer::begin(const QDateTime &first, const QDateTime &last)
{
    const QLocale &locale = m_options.locale;
    QString period;
    if (first.isValid() && last.isValid()) {
        period = first.date() == last.date()
                     ? m_options.onDay.arg(date(first.date(), locale))
                     : m_options.fromTo.arg(date(first.date(), locale), date(last.date(), locale));
    }
    QString heading = m_options.conversation;
    if (!m_options.network.isEmpty())
        heading += QStringLiteral(" · ") + m_options.network;

    if (m_options.format == Text) {
        m_out << heading << '\n';
        if (!period.isEmpty())
            m_out << period << '\n';
        return;
    }
    QStringList sub;
    if (!m_options.network.isEmpty())
        sub << m_options.network;
    if (!period.isEmpty())
        sub << period;
    m_out << "<!DOCTYPE html>\n<html lang=\"" << locale.bcp47Name() << "\">\n<head>\n<meta charset=\"utf-8\">\n"
          << "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n"
          << "<meta name=\"generator\" content=\"adIRC\">\n"
          << "<title>" << heading.toHtmlEscaped() << "</title>\n<style>\n"
          << kStyle << "</style>\n</head>\n<body>\n<main>\n"
          << "<h1>" << m_options.conversation.toHtmlEscaped() << "</h1>\n"
          << "<p class=\"sub\">" << sub.join(QStringLiteral(" · ")).toHtmlEscaped() << "</p>\n"
          << "<table>\n";
}

void Writer::startDay(const QDate &day)
{
    const QString text = dayText(day, m_options.locale);
    if (m_options.format == Text)
        m_out << "\n--- " << text << " ---\n";
    else
        m_out << "<tr class=\"day\"><td colspan=\"3\">" << text.toHtmlEscaped() << "</td></tr>\n";
}

bool Writer::add(const LogEntry &e)
{
    if (!m_options.arrivals && isArrival(e.kind))
        return false;
    const QDate day = e.time.date();
    if (day != m_day) {
        startDay(day);
        m_day = day;
    }
    const QString time = e.time.toString(m_options.timeFormat);
    ++m_lines;
    // Deleted: said so, by whom when not by its author
    const bool byOther = !e.redactedBy.isEmpty() && e.redactedBy.compare(e.sender, Qt::CaseInsensitive) != 0;
    const QString deleted = !e.redacted ? QString()
                            : byOther   ? m_options.deletedBy.arg(e.redactedBy)
                                        : m_options.deleted;
    // A deleted action as a deleted message: who said it, and that
    const int kind = e.redacted && e.kind == LogKind::Action ? int(LogKind::Message) : e.kind;

    if (m_options.format == Text) {
        QString prefix;
        switch (kind) {
        case LogKind::Message:
            prefix = u'<' + e.sender + u'>';
            break;
        case LogKind::Action:
            prefix = QStringLiteral("* ") + e.sender;
            break;
        case LogKind::Notice:
            prefix = u'-' + e.sender + u'-';
            break;
        default:
            prefix = isArrivalIn(kind) ? QStringLiteral("-->")
                     : isDeparture(kind) ? QStringLiteral("<--")
                                         : QStringLiteral("---");
            break;
        }
        const QString lead = u'[' + time + QStringLiteral("] ") + prefix + u' ';
        QString text = e.redacted ? deleted : IrcFormatter::strip(e.text);
        // The lines of a message of several lines, under its first
        text.replace(u'\n', u'\n' + QString(lead.size(), u' '));
        m_out << lead << text << '\n';
        return true;
    }

    static const IrcFormatter::ThemeColors colors = pageColors();
    const QString sender = e.sender.toHtmlEscaped();
    const QString color = nickColor(e.sender);
    QString row;
    QString nick;
    QString body = e.redacted ? QStringLiteral("<em>%1</em>").arg(deleted.toHtmlEscaped())
                              : IrcFormatter::toHtml(e.text, colors);
    switch (kind) {
    case LogKind::Message:
        nick = QStringLiteral("<td class=\"n\" style=\"color:%1\">%2</td>").arg(color, sender);
        break;
    case LogKind::Action:
        row = QStringLiteral("act");
        nick = QStringLiteral("<td class=\"n\" style=\"color:%1\">•</td>").arg(color);
        body = QStringLiteral("<span class=\"who\" style=\"color:%1\">%2</span> ").arg(color, sender) + body;
        break;
    case LogKind::Notice:
        row = QStringLiteral("notice");
        nick = QStringLiteral("<td class=\"n\" style=\"color:%1\">-%2-</td>").arg(color, sender);
        break;
    default:
        row = QStringLiteral("ev");
        nick = isArrivalIn(kind) ? QStringLiteral("<td class=\"n in\">→</td>")
               : isDeparture(kind) ? QStringLiteral("<td class=\"n out\">←</td>")
                                   : QStringLiteral("<td class=\"n\">•</td>");
        break;
    }
    if (e.highlight && isSaid(e.kind))
        row += row.isEmpty() ? QStringLiteral("hl") : QStringLiteral(" hl");
    m_out << "<tr" << (row.isEmpty() ? QString() : QStringLiteral(" class=\"%1\"").arg(row)) << "><td class=\"t\">"
          << time.toHtmlEscaped() << "</td>" << nick << "<td class=\"m\">" << body << "</td></tr>\n";
    return true;
}

bool Writer::end()
{
    if (m_options.format == Text) {
        if (!m_options.footer.isEmpty())
            m_out << '\n' << m_options.footer << '\n';
    } else {
        m_out << "</table>\n";
        if (!m_options.footer.isEmpty())
            m_out << "<footer>" << m_options.footer.toHtmlEscaped() << "</footer>\n";
        m_out << "</main>\n</body>\n</html>\n";
    }
    m_out.flush();
    return m_out.status() == QTextStream::Ok;
}

} // namespace LogExport
