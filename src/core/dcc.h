// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHostAddress>
#include <QString>
#include <QStringList>

// DCC (Direct Client-to-Client): files and chats offered in CTCP messages
// through the server, then sent over a direct TCP connection between the
// two clients. https://modern.ircdocs.horse/dcc
//
//   SEND <file> <address> <port> [size] [token]   offers a file
//   CHAT chat <address> <port> [token]            offers a chat
//   RESUME <file> <port> <position> [token]       the receiver has the start of it
//   ACCEPT <file> <port> <position> [token]       the sender goes on from there
//   REJECT SEND <file>, REJECT CHAT chat          the offer is declined (a CTCP reply)
//
// In a passive offer (port 0, and a token) the receiver opens the connection:
// it listens, and answers with the same offer, its own address and port, and
// the token. The receiver of a file acknowledges what it got: the number of
// bytes of the file it has, as 4 bytes in network order (modulo 2^32).
namespace Dcc {

struct Request
{
    enum Type { Invalid, Send, Chat, Resume, Accept, Reject };

    Type type = Invalid;
    // SEND, RESUME, ACCEPT, REJECT: as it was given, not to be used as a path
    QString fileName;
    // SEND, CHAT: where to connect
    QHostAddress address;
    // SEND, CHAT: 0 in a passive offer. RESUME, ACCEPT: that of the offer
    quint16 port = 0;
    // SEND: -1 when not given
    qint64 size = -1;
    // RESUME, ACCEPT
    qint64 position = 0;
    // Passive DCC
    QString token;
    // REJECT: what is declined (Send or Chat)
    Type rejected = Invalid;

    bool isValid() const { return type != Invalid; }
    bool isPassive() const { return port == 0; }
};

// The arguments of a CTCP DCC message, e.g. "SEND file.txt 3232235777 5000 1234"
Request parse(const QString &arguments);

// The arguments of the CTCP DCC messages to send (what follows "DCC ")
QString sendOffer(const QString &fileName, const QHostAddress &address, quint16 port, qint64 size,
                  const QString &token = {});
QString chatOffer(const QHostAddress &address, quint16 port, const QString &token = {});
QString resume(const QString &fileName, quint16 port, qint64 position, const QString &token = {});
QString accept(const QString &fileName, quint16 port, qint64 position, const QString &token = {});
QString reject(Request::Type type, const QString &fileName);

// IPv4 as a number (3232235777 for 192.168.1.1), IPv6 as text
QString encodeAddress(const QHostAddress &address);
QHostAddress decodeAddress(const QString &text);
// An address of the Internet: not of a local network, nor the loopback
bool isPublic(const QHostAddress &address);

// A name for a file offered by someone: no folder, no character that a file
// name cannot have, nothing invisible (that could disguise its extension),
// not hidden, no name reserved by Windows, at most 180 characters
QString safeFileName(const QString &offered);

// The n-th name for a file: "name.ext", then "name (2).ext"... (the
// extension, and a .tar before it, stay at the end)
QString numberedName(const QString &name, int n);

// A path in `folder` for a file named `name` that is free: no file there,
// nor its .part, nor in `taken`. "name (2).ext" and so on otherwise.
QString freePath(const QString &folder, const QString &name, const QStringList &taken = {});

// The file being received at `path`, until it is complete
QString partPath(const QString &path);

// "2.3 MB", "512 bytes"
QString formatSize(qint64 bytes);

} // namespace Dcc
