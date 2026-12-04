// SPDX-License-Identifier: GPL-3.0-or-later
#include "clientcontroller.h"

#include "ircsession.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <QSettings>

namespace {

IrcConnection::Settings settingsFromMap(const QVariantMap &c)
{
    IrcConnection::Settings s;
    s.host = c.value(QStringLiteral("host")).toString().trimmed();
    s.port = quint16(c.value(QStringLiteral("port"), 6697).toUInt());
    s.tls = c.value(QStringLiteral("tls"), true).toBool();
    s.nick = c.value(QStringLiteral("nick")).toString().trimmed();
    s.user = c.value(QStringLiteral("user")).toString().trimmed();
    s.realName = c.value(QStringLiteral("realName")).toString();
    s.password = c.value(QStringLiteral("password")).toString();
    s.saslUser = c.value(QStringLiteral("saslUser")).toString().trimmed();
    s.saslPassword = c.value(QStringLiteral("saslPassword")).toString();
    const QVariant channels = c.value(QStringLiteral("channels"));
    const QStringList list = channels.typeId() == QMetaType::QStringList
                                 ? channels.toStringList()
                                 : channels.toString().split(QRegularExpression(QStringLiteral("[,\\s]+")),
                                                             Qt::SkipEmptyParts);
    for (QString ch : list) {
        if (!ch.startsWith(u'#') && !ch.startsWith(u'&'))
            ch.prepend(u'#');
        s.autojoin << ch;
    }
    if (s.port == 0)
        s.port = s.tls ? 6697 : 6667;
    return s;
}

} // namespace

ClientController::ClientController(QObject *parent)
    : QObject(parent)
    , m_buffers(new BufferListModel(this))
{
    loadSettings();
    connect(qApp, &QCoreApplication::aboutToQuit, this, &ClientController::shutdown);
}

ClientController::~ClientController()
{
    shutdown();
}

QString ClientController::version() const
{
    return QCoreApplication::applicationVersion();
}

void ClientController::setCurrentBuffer(Buffer *buffer)
{
    if (m_current == buffer)
        return;
    if (m_current)
        m_current->setCurrent(false);
    m_current = buffer;
    if (m_current)
        m_current->setCurrent(true);
    emit currentBufferChanged();
}

void ClientController::addServer(const QVariantMap &config)
{
    IrcSession *s = createSession(config);
    if (!s)
        return;
    setCurrentBuffer(s->serverBuffer());
    saveSettings();
}

QVariantMap ClientController::defaults() const
{
    QString user = qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER"));
    user.remove(QRegularExpression(QStringLiteral("[^A-Za-z0-9_\\-\\[\\]\\\\`^{}|]")));
    if (user.isEmpty() || user.at(0).isDigit())
        user = QStringLiteral("adirc_user");
    return {
        {QStringLiteral("nick"), user.left(16)},
        {QStringLiteral("realName"), QStringLiteral("adIRC user")},
    };
}

IrcSession *ClientController::createSession(const QVariantMap &config)
{
    const IrcConnection::Settings settings = settingsFromMap(config);
    if (settings.host.isEmpty() || settings.nick.isEmpty())
        return nullptr;

    auto *s = new IrcSession(settings, this);
    m_sessions.append(s);
    m_buffers->addSession(s);

    connect(s, &IrcSession::bufferActivated, this, &ClientController::setCurrentBuffer);
    connect(s, &IrcSession::closeRequested, this, &ClientController::closeBuffer);
    connect(s, &IrcSession::bufferAboutToBeRemoved, this, [this, s](Buffer *b) {
        if (m_current == b)
            setCurrentBuffer(s->serverBuffer());
    });

    if (!m_current)
        setCurrentBuffer(s->serverBuffer());

    s->connection()->open();
    emit sessionsChanged();
    return s;
}

void ClientController::removeSession(IrcSession *session)
{
    const bool wasCurrent = m_current && m_current->session() == session;
    session->connection()->close();
    m_buffers->removeSession(session);
    m_sessions.removeAll(session);
    if (wasCurrent)
        setCurrentBuffer(m_buffers->bufferAt(0));
    session->deleteLater();
    emit sessionsChanged();
    saveSettings();
}

