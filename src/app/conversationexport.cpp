// SPDX-License-Identifier: GPL-3.0-or-later
#include "conversationexport.h"

#include "desktop.h"
#include "language.h"
#include "messagelog.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>

namespace {

const QString settingsGroup = QStringLiteral("export/");

// A day as the dates are written: 2026-12-07
QDate isoDay(const QString &text)
{
    return QDate::fromString(text.trimmed(), Qt::ISODate);
}

// A name of file made of this text: what the systems refuse in one replaced
QString fileName(QString text)
{
    static const QString refused = QStringLiteral("<>:\"/\\|?*");
    for (QChar &c : text) {
        if (c.unicode() < 32 || refused.contains(c))
            c = u'_';
    }
    // Windows drops a dot or a space at the end
    while (text.endsWith(u'.') || text.endsWith(u' '))
        text.chop(1);
    return text.trimmed();
}

} // namespace

ConversationExport::ConversationExport(MessageLog *log, const QString &settingsFile, QObject *parent)
    : QObject(parent)
    , m_log(log)
    , m_settingsFile(settingsFile)
{
    const QSettings settings(m_settingsFile, QSettings::IniFormat);
    m_format = settings.value(settingsGroup + QLatin1String("format")).toString() == QLatin1String("html") ? Html
                                                                                                         : Text;
    m_arrivals = settings.value(settingsGroup + QLatin1String("arrivals"), true).toBool();
    m_folder = settings.value(settingsGroup + QLatin1String("folder")).toString();
    m_countTimer.setSingleShot(true);
    m_countTimer.setInterval(150);
    connect(&m_countTimer, &QTimer::timeout, this, &ConversationExport::count);
    if (m_log) {
        connect(m_log, &MessageLog::conversationsLoaded, this, &ConversationExport::onConversationsLoaded);
        connect(m_log, &MessageLog::spanLoaded, this, &ConversationExport::onSpanLoaded);
        connect(m_log, &MessageLog::exportFinished, this, &ConversationExport::onExportFinished);
    }
}

void ConversationExport::save(const char *key, const QVariant &value) const
{
    QSettings(m_settingsFile, QSettings::IniFormat).setValue(settingsGroup + QLatin1String(key), value);
}

QString ConversationExport::networkName(const QString &key) const
{
    const QString name = m_networkNamer ? m_networkNamer(key) : QString();
    return name.isEmpty() ? key : name;
}

QVariantList ConversationExport::conversations() const
{
    QVariantList out;
    for (const LogConversation &c : m_conversations) {
        const QString network = networkName(c.network);
        out << QVariantMap{
            {QStringLiteral("network"), c.network},
            {QStringLiteral("networkName"), network},
            {QStringLiteral("buffer"), c.buffer},
            {QStringLiteral("label"), c.buffer + QStringLiteral(" · ") + network},
            {QStringLiteral("lines"), c.lines},
            {QStringLiteral("first"), c.first},
            {QStringLiteral("last"), c.last},
        };
    }
    return out;
}

void ConversationExport::setCurrent(int index)
{
    index = index >= 0 && index < m_conversations.size() ? index : -1;
    if (index == m_current)
        return;
    m_current = index;
    emit selectionChanged();
    emit suggestionChanged();
    recount();
}

void ConversationExport::setPeriod(Period period)
{
    if (period == m_period)
        return;
    m_period = period;
    // Days to start from: those of the conversation, to today
    if (period == Dates && m_from.isEmpty() && m_to.isEmpty() && m_current >= 0) {
        m_from = m_conversations.at(m_current).first.date().toString(Qt::ISODate);
        m_to = QDate::currentDate().toString(Qt::ISODate);
    }
    emit selectionChanged();
    emit suggestionChanged();
    recount();
}

void ConversationExport::setFrom(const QString &text)
{
    if (text.trimmed() == m_from)
        return;
    m_from = text.trimmed();
    emit selectionChanged();
    recount();
}

