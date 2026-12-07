// SPDX-License-Identifier: GPL-3.0-or-later
#include "scriptmanager.h"

#include "buffer.h"
#include "ircsession.h"
#include "userlistmodel.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QSignalBlocker>
#include <QUrl>

#include <algorithm>

namespace {

// adIRC's API, in the resources: QJSEngine names it qrc:/scripting/scriptapi.js
// in its errors, never the name of a script (a file name has no '/')
const QString kApiName = QStringLiteral(":/scripting/scriptapi.js");

QString toJson(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

QString toJson(const QJsonArray &array)
{
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

// One JSON value (a document holds an object or an array): in an array,
// then out of it
QString valueJson(const QJsonValue &value)
{
    const QByteArray text = QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(text.mid(1, text.size() - 2));
}

bool parseValue(const QString &text, QJsonValue *value)
{
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson((u'[' + text + u']').toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !document.isArray() || document.array().size() != 1)
        return false;
    if (value)
        *value = document.array().at(0);
    return true;
}

// Whether a file named in an error or a stack is the script: QJSEngine
// makes its name a URL ("file:name.js")
bool sameFile(const QString &source, const QString &script)
{
    return source == script || source == QUrl::fromLocalFile(script).toString();
}

// The line of the script in a stack: "function@file:line" per call, the
// innermost first
int lineIn(const QString &stack, const QString &script)
{
    static const QRegularExpression frame(QStringLiteral("@(.*):(\\d+)$"));
    const QStringList calls = stack.split(u'\n', Qt::SkipEmptyParts);
    for (const QString &call : calls) {
        const QRegularExpressionMatch m = frame.match(call.trimmed());
        if (m.hasMatch() && sameFile(m.captured(1), script))
            return m.captured(2).toInt();
    }
    return 0;
}

// The same, in the stack trace that QJSEngine::evaluate gives:
// "function:line:column:file" per call
int lineInTrace(const QStringList &trace, const QString &script)
{
    for (const QString &call : trace) {
        if (sameFile(call.section(u':', 3), script))
            return call.section(u':', 1, 1).toInt();
    }
    return 0;
}

// What a script threw, as adIRC shows it, and its line in the script (0:
// not known). To be read while the script is still watched: what it threw
// may run code of its own (toString, getters), which may never end.
QString thrownText(const QJSValue &thrown, const QString &script, int *line)
{
    *line = 0;
    if (!thrown.isError())
        return QStringLiteral("Uncaught ") + thrown.toString();
    *line = lineIn(thrown.property(QStringLiteral("stack")).toString(), script);
    if (*line == 0 && sameFile(thrown.property(QStringLiteral("fileName")).toString(), script))
        *line = thrown.property(QStringLiteral("lineNumber")).toInt();
    return thrown.toString();
}

// The commands a script cannot have: adIRC's own, and those it sends to
// the server as they are that its suggestions list
const QStringList &reservedCommands()
{
    static const QStringList names =
        IrcSession::commandNames() + QStringList{QStringLiteral("motd"), QStringLiteral("who"), QStringLiteral("scripts")};
    return names;
}

const QStringList &eventTypes()
{
    static const QStringList types = {
        QStringLiteral("message"), QStringLiteral("notice"),  QStringLiteral("ctcp"),    QStringLiteral("join"),
        QStringLiteral("part"),    QStringLiteral("quit"),    QStringLiteral("kick"),    QStringLiteral("nick"),
        QStringLiteral("topic"),   QStringLiteral("mode"),    QStringLiteral("invite"),  QStringLiteral("connect"),
        QStringLiteral("disconnect"), QStringLiteral("raw"),
    };
    return types;
}

QStringList textLines(const QString &text)
{
    static const QRegularExpression newline(QStringLiteral("\r\n|\r|\n"));
    return text.split(newline);
}

} // namespace

// ---------------------------------------------------------------------------
// ScriptWatchdog
// ---------------------------------------------------------------------------

ScriptWatchdog::ScriptWatchdog()
{
    setObjectName(QStringLiteral("ScriptWatchdog"));
    start();
}

ScriptWatchdog::~ScriptWatchdog()
{
    {
        QMutexLocker lock(&m_mutex);
        m_quit = true;
        m_wake.wakeAll();
    }
    wait();
}

void ScriptWatchdog::push(QJSEngine *engine, int ms)
{
    QMutexLocker lock(&m_mutex);
    const QDeadlineTimer deadline(ms);
    // The thread waits for the first deadline: told only of an earlier one
    const bool sooner = std::none_of(m_calls.cbegin(), m_calls.cend(), [&deadline](const Call &call) {
        return !call.interrupted && call.deadline <= deadline;
    });
    m_calls.append({engine, deadline});
    if (sooner)
        m_wake.wakeAll();
}

void ScriptWatchdog::pop()
{
    QMutexLocker lock(&m_mutex);
    if (!m_calls.isEmpty())
        m_calls.removeLast();
}

void ScriptWatchdog::run()
{
    QMutexLocker lock(&m_mutex);
    while (!m_quit) {
        QDeadlineTimer next(QDeadlineTimer::Forever);
        for (Call &call : m_calls) {
            if (call.interrupted)
                continue;
            if (call.deadline.hasExpired()) {
                call.engine->setInterrupted(true);
                call.interrupted = true;
            } else if (call.deadline < next) {
                next = call.deadline;
            }
        }
        m_wake.wait(&m_mutex, next);
    }
}

// ---------------------------------------------------------------------------
// ScriptManager
// ---------------------------------------------------------------------------

ScriptManager::ScriptManager(const QString &folder, const QString &settingsFile, QObject *parent)
    : QObject(parent)
    , m_folder(folder)
    , m_settingsFile(settingsFile)
    , m_watchdog(std::make_unique<ScriptWatchdog>())
{
    QFile api(kApiName);
    if (api.open(QIODevice::ReadOnly))
        m_api = QString::fromUtf8(api.readAll());
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(2000);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] {
        for (const auto &s : m_scripts)
            saveStorage(s.get());
    });
}

