// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDateTime>
#include <QDeadlineTimer>
#include <QHash>
#include <QJSValue>
#include <QList>
#include <QMap>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QThread>
#include <QTimer>
#include <QVariantList>
#include <QWaitCondition>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <memory>

class Buffer;
class IrcSession;
class QJSEngine;
class ScriptBridge;

// Stops the scripts that run too long: a call into a script (an event, a
// command, a timer) is given a time; past it, its engine is interrupted
// (QJSEngine::setInterrupted, made to be called from another thread). Calls
// can be nested: a script that runs a command of another.
class ScriptWatchdog : public QThread
{
public:
    ScriptWatchdog();
    ~ScriptWatchdog() override;

    // Before a call into the engine, which may run for `ms`; past it, the
    // engine is interrupted (QJSEngine::isInterrupted)
    void push(QJSEngine *engine, int ms);
    // After it
    void pop();

protected:
    void run() override;

private:
    struct Call
    {
        QJSEngine *engine;
        QDeadlineTimer deadline;
        bool interrupted = false;
    };
    QMutex m_mutex;
    QWaitCondition m_wake;
    QList<Call> m_calls;
    bool m_quit = false;
};

// The user's scripts: the JavaScript files (.js) of the profile's scripts
// folder, loaded at startup in the order of their names, each in its own
// engine (QJSEngine) with adIRC's API (scriptapi.js: irc, console, the
// timers). A script hears the events of the networks that it listens to
// (IrcSession::scriptEvent), adds commands, says, sends and shows things; it
// has no access to the files, the network or the interface, and never to a
// password. One that runs too long at once (TimeLimitMs) is stopped.
class ScriptManager : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("The scripts belong to the client")
    Q_PROPERTY(QString folder READ folder CONSTANT)
    // The scripts of the folder, by name: [{name, enabled, running, error
    // (why it stopped, or its last error), commands, events}]
    Q_PROPERTY(QVariantList scripts READ scripts NOTIFY scriptsChanged)
    // The commands that they add, by name: [{name, usage, text, script}]
    Q_PROPERTY(QVariantList commands READ commands NOTIFY commandsChanged)

public:
    // How long a script may run at once
    static constexpr int TimeLimitMs = 5000;
    // Scripts running one another's commands
    static constexpr int MaxDepth = 10;
    static constexpr qint64 MaxScriptBytes = 1024 * 1024;
    // What one script keeps (irc.storage), as JSON
    static constexpr int MaxStorageBytes = 1024 * 1024;
    static constexpr int MaxTimers = 1000;
    // An interval shorter than this is made this long
    static constexpr int MinIntervalMs = 10;
    // The same error of a script is shown again after this long
    static constexpr int ErrorRepeatSeconds = 60;

    // folder: the scripts folder; settingsFile: adIRC.ini, where the
    // scripts turned off are listed ([scripts] disabled)
    ScriptManager(const QString &folder, const QString &settingsFile, QObject *parent = nullptr);
    ~ScriptManager() override;

    QString folder() const;
    QVariantList scripts() const;
    QVariantList commands() const;

    // The window the user is looking at: where irc.print and console.log
    // write, and what irc.current is (none: the console of the first
    // network)
    void setCurrentBuffer(const std::function<Buffer *()> &current) { m_current = current; }
    void addSession(IrcSession *session);
    void removeSession(IrcSession *session);

    // Loads the scripts of the folder that are not turned off
    void start();
    // Stops them all: their "unload" handlers, what they keep saved
    void stop();

    // Stops the scripts, reads the folder again and loads them
    Q_INVOKABLE void reload();
    // Turns a script on (loaded) or off (stopped), for the next starts too
    Q_INVOKABLE void setEnabled(const QString &name, bool enabled);
    // The folder in the file manager (made if need be)
    Q_INVOKABLE void openFolder() const;

    // A command typed in `buffer` (or run): /scripts, or one that a script
    // added. False when it is neither.
    bool runCommand(IrcSession *session, Buffer *buffer, const QString &command, const QString &args);
    QStringList commandNames() const;

    // How long a script may run at once (the tests make it shorter)
    void setTimeLimit(int ms) { m_timeLimit = ms; }

signals:
    void scriptsChanged();
    void commandsChanged();

