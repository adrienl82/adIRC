// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "dcc.h"
#include "textencoding.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QPair>
#include <QPointer>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

class QTcpServer;
class QTcpSocket;

// One DCC file transfer or chat, from the offer to its end. What is to be
// said to the other side through IRC goes out with ctcpRequested() (the DCC
// manager sends it); their answers come back with handleAnswer().
//
// A file received is written to "<path>.part", renamed to <path> once
// complete: a part left by an interrupted transfer is resumed when the same
// file is offered again.
class DccTransfer : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Transfers are made by the DCC manager")
    Q_PROPERTY(int id READ id CONSTANT)
    Q_PROPERTY(bool chat READ isChat CONSTANT)
    Q_PROPERTY(bool incoming READ isIncoming CONSTANT)
    Q_PROPERTY(bool passive READ isPassive NOTIFY stateChanged)
    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    // Our offer went out; an offer received was accepted
    Q_PROPERTY(bool started READ isStarted NOTIFY stateChanged)
    Q_PROPERTY(bool finished READ isFinished NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(QString nick READ nick NOTIFY nickChanged)
    // The IrcSession it came through
    Q_PROPERTY(QObject *session READ session CONSTANT)
    // The name of the file, as offered (made safe); filePath: where it is
    // or goes, under that name or another one if it is taken
    Q_PROPERTY(QString fileName READ fileName CONSTANT)
    Q_PROPERTY(QString filePath READ filePath NOTIFY fileChanged)
    // -1: not given
    Q_PROPERTY(qint64 size READ size CONSTANT)
    // The bytes of the file the receiver has (resumedFrom included)
    Q_PROPERTY(qint64 position READ position NOTIFY progressChanged)
    Q_PROPERTY(qint64 resumedFrom READ resumedFrom NOTIFY progressChanged)
    // Bytes per second, over the last seconds
    Q_PROPERTY(double speed READ speed NOTIFY progressChanged)
    // An offer received: the bytes of it received before, to resume from
    Q_PROPERTY(qint64 partialSize READ partialSize NOTIFY fileChanged)
    // The address of the other side, once known
    Q_PROPERTY(QString peer READ peer NOTIFY stateChanged)
    // How long the transfer took, once it is over
    Q_PROPERTY(int seconds READ seconds NOTIFY stateChanged)

public:
    enum State {
        Offered,    // received: waiting for the user to accept or decline it
        Waiting,    // for the other side: to accept our offer or our resume, to connect to us
        Connecting, // to the other side
        Active,     // the file goes through, the chat is open
        Done,       // the whole file went through, the chat was closed
        Failed,     // error() says why
        Cancelled,  // declined or stopped (error() may say by whom)
    };
    Q_ENUM(State)

    // How the other side can reach us when we listen
    struct Listening
    {
        QHostAddress address;  // ours, as the other side sees it
        quint16 firstPort = 0; // the ports to listen on; 0: any
        quint16 lastPort = 0;
    };

    // How long to wait for...
    static constexpr int OfferSeconds = 300;  // the other side to accept our offer
    static constexpr int ConnectSeconds = 30; // a connection to open
    static constexpr int ResumeSeconds = 15;  // an answer to RESUME, before starting over
    static constexpr int StallSeconds = 120;  // any data
    // A chat line longer than this (without its end) is cut
    static constexpr int MaxLine = 16384;

    // An offer received: a SEND or a CHAT request
    DccTransfer(const Dcc::Request &offer, const QString &nick, QObject *session, QObject *parent = nullptr);
    // An offer to make: a file to send (its path) or, without one, a chat
    DccTransfer(const QString &nick, const QString &path, QObject *session, QObject *parent = nullptr);
    ~DccTransfer() override;

    int id() const { return m_id; }
    bool isChat() const { return m_chat; }
    bool isIncoming() const { return m_incoming; }
    bool isPassive() const { return m_passive; }
    // start() was called: the offer went out, or was accepted
    bool isStarted() const { return m_started; }
    State state() const { return m_state; }
    bool isFinished() const { return m_state >= Done; }
    QString error() const { return m_error; }
    QString nick() const { return m_nick; }
    void setNick(const QString &nick);
    QObject *session() const { return m_session; }
    QString fileName() const { return m_fileName; }
    // The name in the offer, as it was given
    QString offeredName() const { return m_offeredName; }
    QString filePath() const { return m_path; }
    qint64 size() const { return m_size; }
    qint64 position() const { return m_position; }
    qint64 resumedFrom() const { return m_resumedFrom; }
    double speed() const { return m_speed; }
    qint64 partialSize() const { return m_partialSize; }
    QString peer() const;
    int seconds() const;
    QString token() const { return m_token; }

    // An offer of ours: whether the other side is to open the connection
    // (before start())
    void setPassive(bool passive);
    // An offer received: where the file goes, and the bytes of it already
    // in its .part (0: none, or starting over)
    void setDestination(const QString &path, qint64 partialSize);

    // Sends our offer, or accepts the one received
    void start(const Listening &listening);
    // An offer received is declined: the other side is told (DCC REJECT)
    void decline();
    // Stops it, whatever it is doing (the part received is kept)
    void cancel();
    // Ends it with an error
    void abort(const QString &error);

    // Whether an answer of the other side (RESUME, ACCEPT, the answer to a
    // passive offer) is for this transfer; the nick is checked by the caller
    bool matches(const Dcc::Request &answer) const;
    void handleAnswer(const Dcc::Request &answer);
    // The other side declined our offer (DCC REJECT)
    void rejected();

    // A line to the other side of an open chat
    bool sendLine(const QString &text, bool action);
    // That of the network the chat came from (UTF-8 unless set): the lines
    // of a chat are read and written as there
    TextEncoding encoding() const { return m_encoding; }
    void setEncoding(const TextEncoding &encoding) { m_encoding = encoding; }

signals:
    void stateChanged();
    void nickChanged();
    void fileChanged();
    void progressChanged();
    // A CTCP DCC message for the other side: what follows "DCC "
    void ctcpRequested(const QString &arguments);
    // A CTCP DCC reply (NOTICE) for the other side
    void ctcpReplyRequested(const QString &arguments);
    // A line of the chat from the other side
    void lineReceived(const QString &text, bool action);

private:
    void init();
    void setState(State state);
    void finish(State state, const QString &error = {});
    bool listen();
    void connectToPeer();
    void attach(QTcpSocket *socket);
    void onNewConnection();
    void begin();
    void proceed();
    void startOver();
    void onTimeout();
    void onTick();
    void onReadyRead();
    void onBytesWritten(qint64 bytes);
    void onDisconnected();
    void onSocketError();
    void receive();
    void finishReceiving();
    void writeMore();
    void readAcks();
    void checkSent();
    void readLines();
    void emitLine(const QByteArray &raw);

    int m_id;
    bool m_chat;
    bool m_incoming;
    bool m_passive = false;
    bool m_started = false;
    State m_state;
    QString m_error;
    QString m_nick;
    QPointer<QObject> m_session;
    TextEncoding m_encoding;
    QString m_offeredName;
    QString m_fileName;
    QString m_path;
    qint64 m_size = -1;
    qint64 m_position = 0;
    qint64 m_resumedFrom = 0;
    qint64 m_partialSize = 0;
    double m_speed = 0;

    // Where to connect (an offer received, the answer to a passive offer)
    QHostAddress m_peerAddress;
    quint16 m_peerPort = 0;
    // An offer received: its port. Ours: the port we listen on (0: passive)
    quint16 m_port = 0;
    QString m_token;
    Listening m_listening;
    bool m_resumeAsked = false;

    QFile m_file;
    QTcpServer *m_server = nullptr;
    QTcpSocket *m_socket = nullptr;
    QTimer m_timeout;
    QTimer m_tick;

    // Sending: read from the file and given to the socket, written by it,
    // and whether the receiver acknowledges
    qint64 m_queued = 0;
    qint64 m_written = 0;
    bool m_acknowledged = false;
    QByteArray m_acks;
    // Chat: the start of a line
    QByteArray m_line;

    // The speed: (milliseconds, position) of the last seconds
    QElapsedTimer m_clock;
    QList<QPair<qint64, qint64>> m_samples;
    qint64 m_lastData = 0;
    QDateTime m_begun;
    QDateTime m_ended;
};