ScriptManager::~ScriptManager()
{
    const QSignalBlocker blocker(this);
    stop();
    for (const QPointer<IrcSession> &session : std::as_const(m_sessions)) {
        if (!session)
            continue;
        session->setScriptCommands({}, {});
        session->setScriptEvents({});
        disconnect(session, nullptr, this, nullptr);
    }
}

QString ScriptManager::folder() const
{
    return QDir::toNativeSeparators(m_folder);
}

QVariantList ScriptManager::scripts() const
{
    QVariantList out;
    for (const auto &s : m_scripts) {
        QStringList commands;
        for (const Command &c : s->commands)
            commands << u'/' + c.name;
        QStringList events(s->events.cbegin(), s->events.cend());
        events.sort();
        out << QVariantMap{{QStringLiteral("name"), s->name},       {QStringLiteral("enabled"), s->enabled},
                           {QStringLiteral("running"), s->running}, {QStringLiteral("error"), s->error},
                           {QStringLiteral("commands"), commands},  {QStringLiteral("events"), events}};
    }
    return out;
}

QVariantList ScriptManager::commands() const
{
    QMap<QString, QVariantMap> sorted;
    for (const auto &s : m_scripts) {
        for (const Command &c : s->commands)
            sorted.insert(c.name, {{QStringLiteral("name"), c.name},
                                   {QStringLiteral("usage"), c.usage},
                                   {QStringLiteral("text"), c.text},
                                   {QStringLiteral("script"), s->name}});
    }
    QVariantList out;
    for (const QVariantMap &c : std::as_const(sorted))
        out << c;
    return out;
}

QStringList ScriptManager::commandNames() const
{
    QStringList names;
    for (const auto &s : m_scripts)
        names << s->commands.keys();
    names.sort();
    return names;
}

void ScriptManager::addSession(IrcSession *session)
{
    m_sessions.append(session);
    connect(session, &IrcSession::scriptEvent, this, [this, session](const QString &type, const QVariantMap &event) {
        dispatch(session, type, event);
    });
    session->setScriptCommands(
        [this, session](Buffer *buffer, const QString &command, const QString &args) {
            return runCommand(session, buffer, command, args);
        },
        [this] { return commandNames(); });
    updateEvents();
}