void ConversationExport::setTo(const QString &text)
{
    if (text.trimmed() == m_to)
        return;
    m_to = text.trimmed();
    emit selectionChanged();
    recount();
}

bool ConversationExport::datesValid() const
{
    if (m_period != Dates)
        return true;
    const QDate from = isoDay(m_from);
    const QDate to = isoDay(m_to);
    if ((!m_from.isEmpty() && !from.isValid()) || (!m_to.isEmpty() && !to.isValid()))
        return false;
    return !from.isValid() || !to.isValid() || from <= to;
}

void ConversationExport::setFormat(Format format)
{
    if (format == m_format)
        return;
    m_format = format;
    save("format", format == Html ? QStringLiteral("html") : QStringLiteral("text"));
    emit optionsChanged();
    emit suggestionChanged();
}

void ConversationExport::setArrivals(bool arrivals)
{
    if (arrivals == m_arrivals)
        return;
    m_arrivals = arrivals;
    save("arrivals", arrivals);
    emit optionsChanged();
    recount();
}

LogRange ConversationExport::range() const
{
    LogRange r;
    if (m_current >= 0) {
        r.network = m_conversations.at(m_current).network;
        r.buffer = m_conversations.at(m_current).buffer;
    }
    r.arrivals = m_arrivals;
    const QDate today = QDate::currentDate();
    switch (m_period) {
    case Everything:
        break;
    case Today:
        r.from = today.startOfDay();
        break;
    case Week:
        r.from = today.addDays(-6).startOfDay();
        break;
    case Month:
        r.from = today.addDays(-29).startOfDay();
        break;
    case Dates: {
        const QDate from = isoDay(m_from);
        const QDate to = isoDay(m_to);
        if (from.isValid())
            r.from = from.startOfDay();
        if (to.isValid())
            r.to = to.addDays(1).startOfDay();
        break;
    }
    }
    return r;
}

void ConversationExport::recount()
{
    m_counted = false;
    emit countChanged();
    m_countTimer.start();
}

void ConversationExport::count()
{
    if (!m_log || m_current < 0 || !datesValid()) {
        m_spanRequest = 0;
        m_span = {};
        m_counted = true;
        emit countChanged();
        emit suggestionChanged();
        return;
    }
    m_spanRequest = m_log->requestSpan(range());
}

void ConversationExport::onSpanLoaded(int requestId, const LogSpan &span)
{
    if (requestId != m_spanRequest)
        return;
    m_spanRequest = 0;
    m_span = span;
    m_counted = true;
    emit countChanged();
    emit suggestionChanged();
}

void ConversationExport::load(const QString &network, const QString &buffer)
{
    if (!m_log)
        return;
    if (!network.isEmpty()) {
        m_wantedNetwork = network;
        m_wantedBuffer = buffer;
    } else if (m_current >= 0) {
        m_wantedNetwork = m_conversations.at(m_current).network;
        m_wantedBuffer = m_conversations.at(m_current).buffer;
    }
    m_conversationsRequest = m_log->requestConversations();
    emit conversationsChanged();
}

void ConversationExport::onConversationsLoaded(int requestId, const QList<LogConversation> &conversations)
{
    if (requestId != m_conversationsRequest)
        return;
    m_conversationsRequest = 0;
    m_conversations = conversations;
    // By network, then by name
    std::stable_sort(m_conversations.begin(), m_conversations.end(),
                     [this](const LogConversation &a, const LogConversation &b) {
                         const int byNetwork = networkName(a.network).compare(networkName(b.network), Qt::CaseInsensitive);
                         if (byNetwork != 0)
                             return byNetwork < 0;
                         return a.buffer.compare(b.buffer, Qt::CaseInsensitive) < 0;
                     });
    m_current = -1;
    for (int i = 0; i < m_conversations.size(); ++i) {
        const LogConversation &c = m_conversations.at(i);
        if (c.network == m_wantedNetwork && c.buffer.compare(m_wantedBuffer, Qt::CaseInsensitive) == 0) {
            m_current = i;
            break;
        }
    }
    if (m_current < 0 && m_wantedNetwork.isEmpty() && !m_conversations.isEmpty())
        m_current = 0;
    emit conversationsChanged();
    emit selectionChanged();
    emit suggestionChanged();
    recount();
}