void ClientController::sendInput(const QString &text)
{
    if (m_current)
        m_current->session()->sendInput(m_current, text);
}

void ClientController::closeBuffer(Buffer *buffer)
{
    if (!buffer)
        return;
    IrcSession *s = buffer->session();
    if (buffer->type() == Buffer::Server)
        removeSession(s);
    else
        s->closeBuffer(buffer);
}

void ClientController::openQuery(const QString &nick)
{
    if (!m_current || nick.isEmpty())
        return;
    setCurrentBuffer(m_current->session()->ensureBuffer(nick, Buffer::Query));
}

void ClientController::selectRelative(int delta)
{
    const int count = m_buffers->rowCount();
    if (count == 0)
        return;
    int row = m_buffers->indexOf(m_current);
    row = row < 0 ? 0 : ((row + delta) % count + count) % count;
    setCurrentBuffer(m_buffers->bufferAt(row));
}

void ClientController::selectNextUnread()
{
    const int count = m_buffers->rowCount();
    const int start = m_buffers->indexOf(m_current);
    Buffer *firstUnread = nullptr;
    for (int i = 1; i <= count; ++i) {
        Buffer *b = m_buffers->bufferAt((start + i + count) % count);
        if (b->mention()) {
            setCurrentBuffer(b);
            return;
        }
        if (!firstUnread && b->unreadCount() > 0)
            firstUnread = b;
    }
    if (firstUnread)
        setCurrentBuffer(firstUnread);
}

QVariantList ClientController::searchBuffers(const QString &query) const
{
    QVariantList out;
    const QString q = query.trimmed();
    for (int i = 0; i < m_buffers->rowCount(); ++i) {
        Buffer *b = m_buffers->bufferAt(i);
        if (!q.isEmpty() && !b->name().contains(q, Qt::CaseInsensitive))
            continue;
        out << QVariantMap{
            {QStringLiteral("buffer"), QVariant::fromValue<QObject *>(b)},
            {QStringLiteral("name"), b->name()},
            {QStringLiteral("network"), b->session()->name()},
            {QStringLiteral("type"), int(b->type())},
            {QStringLiteral("unread"), b->unreadCount()},
        };
    }
    return out;
}

// ---------------------------------------------------------------------------
// Persistence
// ---------------------------------------------------------------------------

void ClientController::loadSettings()
{
    QSettings settings;
    const int count = settings.beginReadArray(QStringLiteral("servers"));
    QList<QVariantMap> configs;
    for (int i = 0; i < count; ++i) {
        settings.setArrayIndex(i);
        QVariantMap c;
        for (const QString &key : settings.childKeys())
            c.insert(key, settings.value(key));
        configs << c;
    }
    settings.endArray();

    for (const QVariantMap &c : configs)
        createSession(c);
}

void ClientController::saveSettings() const
{
    // TODO: store passwords in the system keychain (QtKeychain)
    QSettings settings;
    settings.beginWriteArray(QStringLiteral("servers"), int(m_sessions.size()));
    for (int i = 0; i < m_sessions.size(); ++i) {
        const IrcSession *s = m_sessions.at(i);
        const IrcConnection::Settings &c = s->connection()->settings();
        settings.setArrayIndex(i);
        settings.setValue(QStringLiteral("host"), c.host);
        settings.setValue(QStringLiteral("port"), c.port);
        settings.setValue(QStringLiteral("tls"), c.tls);
        settings.setValue(QStringLiteral("nick"), c.nick);
        settings.setValue(QStringLiteral("user"), c.user);
        settings.setValue(QStringLiteral("realName"), c.realName);
        settings.setValue(QStringLiteral("password"), c.password);
        settings.setValue(QStringLiteral("saslUser"), c.saslUser);
        settings.setValue(QStringLiteral("saslPassword"), c.saslPassword);
        settings.setValue(QStringLiteral("channels"), s->channelsToRestore().join(u','));
    }
    settings.endArray();
}

void ClientController::shutdown()
{
    if (m_shutdown)
        return;
    m_shutdown = true;
    saveSettings();
    for (IrcSession *s : std::as_const(m_sessions))
        s->connection()->close(QStringLiteral("adIRC"));
}