void ScriptManager::removeSession(IrcSession *session)
{
    m_sessions.removeAll(session);
    disconnect(session, nullptr, this, nullptr);
    session->setScriptCommands({}, {});
    session->setScriptEvents({});
}

ScriptManager::Script *ScriptManager::find(const QString &name) const
{
    for (const auto &s : m_scripts) {
        if (s->name.compare(name, Qt::CaseInsensitive) == 0)
            return s.get();
    }
    return nullptr;
}

QStringList ScriptManager::disabledScripts() const
{
    return QSettings(m_settingsFile, QSettings::IniFormat).value(QStringLiteral("scripts/disabled")).toStringList();
}

void ScriptManager::start()
{
    const QStringList disabled = disabledScripts();
    const QFileInfoList files = QDir(m_folder).entryInfoList({QStringLiteral("*.js")}, QDir::Files | QDir::Readable,
                                                             QDir::Name | QDir::IgnoreCase);
    for (const QFileInfo &file : files) {
        auto s = std::make_unique<Script>();
        s->name = file.fileName();
        s->path = file.absoluteFilePath();
        s->enabled = !disabled.contains(s->name, Qt::CaseInsensitive);
        m_scripts.push_back(std::move(s));
    }
    for (size_t i = 0; i < m_scripts.size(); ++i) {
        if (m_scripts[i]->enabled)
            startScript(m_scripts[i].get());
    }
    emit scriptsChanged();
}

void ScriptManager::stop()
{
    for (size_t i = 0; i < m_scripts.size(); ++i)
        stopScript(m_scripts[i].get());
    m_saveTimer.stop();
}

void ScriptManager::reload()
{
    // Not while a script runs: once it is over
    if (m_depth > 0) {
        QTimer::singleShot(0, this, &ScriptManager::reload);
        return;
    }
    stop();
    m_scripts.clear();
    start();
    emit commandsChanged();
}

void ScriptManager::setEnabled(const QString &name, bool enabled)
{
    Script *s = find(name);
    if (!s)
        return;
    QStringList disabled = disabledScripts();
    disabled.removeIf([s](const QString &d) { return d.compare(s->name, Qt::CaseInsensitive) == 0; });
    if (!enabled)
        disabled << s->name;
    QSettings settings(m_settingsFile, QSettings::IniFormat);
    if (disabled.isEmpty())
        settings.remove(QStringLiteral("scripts/disabled"));
    else
        settings.setValue(QStringLiteral("scripts/disabled"), disabled);
    s->enabled = enabled;
    if (enabled) {
        startScript(s);
    } else {
        stopScript(s);
        s->error.clear();
    }
    emit scriptsChanged();
}

void ScriptManager::openFolder() const
{
    QDir().mkpath(m_folder);
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_folder));
}

QString ScriptManager::stoppedText() const
{
    return tr("Stopped: it ran for more than %1 s at once.").arg((m_timeLimit + 999) / 1000);
}

