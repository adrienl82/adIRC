// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "clientcertificate.h"
#include "ircconnection.h"

#include <QSslConfiguration>
#include <QSslServer>
#include <QSslSocket>
#include <QTcpServer>
#include <QTcpSocket>

#include <algorithm>

// A scripted IRC server on localhost: keeps the lines the client sends and
// sends whatever the test tells it to
class FakeServer : public QObject
{
public:
    // `certificate`: TLS with this certificate (a PEM file with its key)
    explicit FakeServer(const QString &certificate = {})
    {
        if (certificate.isEmpty()) {
            m_server = new QTcpServer(this);
        } else {
            const ClientCertificate own = ClientCertificate::load(certificate);
            auto *tls = new QSslServer(this);
            QSslConfiguration configuration = QSslConfiguration::defaultConfiguration();
            configuration.setLocalCertificate(own.certificate);
            configuration.setPrivateKey(own.key);
            // Asks for the client's certificate, as networks do, without checking it
            configuration.setPeerVerifyMode(QSslSocket::QueryPeer);
            tls->setSslConfiguration(configuration);
            connect(tls, &QSslServer::sslErrors, this, [](QSslSocket *socket, const QList<QSslError> &) {
                socket->ignoreSslErrors();
            });
            connect(tls, &QSslServer::startedEncryptionHandshake, this, [this] { ++handshakes; });
            m_server = tls;
        }
        connect(m_server, &QTcpServer::pendingConnectionAvailable, this, [this] {
            m_client = m_server->nextPendingConnection();
            if (auto *tls = qobject_cast<QSslSocket *>(m_client))
                clientFingerprint = IrcConnection::fingerprint(tls->peerCertificate());
            connect(m_client, &QTcpSocket::readyRead, this, &FakeServer::readLines);
            readLines(); // sent with the end of the handshake
        });
        m_server->listen(QHostAddress::LocalHost);
    }

    quint16 port() const { return m_server->serverPort(); }

    void send(const QByteArray &line)
    {
        m_client->write(line + "\r\n");
        m_client->flush();
    }

    qsizetype count(const char *line) const { return lines.count(QString::fromLatin1(line)); }
    bool sent(const char *line) const { return count(line) > 0; }

    QStringList nickLines() const
    {
        QStringList out;
        std::copy_if(lines.cbegin(), lines.cend(), std::back_inserter(out),
                     [](const QString &l) { return l.startsWith(QLatin1String("NICK ")); });
        return out;
    }

    // The line the client sent that starts so ("" if none)
    QString lineStarting(const char *start) const
    {
        for (const QString &line : lines) {
            if (line.startsWith(QLatin1String(start)))
                return line;
        }
        return {};
    }

    QStringList lines;
    QList<QByteArray> raw;     // the same, as bytes
    int handshakes = 0;        // TLS
    QString clientFingerprint; // the certificate the client showed (TLS)

private:
    void readLines()
    {
        m_buffer += m_client->readAll();
        qsizetype end;
        while ((end = m_buffer.indexOf("\r\n")) >= 0) {
            raw << m_buffer.left(end);
            lines << QString::fromUtf8(m_buffer.left(end));
            m_buffer.remove(0, end + 2);
        }
    }

    QTcpServer *m_server = nullptr;
    QTcpSocket *m_client = nullptr;
    QByteArray m_buffer;
};