private:
    friend class ScriptBridge;

    struct Command
    {
        QString name;
        QString usage;
        QString text;
    };
    struct Script
    {
        QString name; // the file's name
        QString path;
        bool enabled = true;
        bool running = false;
        QString error;
        QJSEngine *engine = nullptr;
        ScriptBridge *bridge = nullptr; // the engine's
        // What scriptapi.js gives back: dispatch(type, json),
        // command(name, json), timer(id)
        QJSValue dispatch;
        QJSValue command;
        QJSValue timer;
        QSet<QString> events;
        QMap<QString, Command> commands; // by lower-case name
        QHash<int, QTimer *> timers;
        int nextTimer = 1;
        // What it keeps (irc.storage): the JSON of each value
        QMap<QString, QString> storage;
        int storageBytes = 0;
        bool storageDirty = false;
        // The last error shown, and when
        QString shownError;
        QDateTime shownAt;
    };

    Script *find(const QString &name) const;
    void startScript(Script *s);
    // `why`: the error that stops it (at `line` of the script), shown; ""
    // when it is stopped as asked, its "unload" handlers called
    void stopScript(Script *s, const QString &why = {}, int line = 0);
    // A call into a script, watched; the result, undefined when it failed
    QJSValue call(Script *s, const QJSValue &function, const QJSValueList &arguments);
    // An exception of a script (`stack`: where it was thrown): noted, and
    // shown where the user is looking
    void reportException(Script *s, const QString &message, const QString &stack);
    // `line` 0: not known
    void reportText(Script *s, const QString &message, int line = 0);
    void dispatch(IrcSession *session, const QString &type, const QVariantMap &event);
    void updateEvents();
    void saveStorage(Script *s);
    void loadStorage(Script *s);
    void scheduleSave();
    QString storagePath(const Script *s) const;
    QStringList disabledScripts() const;
    void scriptsCommand(Buffer *buffer, const QString &args);
    QString stoppedText() const;

    // For the bridge
    IrcSession *session(const QString &id) const;
    Buffer *currentBuffer() const;
    // A window of a network: "" its server's console; null when there is no
    // such window
    Buffer *window(const QString &id, const QString &name) const;
    void show(Buffer *buffer, const QString &text, bool isError);

    QString m_folder;
    QString m_settingsFile;
    std::function<Buffer *()> m_current;
    QList<QPointer<IrcSession>> m_sessions;
    std::vector<std::unique_ptr<Script>> m_scripts;
    std::unique_ptr<ScriptWatchdog> m_watchdog;
    QTimer m_saveTimer;
    QString m_api; // scriptapi.js
    int m_timeLimit = TimeLimitMs;
    int m_depth = 0;
};

// What a script's engine sees of adIRC (as `bridge` in scriptapi.js, never
// as a global): the structured answers are JSON, which scriptapi.js reads.
// A network is known by its id (IrcSession::logKey).
class ScriptBridge : public QObject
{
    Q_OBJECT

public:
    ScriptBridge(ScriptManager *manager, const QString &script);

    Q_INVOKABLE QString scriptName() const { return m_script; }
    Q_INVOKABLE QString version() const;
    // The ids of the networks, in the order of the list
    Q_INVOKABLE QString networks() const;
    // {id, name, host, port, tls, nick, connected, channels}, or null
    Q_INVOKABLE QString networkInfo(const QString &id) const;
    // The members of a channel: [{nick, prefix, modes, user, host, account,
    // realName, away}], or null
    Q_INVOKABLE QString users(const QString &id, const QString &channel) const;
    // The window the user is looking at: {network, window, type}, or null
    Q_INVOKABLE QString current() const;
    Q_INVOKABLE bool isChannel(const QString &id, const QString &name) const;

    // kind: "message", "action" or "notice"
    Q_INVOKABLE bool say(const QString &id, const QString &target, const QString &text, const QString &kind);
    Q_INVOKABLE bool send(const QString &id, const QString &line);
    // As if typed in a window ("" the server's console; no network: the
    // current window)
    Q_INVOKABLE bool execute(const QString &id, const QString &window, const QString &line);
    Q_INVOKABLE bool print(const QString &id, const QString &window, const QString &text, bool isError);
    // console.log and its kin
    Q_INVOKABLE void log(const QString &level, const QString &text);
    // An exception in a handler: its message, and the stack
    Q_INVOKABLE void error(const QString &message, const QString &stack);

    Q_INVOKABLE void listen(const QString &type);
    Q_INVOKABLE void unlisten(const QString &type);
    // "" when added, otherwise why not
    Q_INVOKABLE QString addCommand(const QString &name, const QString &usage, const QString &text);
    // The id of the timer, 0 when there are too many
    Q_INVOKABLE int addTimer(int ms, bool repeat);
    Q_INVOKABLE void removeTimer(int id);

    // The JSON of a value kept, "" when there is none
    Q_INVOKABLE QString storageGet(const QString &key) const;
    // False when it would be too much
    Q_INVOKABLE bool storageSet(const QString &key, const QString &json);
    Q_INVOKABLE void storageRemove(const QString &key);
    Q_INVOKABLE QString storageKeys() const;

private:
    // Its script, while it runs with this bridge
    ScriptManager::Script *script() const;

    QPointer<ScriptManager> m_manager;
    QString m_script;
};