void ScriptManager::startScript(Script *s)
{
    if (s->engine)
        return;
    s->error.clear();
    s->shownError.clear();
    QFile file(s->path);
    if (!file.open(QIODevice::ReadOnly)) {
        reportText(s, tr("It cannot be read: %1").arg(file.errorString()));
        return;
    }
    if (file.size() > MaxScriptBytes) {
        reportText(s, tr("It is too large to be a script (more than 1 MiB)."));
        return;
    }
    QString source = QString::fromUtf8(file.readAll());
    if (source.startsWith(QChar(0xfeff)))
        source.remove(0, 1);

    s->engine = new QJSEngine(this);
    s->bridge = new ScriptBridge(this, s->name);
    s->bridge->setParent(s->engine);
    QJSEngine::setObjectOwnership(s->bridge, QJSEngine::CppOwnership);
    s->running = true;
    loadStorage(s);

    // adIRC's API, then the script
    const QJSValue api = s->engine->evaluate(m_api, kApiName);
    if (!api.isCallable()) {
        stopScript(s, tr("adIRC's API could not be loaded: %1").arg(api.toString()));
        return;
    }
    const QJSValue internals = call(s, api, {s->engine->newQObject(s->bridge), s->engine->globalObject()});
    if (!s->running)
        return;
    if (!internals.property(QStringLiteral("dispatch")).isCallable()) {
        stopScript(s, s->error.isEmpty() ? tr("adIRC's API could not be loaded.") : s->error);
        return;
    }
    s->dispatch = internals.property(QStringLiteral("dispatch"));
    s->command = internals.property(QStringLiteral("command"));
    s->timer = internals.property(QStringLiteral("timer"));

    ++m_depth;
    m_watchdog->push(s->engine, m_timeLimit);
    QStringList trace;
    const QJSValue result = s->engine->evaluate(source, s->name, 1, &trace);
    // An exception: with where it was thrown, or a syntax error (found
    // before it runs). Not an Error that its last line gives.
    const bool failed = !trace.isEmpty() || (result.isError() && result.errorType() == QJSValue::SyntaxError);
    int line = 0;
    const QString error = failed ? thrownText(result, s->name, &line) : QString();
    if (failed && line == 0)
        line = lineInTrace(trace, s->name);
    m_watchdog->pop();
    --m_depth;
    if (!s->running)
        return;
    if (s->engine->isInterrupted()) {
        stopScript(s, stoppedText());
        return;
    }
    if (failed) {
        reportText(s, error, line);
        stopScript(s, s->error);
        return;
    }
    emit scriptsChanged();
}

void ScriptManager::stopScript(Script *s, const QString &why, int line)
{
    // Its "unload" handlers, unless it stops for an error of its own
    if (why.isEmpty() && s->running)
        call(s, s->dispatch, {QJSValue(QStringLiteral("unload")), QJSValue(QStringLiteral("{}"))});
    if (!why.isEmpty() && why != s->error)
        reportText(s, why, line);
    else if (!why.isEmpty())
        s->error = why;
    if (!s->engine) {
        emit scriptsChanged();
        return;
    }
    saveStorage(s);
    for (QTimer *timer : std::as_const(s->timers)) {
        timer->stop();
        timer->deleteLater();
    }
    s->timers.clear();
    const bool hadCommands = !s->commands.isEmpty();
    s->commands.clear();
    s->events.clear();
    s->dispatch = QJSValue();
    s->command = QJSValue();
    s->timer = QJSValue();
    s->running = false;
    s->storage.clear();
    s->storageBytes = 0;
    QJSEngine *engine = std::exchange(s->engine, nullptr);
    s->bridge = nullptr;
    // What of it may still be running (a call inside a call) stops; the
    // engine goes once they are over
    engine->setInterrupted(true);
    engine->deleteLater();
    updateEvents();
    if (hadCommands)
        emit commandsChanged();
    emit scriptsChanged();
}

QJSValue ScriptManager::call(Script *s, const QJSValue &function, const QJSValueList &arguments)
{
    if (!s->running || !function.isCallable())
        return {};
    if (m_depth >= MaxDepth) {
        reportText(s, tr("Too many commands of scripts run one inside another (%1 at most).").arg(MaxDepth));
        return {};
    }
    ++m_depth;
    m_watchdog->push(s->engine, m_timeLimit);
    const QJSValue result = function.call(arguments);
    int line = 0;
    const QString error = result.isError() ? thrownText(result, s->name, &line) : QString();
    m_watchdog->pop();
    --m_depth;
    if (!s->running)
        return {};
    // Past its time: or past that of a call of it that this one is in
    if (s->engine->isInterrupted()) {
        stopScript(s, stoppedText());
        return {};
    }
    if (result.isError()) {
        reportText(s, error, line);
        return {};
    }
    return result;
}

void ScriptManager::reportException(Script *s, const QString &message, const QString &stack)
{
    reportText(s, message, lineIn(stack, s->name));
}

