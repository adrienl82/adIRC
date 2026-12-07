// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

#include <functional>

// How long the computer has gone without input (keyboard, mouse), in
// milliseconds: the system's own count where it gives one (Windows, macOS,
// GNOME, KDE on X11), else the time since adIRC's last input. Measured at
// each interval while started; adIRC's own input can also be told at once
// (setWatchInput), to see a return without waiting.
class IdleMonitor : public QObject
{
    Q_OBJECT

public:
    explicit IdleMonitor(QObject *parent = nullptr);
    ~IdleMonitor() override;

    void start(int interval);
    void stop();
    bool isStarted() const { return m_timer.isActive(); }
    void setInterval(int interval) { m_timer.setInterval(interval); }
    // adIRC's own input told at once (measured() with no time), until the
    // next measure
    void setWatchInput(bool watch) { m_watchInput = watch; }

    // For tests: the time without input comes from here alone (not from the
    // system, nor from adIRC's input); none to take the real one again
    static void setSource(std::function<qint64()> source);

signals:
    void measured(qint64 idle);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void measure();
    // The system's count (-1: none) with adIRC's own
    void report(qint64 system);
#ifdef ADIRC_IDLE_DBUS
    void askSession();
#endif

    QTimer m_timer;
    QElapsedTimer m_sinceInput; // adIRC's own last input
    bool m_watchInput = false;
    bool m_inputTold = false;
#ifdef ADIRC_IDLE_DBUS
    // Who tells it on the session bus: 0 not asked yet, 1 GNOME (Mutter),
    // 2 the screen saver's service (KDE), -1 nobody
    int m_service = 0;
    bool m_answered = false; // by m_service
    bool m_asking = false;
#endif
};
