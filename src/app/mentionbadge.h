// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "buffer.h"

#include <QImage>
#include <QList>
#include <QQuickImageProvider>
#include <QString>

// The number on adIRC's icon: the mentions of the user's nick and the
// private messages they have not seen. Qt puts it on the taskbar button
// (Windows), the Dock icon (macOS) or the launcher (Linux, where the desktop
// supports it); the icon of the notification area gets it from here.
namespace MentionBadge {

// The unread lines of a conversation (Buffer::allUnreadCount), those of
// them that mention the user (Buffer::highlightCount), and what it notifies
struct Unread
{
    bool privateConversation = false;
    int unread = 0;
    int highlights = 0;
    Buffer::NotifyLevel level = Buffer::NotifyDefault;
};

// What the conversations hold for the user, as each is set, or else as the
// settings choose (Buffer::wants): the mentions if `mentions`, all the
// messages of the private conversations if `privateMessages` (Notifier's)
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