void ScriptManager::reportText(Script *s, const QString &message, int line)
{
    const QString error = line > 0 ? tr("Line %1: %2").arg(QString::number(line), message) : message;
    if (error != s->error) {
        s->error = error;
        emit scriptsChanged();
    }
    // Once a minute at most, for an error that comes with each message
    const QDateTime now = QDateTime::currentDateTimeUtc();
    if (s->error == s->shownError && s->shownAt.isValid() && s->shownAt.secsTo(now) < ErrorRepeatSeconds)
        return;
    s->shownError = s->error;
    s->shownAt = now;
    show(currentBuffer(), line > 0 ? tr("%1, line %2: %3").arg(s->name, QString::number(line), message)
                                   : tr("%1: %2").arg(s->name, message),
         true);
}

void ScriptManager::dispatch(IrcSession *session, const QString &type, const QVariantMap &event)
{
    QJsonObject data = QJsonObject::fromVariantMap(event);
    data.insert(QStringLiteral("network"), session->logKey());
    const QJSValue typeValue(type);
    const QJSValue json(toJson(data));
    for (size_t i = 0; i < m_scripts.size(); ++i) {
        Script *s = m_scripts[i].get();
        if (s->running && s->events.contains(type))
            call(s, s->dispatch, {typeValue, json});
    }
}

bool ScriptManager::runCommand(IrcSession *session, Buffer *buffer, const QString &command, const QString &args)
{
    if (command == QLatin1String("scripts")) {
        scriptsCommand(buffer, args);
        return true;
    }
    for (size_t i = 0; i < m_scripts.size(); ++i) {
        Script *s = m_scripts[i].get();
        if (!s->running || !s->commands.contains(command))
            continue;
        const QJsonObject data{
            {QStringLiteral("network"), session->logKey()},
            {QStringLiteral("window"), buffer->type() == Buffer::Server ? QString() : buffer->name()},
            {QStringLiteral("channel"), buffer->type() == Buffer::Channel ? buffer->name() : QString()},
            {QStringLiteral("args"), args},
        };
        call(s, s->command, {QJSValue(command), QJSValue(toJson(data))});
        return true;
    }
    return false;
}

// /scripts [reload]
void ScriptManager::scriptsCommand(Buffer *buffer, const QString &args)
{
    IrcSession *session = buffer->session();
    const QString what = args.trimmed().toLower();
    if (what == QLatin1String("reload")) {
        if (m_depth > 0) {
            session->showLine(buffer, tr("A script cannot load the scripts again."), true);
            return;
        }
        reload();
        int running = 0;
        for (const auto &s : m_scripts)
            running += s->running ? 1 : 0;
        session->showLine(buffer, tr("Scripts loaded again: %1 running.").arg(running));
        return;
    }
    if (!what.isEmpty()) {
        session->showLine(buffer, tr("Usage: %1").arg(tr("/scripts [reload]")), true);
        return;
    }
    if (m_scripts.empty()) {
        session->showLine(buffer, tr("No scripts: put .js files in %1, then /scripts reload.").arg(folder()));
        return;
    }
    session->showLine(buffer, tr("Scripts in %1:").arg(folder()));
    for (const auto &s : m_scripts) {
        QStringList about;
        about << (!s->enabled ? tr("off") : s->running ? tr("running") : tr("stopped"));
        if (!s->commands.isEmpty()) {
            QStringList names;
            for (const Command &c : std::as_const(s->commands))
                names << u'/' + c.name;
            about << tr("commands: %1").arg(names.join(u' '));
        }
        if (!s->events.isEmpty()) {
            QStringList events(s->events.cbegin(), s->events.cend());
            events.sort();
            about << tr("events: %1").arg(events.join(QStringLiteral(", ")));
        }
        if (!s->error.isEmpty())
            about << s->error;
        session->showLine(buffer, QStringLiteral("  %1 — %2").arg(s->name, about.join(QStringLiteral(" · "))));
    }
    session->showLine(buffer, tr("/scripts reload loads them again after a change; Preferences ▸ Scripts turns "
                                 "them on or off."));
}

void ScriptManager::updateEvents()
{
    QSet<QString> heard;
    for (const auto &s : m_scripts) {
        if (s->running)
            heard.unite(s->events);
    }
    for (const QPointer<IrcSession> &session : std::as_const(m_sessions)) {
        if (session)
            session->setScriptEvents(heard);
    }
}

