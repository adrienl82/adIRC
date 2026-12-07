// SPDX-License-Identifier: GPL-3.0-or-later
#include "idlemonitor.h"

#include <QCoreApplication>
#include <QEvent>

#include <algorithm>

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(Q_OS_MACOS)
#include <CoreGraphics/CGEventSource.h>
#elif defined(ADIRC_IDLE_DBUS)
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QGuiApplication>
#endif

namespace {

std::function<qint64()> &testSource()
{
    static std::function<qint64()> source;
    return source;
}

#if defined(Q_OS_WIN)
// The session's last input, from the tick count (milliseconds since the
// system started, wrapping after 49.7 days: their difference does not mind)
qint64 systemIdle()
{
    LASTINPUTINFO info;
    info.cbSize = sizeof(info);
    if (!GetLastInputInfo(&info))
        return -1;
    const DWORD idle = GetTickCount() - info.dwTime;
    // The last input's count may come a little after the one read here
    return idle > 0x7fffffff ? 0 : qint64(idle);
}
#elif defined(Q_OS_MACOS)
qint64 systemIdle()
{
    const double seconds =
        CGEventSourceSecondsSinceLastEventType(kCGEventSourceStateCombinedSessionState, kCGAnyInputEventType);
    return seconds >= 0 ? qint64(seconds * 1000) : -1;
}
#endif

} // namespace

IdleMonitor::IdleMonitor(QObject *parent)
    : QObject(parent)
{
    m_sinceInput.start();
    connect(&m_timer, &QTimer::timeout, this, &IdleMonitor::measure);
}

IdleMonitor::~IdleMonitor()
{
    stop();
}

void IdleMonitor::setSource(std::function<qint64()> source)
{
    testSource() = std::move(source);
}

void IdleMonitor::start(int interval)
{
    if (!m_timer.isActive()) {
        if (QCoreApplication *app = QCoreApplication::instance())
            app->installEventFilter(this);
    }
    m_timer.start(interval);
}

void IdleMonitor::stop()
{
    if (m_timer.isActive()) {
        if (QCoreApplication *app = QCoreApplication::instance())
            app->removeEventFilter(this);
    }
    m_timer.stop();
}

bool IdleMonitor::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::KeyPress:
    case QEvent::MouseButtonPress:
    case QEvent::MouseMove:
    case QEvent::Wheel:
    case QEvent::TouchBegin:
        m_sinceInput.restart();
        if (m_watchInput && !m_inputTold && !testSource()) {
            m_inputTold = true;
            // Once the event is handled, not from inside it
            QMetaObject::invokeMethod(this, [this] { emit measured(0); }, Qt::QueuedConnection);
        }
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

void IdleMonitor::measure()
{
    m_inputTold = false;
    if (testSource()) {
        emit measured(std::max<qint64>(testSource()(), 0));
        return;
    }
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    report(systemIdle());
#elif defined(ADIRC_IDLE_DBUS)
    askSession();
#else
    report(-1);
#endif
}

void IdleMonitor::report(qint64 system)
{
    // adIRC's own input is input too (the system's count may lag behind it)
    const qint64 own = m_sinceInput.elapsed();
    emit measured(system >= 0 ? std::min(system, own) : own);
}

#ifdef ADIRC_IDLE_DBUS
// GNOME's count (Mutter), under X11 and Wayland; else the screen saver's
// service (KDE), under X11 only: under Wayland it says 0. Both in
// milliseconds. Asked without waiting for the answer.
void IdleMonitor::askSession()
{
    if (m_asking)
        return;
    const bool wayland = QGuiApplication::platformName().startsWith(QLatin1String("wayland"));
    if (m_service == 0)
        m_service = 1;
    if (m_service == 2 && wayland)
        m_service = -1;
    if (m_service < 0) {
        report(-1);
        return;
    }
    const int service = m_service;
    const QDBusMessage call =
        service == 1 ? QDBusMessage::createMethodCall(QStringLiteral("org.gnome.Mutter.IdleMonitor"),
                                                      QStringLiteral("/org/gnome/Mutter/IdleMonitor/Core"),
                                                      QStringLiteral("org.gnome.Mutter.IdleMonitor"),
                                                      QStringLiteral("GetIdletime"))
                     : QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.ScreenSaver"),
                                                      QStringLiteral("/org/freedesktop/ScreenSaver"),
                                                      QStringLiteral("org.freedesktop.ScreenSaver"),
                                                      QStringLiteral("GetSessionIdleTime"));
    m_asking = true;
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call, 2000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, service] {
        watcher->deleteLater();
        m_asking = false;
        const QDBusMessage reply = watcher->reply();
        bool ok = reply.type() == QDBusMessage::ReplyMessage && reply.arguments().size() == 1;
        qint64 idle = -1;
        if (ok) {
            const QVariant value = reply.arguments().constFirst();
            idle = service == 1 ? qint64(value.toULongLong(&ok)) : qint64(value.toUInt(&ok));
        }
        // Some sessions answer 0 whatever the time (the screen saver's
        // service under Wayland): adIRC's own count instead, this time
        if (ok && service == 2 && idle == 0) {
            report(-1);
            return;
        }
        if (ok) {
            m_answered = true;
            report(idle);
            return;
        }
        // Not there: the next one, from the next measure (one that answered
        // before is asked again)
        if (m_service == service && !m_answered)
            m_service = service == 1 ? 2 : -1;
        report(-1);
    });
}
#endif