QUrl ConversationExport::folder() const
{
    if (!m_folder.isEmpty() && QFileInfo(m_folder).isDir())
        return QUrl::fromLocalFile(m_folder);
    const QString documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return QUrl::fromLocalFile(documents.isEmpty() ? QDir::homePath() : documents);
}

QUrl ConversationExport::suggestedFile() const
{
    QString name;
    if (m_current >= 0) {
        const LogConversation &c = m_conversations.at(m_current);
        name = c.buffer + QStringLiteral(" (") + networkName(c.network) + u')';
        if (m_counted && m_span.lines > 0) {
            const QDate first = m_span.first.date();
            const QDate last = m_span.last.date();
            name += u' ' + first.toString(Qt::ISODate);
            if (last != first)
                name += QStringLiteral(" - ") + last.toString(Qt::ISODate);
        }
        name = fileName(name);
    }
    if (name.isEmpty())
        name = QStringLiteral("adIRC");
    name += m_format == Html ? QStringLiteral(".html") : QStringLiteral(".txt");
    return QUrl::fromLocalFile(QDir(folder().toLocalFile()).filePath(name));
}

void ConversationExport::exportTo(const QUrl &file, const QString &timeFormat)
{
    if (!m_log || m_current < 0 || isBusy())
        return;
    QString path = file.toLocalFile();
    if (path.isEmpty()) {
        emit finished(false, 0, file.toDisplayString(), tr("This is not a file of this computer."));
        return;
    }
    // A name without an extension (file dialogs that add none): that of the
    // format
    if (QFileInfo(path).suffix().isEmpty())
        path += m_format == Html ? QStringLiteral(".html") : QStringLiteral(".txt");
    const LogConversation &c = m_conversations.at(m_current);
    LogExport::Options o;
    o.format = LogExport::Format(m_format);
    o.arrivals = m_arrivals;
    o.locale = QLocale(Language::current());
    o.timeFormat = timeFormat.isEmpty() ? QStringLiteral("HH:mm") : timeFormat;
    o.conversation = c.buffer;
    o.network = networkName(c.network);
    o.fromTo = tr("From %1 to %2");
    o.onDay = tr("On %1");
    o.deleted = tr("Message deleted");
    o.deletedBy = tr("Message deleted by %1");
    const QDateTime now = QDateTime::currentDateTime();
    o.footer = tr("Exported by adIRC on %1 at %2").arg(LogExport::date(now.date(), o.locale),
                                                         now.time().toString(o.timeFormat));
    m_exportPath = path;
    m_exportRequest = m_log->requestExport(range(), o, path);
    emit busyChanged();
}

void ConversationExport::onExportFinished(int requestId, qint64 lines, const QString &error)
{
    if (requestId != m_exportRequest)
        return;
    m_exportRequest = 0;
    // The folder proposed the next time
    if (error.isEmpty()) {
        m_folder = QFileInfo(m_exportPath).absolutePath();
        save("folder", m_folder);
        emit suggestionChanged();
    }
    emit busyChanged();
    emit finished(error.isEmpty(), lines, QDir::toNativeSeparators(m_exportPath), error);
}

void ConversationExport::showInFolder(const QString &path) const
{
    if (QFileInfo::exists(path))
        Desktop::reveal(path);
}

QString ConversationExport::dateText(const QDateTime &time) const
{
    return time.isValid() ? LogExport::date(time.date(), QLocale(Language::current())) : QString();
}