QString ScriptManager::storagePath(const Script *s) const
{
    return QDir(m_folder).filePath(QStringLiteral("data/") + QFileInfo(s->name).completeBaseName()
                                   + QStringLiteral(".json"));
}

void ScriptManager::loadStorage(Script *s)
{
    s->storage.clear();
    s->storageBytes = 0;
    s->storageDirty = false;
    QFile file(storagePath(s));
    if (!file.open(QIODevice::ReadOnly))
        return;
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &error);
    if (!document.isObject()) {
        reportText(s, tr("What it keeps cannot be read (%1): %2")
                          .arg(QDir::toNativeSeparators(file.fileName()), error.errorString()));
        return;
    }
    const QJsonObject values = document.object();
    for (auto it = values.begin(); it != values.end(); ++it) {
        const QString json = valueJson(it.value());
        s->storage.insert(it.key(), json);
        s->storageBytes += int(it.key().size() + json.size());
    }
}

void ScriptManager::saveStorage(Script *s)
{
    if (!s->storageDirty)
        return;
    s->storageDirty = false;
    const QString path = storagePath(s);
    if (s->storage.isEmpty()) {
        QFile::remove(path);
        return;
    }
    QJsonObject values;
    for (auto it = s->storage.cbegin(); it != s->storage.cend(); ++it) {
        QJsonValue value;
        if (parseValue(it.value(), &value))
            values.insert(it.key(), value);
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(values).toJson()) < 0 || !file.commit())
        reportText(s, tr("What it keeps cannot be saved (%1): %2")
                          .arg(QDir::toNativeSeparators(path), file.errorString()));
}

void ScriptManager::scheduleSave()
{
    m_saveTimer.start();
}

IrcSession *ScriptManager::session(const QString &id) const
{
    for (const QPointer<IrcSession> &session : m_sessions) {
        if (session && session->logKey() == id)
            return session;
    }
    return nullptr;
}

Buffer *ScriptManager::currentBuffer() const
{
    if (Buffer *b = m_current ? m_current() : nullptr)
        return b;
    // None yet (at startup): the console of the first network
    for (const QPointer<IrcSession> &session : m_sessions) {
        if (session)
            return session->serverBuffer();
    }
    return nullptr;
}

Buffer *ScriptManager::window(const QString &id, const QString &name) const
{
    IrcSession *s = session(id);
    if (!s)
        return nullptr;
    return name.isEmpty() ? s->serverBuffer() : s->findBuffer(name);
}

void ScriptManager::show(Buffer *buffer, const QString &text, bool isError)
{
    if (buffer)
        buffer->session()->showLine(buffer, text, isError);
}

// ---------------------------------------------------------------------------
// ScriptBridge
// ---------------------------------------------------------------------------

ScriptBridge::ScriptBridge(ScriptManager *manager, const QString &script)
    : m_manager(manager)
    , m_script(script)
{
}

ScriptManager::Script *ScriptBridge::script() const
{
    if (!m_manager)
        return nullptr;
    for (const auto &s : m_manager->m_scripts) {
        if (s->bridge == this)
            return s->running ? s.get() : nullptr;
    }
    return nullptr;
}

QString ScriptBridge::version() const
{
    return QCoreApplication::applicationVersion();
}

QString ScriptBridge::networks() const
{
    QJsonArray ids;
    if (script()) {
        for (const QPointer<IrcSession> &session : std::as_const(m_manager->m_sessions)) {
            if (session)
                ids << session->logKey();
        }
    }
    return toJson(ids);
}

QString ScriptBridge::networkInfo(const QString &id) const
{
    const IrcSession *session = script() ? m_manager->session(id) : nullptr;
    if (!session)
        return {};
    QJsonArray channels;
    for (const Buffer *b : session->buffers()) {
        if (b->type() == Buffer::Channel && b->isActive())
            channels << b->name();
    }
    const IrcConnection::Settings &settings = session->connection()->settings();
    return toJson(QJsonObject{
        {QStringLiteral("id"), id},
        {QStringLiteral("name"), session->name()},
        {QStringLiteral("host"), settings.host},
        {QStringLiteral("port"), int(settings.port)},
        {QStringLiteral("tls"), settings.tls},
        {QStringLiteral("nick"), session->nick()},
        {QStringLiteral("connected"), session->isConnected()},
        {QStringLiteral("channels"), channels},
    });
}

