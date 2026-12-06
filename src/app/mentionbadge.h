// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QImage>
#include <QList>
#include <QQuickImageProvider>
#include <QString>

// The number on adIRC's icon: the mentions of the user's nick and the
// private messages they have not seen. Qt puts it on the taskbar button
// (Windows), the Dock icon (macOS) or the launcher (Linux, where the desktop
// supports it); the icon of the notification area gets it from here.
namespace MentionBadge {

// The unread lines of a conversation meant for the user
// (Buffer::mentionCount, Buffer::isForUser)
struct Unread
{
    bool privateConversation = false;
    int mentions = 0;
};

// What the conversations hold for the user: the mentions of the channels
// and of the server consoles if `mentions`, the messages of the private
// conversations if `privateMessages` (Notifier's settings)
int count(const QList<Unread> &conversations, bool mentions, bool privateMessages);

// The number as the icon of the notification area shows it: there is room
// for one digit, "9+" above
QString label(int count);

// adIRC's icon, `size` pixels wide, with the number at its bottom right
QImage trayIcon(int count, int size);

} // namespace MentionBadge

// For the icon of the notification area: image://adirc/tray/<count>
class BadgeImageProvider : public QQuickImageProvider
{
public:
    BadgeImageProvider();
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};
