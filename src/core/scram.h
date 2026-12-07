// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QString>

#include <optional>

// SASL SCRAM (RFC 5802, RFC 7677), the client's side, without channel
// binding: the password is not sent, only the proof that we know it, and
// the server proves in turn that it knows it too. The account and the
// password are prepared as SASLprep has it (its spaces, the characters it
// leaves out, NFKC).
//
// The messages are those of the RFC, not encoded in base64: n,,n=user,r=…
// then r=…,s=…,i=… from the server, c=biws,r=…,p=… then v=… from it.
class Scram
{
    Q_DECLARE_TR_FUNCTIONS(Scram)

public:
    // SCRAM-SHA-256 and SCRAM-SHA-512 (SCRAM-SHA-1 too, for the RFC's
    // example); nothing for another mechanism
    static std::optional<QCryptographicHash::Algorithm> algorithmOf(const QString &mechanism);

    // `nonce`: ours, random unless given (tests)
    explicit Scram(QCryptographicHash::Algorithm algorithm, const QString &user, const QByteArray &nonce = {});

    QCryptographicHash::Algorithm algorithm() const { return m_algorithm; }

    // n,,n=user,r=nonce
    QByteArray clientFirst() const;

    // r=nonce,s=salt,i=count: false, and why, when it is not that, when its
    // nonce does not start with ours, or when it asks for too many rounds
    bool readServerFirst(const QByteArray &message, QString *error);
    bool hasServerFirst() const { return !m_serverFirst.isEmpty(); }
    QByteArray salt() const { return m_salt; }
    int iterations() const { return m_iterations; }

    // Hi(): PBKDF2 of the prepared password, which takes time by design (a
    // hundred milliseconds or so). Thread-safe.
    static QByteArray saltedPassword(QCryptographicHash::Algorithm algorithm, const QString &password,
                                     const QByteArray &salt, int iterations);

    // c=biws,r=nonce,p=proof, from the salted password
    QByteArray clientFinal(const QByteArray &saltedPassword);
    bool hasClientFinal() const { return !m_serverSignature.isEmpty(); }

    // v=signature: true when the server proves that it knows the password;
    // false, and why, otherwise (e=, the server's refusal, included)
    bool readServerFinal(const QByteArray &message, QString *error) const;

    // SASLprep (RFC 4013): non-ASCII spaces as spaces, the characters
    // "commonly mapped to nothing" left out, then NFKC
    static QString saslPrep(const QString &text);

    // What a message that cannot be read says
    static QString notUnderstood();

    // The most rounds a server may ask for (the most Atheme allows)
    static constexpr int kMaxIterations = 5'000'000;

private:
    QByteArray clientFirstBare() const;
    QByteArray hmac(const QByteArray &key, const QByteArray &message) const;

    QCryptographicHash::Algorithm m_algorithm;
    QByteArray m_user;        // prepared, '=' and ',' escaped
    QByteArray m_clientNonce;
    QByteArray m_nonce;       // ours, followed by the server's
    QByteArray m_salt;
    int m_iterations = 0;
    QByteArray m_serverFirst;
    QByteArray m_serverSignature; // the one the server must send
};