QString ScriptBridge::users(const QString &id, const QString &channel) const
{
    const IrcSession *session = script() ? m_manager->session(id) : nullptr;
    const Buffer *b = session ? session->findBuffer(channel) : nullptr;
    if (!b || b->type() != Buffer::Channel)
        return {};
    const UserListModel *users = b->users();
    QJsonArray out;
    for (int row = 0; row < users->rowCount(); ++row) {
        const QModelIndex i = users->index(row);
        out << QJsonObject{
            {QStringLiteral("nick"), users->data(i, UserListModel::NickRole).toString()},
            {QStringLiteral("prefix"), users->data(i, UserListModel::PrefixRole).toString()},
            {QStringLiteral("modes"), users->data(i, UserListModel::ModesRole).toString()},
            {QStringLiteral("user"), users->data(i, UserListModel::IdentRole).toString()},
            {QStringLiteral("host"), users->data(i, UserListModel::HostRole).toString()},
            {QStringLiteral("account"), users->data(i, UserListModel::AccountRole).toString()},
            {QStringLiteral("realName"), users->data(i, UserListModel::RealNameRole).toString()},
            {QStringLiteral("away"), users->data(i, UserListModel::AwayRole).toBool()},
        };
    }
    return toJson(out);
}

QString ScriptBridge::current() const
{
    const Buffer *b = script() ? m_manager->currentBuffer() : nullptr;
    if (!b)
        return {};
    const bool console = b->type() == Buffer::Server;
    return toJson(QJsonObject{
        {QStringLiteral("network"), b->session()->logKey()},
        {QStringLiteral("window"), console ? QString() : b->name()},
        {QStringLiteral("type"), console                        ? QStringLiteral("console")
                                 : b->type() == Buffer::Channel ? QStringLiteral("channel")
                                                                : QStringLiteral("query")},
    });
}

bool ScriptBridge::isChannel(const QString &id, const QString &name) const
{
    const IrcSession *session = script() ? m_manager->session(id) : nullptr;
    return session && session->isChannel(name);
}

bool ScriptBridge::say(const QString &id, const QString &target, const QString &text, const QString &kind)
{
    IrcSession *session = script() ? m_manager->session(id) : nullptr;
    if (!session)
        return false;
    if (kind == QLatin1String("notice"))
        return session->sendNotice(target, text);
    return session->say(target, text, kind == QLatin1String("action"));
}

bool ScriptBridge::send(const QString &id, const QString &line)
{
    IrcSession *session = script() ? m_manager->session(id) : nullptr;
    if (!session || !session->isConnected() || line.trimmed().isEmpty() || line.contains(u'\r')
        || line.contains(u'\n') || line.contains(QChar(0)))
        return false;
    session->connection()->sendRaw(line);
    return true;
}

bool ScriptBridge::execute(const QString &id, const QString &window, const QString &line)
{
    Buffer *b = !script()       ? nullptr
                : id.isEmpty() ? m_manager->currentBuffer()
                               : m_manager->window(id, window);
    if (!b || line.trimmed().isEmpty())
        return false;
    b->session()->sendInput(b, line);
    return true;
}

bool ScriptBridge::print(const QString &id, const QString &window, const QString &text, bool isError)
{
    if (!script())
        return false;
    Buffer *b = id.isEmpty() ? m_manager->currentBuffer() : m_manager->window(id, window);
    if (!b && !id.isEmpty())
        b = m_manager->window(id, {}); // no such window: the server's console
    if (!b)
        return false;
    for (const QString &line : textLines(text))
        m_manager->show(b, line, isError);
    return true;
}

