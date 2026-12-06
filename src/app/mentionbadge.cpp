// SPDX-License-Identifier: GPL-3.0-or-later
#include "mentionbadge.h"

#include <QFont>
#include <QPainter>

int MentionBadge::count(const QList<Unread> &conversations, bool mentions, bool privateMessages)
{
    int total = 0;
    for (const Unread &c : conversations) {
        if (Buffer::wants(c.level, c.privateConversation, true, mentions, privateMessages))
            total += c.highlights;
        if (Buffer::wants(c.level, c.privateConversation, false, mentions, privateMessages))
            total += c.unread - c.highlights;
    }
    return total;
}

QString MentionBadge::label(int count)
{
    return count > 9 ? QStringLiteral("9+") : QString::number(count);
}

QImage MentionBadge::trayIcon(int count, int size)
{
    // The icon drawn at the nearest size above, as the resources have it
    int file = 256;
    for (int available : {16, 20, 24, 32, 40, 48, 64, 128, 256}) {
        if (available >= size) {
            file = available;
            break;
        }
    }
    QImage image = QImage(QStringLiteral(":/icons/adirc-%1.png").arg(file)).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) {
        image = QImage(size, size, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
    } else if (image.width() != size) {
        image = image.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    if (count <= 0)
        return image;

    // A red disc over the bottom right of the icon, with a ring of the
    // background's color around it to set it apart
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    const qreal side = size * 0.64;
    const QRectF disc(size - side, size - side, side, side);
    const qreal ring = qMax(1.0, size / 16.0);
    painter.setCompositionMode(QPainter::CompositionMode_Clear);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::black);
    painter.drawEllipse(disc.adjusted(-ring, -ring, ring, ring));
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.setBrush(QColor(0xe5, 0x48, 0x4d));
    painter.drawEllipse(disc);

    const QString text = label(count);
    QFont font;
    font.setBold(true);
    font.setPixelSize(qMax(5, qRound(side * (text.size() > 1 ? 0.56 : 0.72))));
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(disc, Qt::AlignCenter, text);
    return image;
}

BadgeImageProvider::BadgeImageProvider()
    : QQuickImageProvider(QQuickImageProvider::Image)
{
}

QImage BadgeImageProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    const int count = id.section(u'/', 1, 1).toInt();
    const int side = requestedSize.width() > 0 ? requestedSize.width() : 32;
    const QImage image = MentionBadge::trayIcon(count, side);
    if (size)
        *size = image.size();
    return image;
}