void ScriptBridge::log(const QString &level, const QString &text)
{
    const ScriptManager::Script *s = script();
    if (!s)
        return;
    const bool isError = level == QLatin1String("warn") || level == QLatin1String("error");
    Buffer *b = m_manager->currentBuffer();
    for (const QString &line : textLines(text))
        m_manager->show(b, ScriptManager::tr("%1: %2").arg(s->name, line), isError);
}

void ScriptBridge::error(const QString &message, const QString &stack)
{
    if (ScriptManager::Script *s = script())
        m_manager->reportException(s, message, stack);
}

void ScriptBridge::listen(const QString &type)
{
    ScriptManager::Script *s = script();
    if (!s || !eventTypes().contains(type) || s->events.contains(type))
        return;
    s->events.insert(type);
    m_manager->updateEvents();
    emit m_manager->scriptsChanged();
}

void ScriptBridge::unlisten(const QString &type)
{
    ScriptManager::Script *s = script();
    if (!s || !s->events.remove(type))
        return;
    m_manager->updateEvents();
    emit m_manager->scriptsChanged();
}

QString ScriptBridge::addCommand(const QString &name, const QString &usage, const QString &text)
{
    ScriptManager::Script *s = script();
    if (!s)
        return ScriptManager::tr("The script is stopped.");
    const QString key = name.toLower();
    if (reservedCommands().contains(key))
        return ScriptManager::tr("/%1 is a command of adIRC.").arg(key);
    for (const auto &other : m_manager->m_scripts) {
        if (other.get() != s && other->running && other->commands.contains(key))
            return ScriptManager::tr("/%1 is already a command of %2.").arg(key, other->name);
    }
    s->commands.insert(key, {key, usage, text});
    emit m_manager->commandsChanged();
    emit m_manager->scriptsChanged();
    return {};
}

int ScriptBridge::addTimer(int ms, bool repeat)
{
    ScriptManager::Script *s = script();
    if (!s || s->timers.size() >= ScriptManager::MaxTimers)
        return 0;
    const int id = s->nextTimer++;
    auto *timer = new QTimer(this);
    timer->setSingleShot(!repeat);
    timer->setInterval(repeat ? qMax(ms, ScriptManager::MinIntervalMs) : qMax(ms, 0));
    connect(timer, &QTimer::timeout, this, [this, id, repeat] {
        ScriptManager::Script *s = script();
        if (!s)
            return;
        if (!repeat) {
            if (QTimer *done = s->timers.take(id))
                done->deleteLater();
        }
        m_manager->call(s, s->timer, {QJSValue(id)});
    });
    s->timers.insert(id, timer);
    timer->start();
    return id;
}

void ScriptBridge::removeTimer(int id)
{
    ScriptManager::Script *s = script();
    if (!s)
        return;
    if (QTimer *timer = s->timers.take(id)) {
        timer->stop();
        timer->deleteLater();
    }
}

QString ScriptBridge::storageGet(const QString &key) const
{
    const ScriptManager::Script *s = script();
    return s ? s->storage.value(key) : QString();
}

bool ScriptBridge::storageSet(const QString &key, const QString &json)
{
    ScriptManager::Script *s = script();
    if (!s || !parseValue(json, nullptr))
        return false;
    const auto it = s->storage.constFind(key);
    const int before = it == s->storage.cend() ? 0 : int(key.size() + it->size());
    const int after = s->storageBytes - before + int(key.size() + json.size());
    if (after > ScriptManager::MaxStorageBytes)
        return false;
    s->storage.insert(key, json);
    s->storageBytes = after;
    s->storageDirty = true;
    m_manager->scheduleSave();
    return true;
}

void ScriptBridge::storageRemove(const QString &key)
{
    ScriptManager::Script *s = script();
    if (!s)
        return;
    const auto it = s->storage.find(key);
    if (it == s->storage.end())
        return;
    s->storageBytes -= int(key.size() + it->size());
    s->storage.erase(it);
    s->storageDirty = true;
    m_manager->scheduleSave();
}

QString ScriptBridge::storageKeys() const
{
    QJsonArray keys;
    if (const ScriptManager::Script *s = script()) {
        for (const QString &key : s->storage.keys())
            keys << key;
    }
    return toJson(keys);
}
