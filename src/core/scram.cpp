// SPDX-License-Identifier: GPL-3.0-or-later
#include "scram.h"

#include <QMessageAuthenticationCode>
#include <QPasswordDigestor>
#include <QRandomGenerator>

namespace {

// RFC 3454 C.1.2: spaces other than U+0020
bool isNonAsciiSpace(char32_t c)
{
    return c == 0x00A0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200B) || c == 0x202F || c == 0x205F
           || c == 0x3000;
}

// RFC 3454 B.1: "commonly mapped to nothing" (soft hyphen, joiners,
// variation selectors…)
bool isMappedToNothing(char32_t c)
{
    return c == 0x00AD || c == 0x034F || c == 0x1806 || (c >= 0x180B && c <= 0x180D)
           || (c >= 0x200B && c <= 0x200D) || c == 0x2060 || (c >= 0xFE00 && c <= 0xFE0F) || c == 0xFEFF;
}

// Printable, without ',': 24 random bytes in base64
QByteArray randomNonce()
{
    QByteArray bytes(24, Qt::Uninitialized);
    for (char &b : bytes)
        b = char(QRandomGenerator::system()->bounded(256));
    return bytes.toBase64();
}

std::optional<QByteArray> fromBase64(const QByteArray &text)
{
    const auto decoded = QByteArray::fromBase64Encoding(text, QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded)
        return std::nullopt;
    return decoded.decoded;
}

} // namespace

std::optional<QCryptographicHash::Algorithm> Scram::algorithmOf(const QString &mechanism)
{
    const QString name = mechanism.toUpper();
    if (name == QLatin1String("SCRAM-SHA-512"))
        return QCryptographicHash::Sha512;
    if (name == QLatin1String("SCRAM-SHA-256"))
        return QCryptographicHash::Sha256;
    if (name == QLatin1String("SCRAM-SHA-1"))
        return QCryptographicHash::Sha1;
    return std::nullopt;
}

Scram::Scram(QCryptographicHash::Algorithm algorithm, const QString &user, const QByteArray &nonce)
    : m_algorithm(algorithm)
    , m_clientNonce(nonce.isEmpty() ? randomNonce() : nonce)
{
    m_user = saslPrep(user).toUtf8();
    m_user.replace('=', "=3D");
    m_user.replace(',', "=2C");
}

QByteArray Scram::clientFirstBare() const
{
    return "n=" + m_user + ",r=" + m_clientNonce;
}

QByteArray Scram::clientFirst() const
{
    // No channel binding, nor another identity to act as
    return "n,," + clientFirstBare();
}

bool Scram::readServerFirst(const QByteArray &message, QString *error)
{
    const QList<QByteArray> parts = message.split(',');
    if (parts.constFirst().startsWith("m=")) {
        *error = tr("the server asks for an extension of SCRAM that adIRC does not know");
        return false;
    }
    if (parts.size() < 3 || !parts.at(0).startsWith("r=") || !parts.at(1).startsWith("s=")
        || !parts.at(2).startsWith("i=")) {
        *error = notUnderstood();
        return false;
    }
    const QByteArray nonce = parts.at(0).mid(2);
    if (!nonce.startsWith(m_clientNonce) || nonce.size() == m_clientNonce.size()) {
        *error = tr("the server's nonce does not continue adIRC's");
        return false;
    }
    const std::optional<QByteArray> salt = fromBase64(parts.at(1).mid(2));
    bool counted = false;
    const qlonglong iterations = parts.at(2).mid(2).toLongLong(&counted);
    if (!salt || salt->isEmpty() || !counted || iterations < 1) {
        *error = notUnderstood();
        return false;
    }
    if (iterations > kMaxIterations) {
        *error = tr("the server asks for %1 rounds, more than %2").arg(iterations).arg(kMaxIterations);
        return false;
    }
    m_nonce = nonce;
    m_salt = *salt;
    m_iterations = int(iterations);
    m_serverFirst = message;
    return true;
}

QByteArray Scram::saltedPassword(QCryptographicHash::Algorithm algorithm, const QString &password,
                                 const QByteArray &salt, int iterations)
{
    return QPasswordDigestor::deriveKeyPbkdf2(algorithm, saslPrep(password).toUtf8(), salt, iterations,
                                              QCryptographicHash::hashLength(algorithm));
}

QByteArray Scram::hmac(const QByteArray &key, const QByteArray &message) const
{
    return QMessageAuthenticationCode::hash(message, key, m_algorithm);
}

QByteArray Scram::clientFinal(const QByteArray &saltedPassword)
{
    // "biws": n,, in base64, as in our first message
    const QByteArray withoutProof = "c=biws,r=" + m_nonce;
    const QByteArray authMessage = clientFirstBare() + ',' + m_serverFirst + ',' + withoutProof;
    const QByteArray clientKey = hmac(saltedPassword, "Client Key");
    const QByteArray storedKey = QCryptographicHash::hash(clientKey, m_algorithm);
    const QByteArray clientSignature = hmac(storedKey, authMessage);
    QByteArray proof = clientKey;
    for (qsizetype i = 0; i < proof.size(); ++i)
        proof[i] = char(proof.at(i) ^ clientSignature.at(i));
    m_serverSignature = hmac(hmac(saltedPassword, "Server Key"), authMessage);
    return withoutProof + ",p=" + proof.toBase64();
}

bool Scram::readServerFinal(const QByteArray &message, QString *error) const
{
    const QByteArray first = message.split(',').constFirst();
    if (first.startsWith("e=")) {
        *error = tr("the server refuses it (%1)").arg(QString::fromUtf8(first.mid(2)));
        return false;
    }
    const std::optional<QByteArray> signature = first.startsWith("v=") ? fromBase64(first.mid(2)) : std::nullopt;
    if (!signature) {
        *error = notUnderstood();
        return false;
    }
    if (m_serverSignature.isEmpty() || *signature != m_serverSignature) {
        *error = tr("the server could not prove that it knows the password");
        return false;
    }
    return true;
}

QString Scram::saslPrep(const QString &text)
{
    QString mapped;
    mapped.reserve(text.size());
    for (const char32_t c : text.toUcs4()) {
        if (isMappedToNothing(c))
            continue;
        if (isNonAsciiSpace(c))
            mapped += u' ';
        else
            mapped += QString::fromUcs4(&c, 1);
    }
    return mapped.normalized(QString::NormalizationForm_KC);
}

QString Scram::notUnderstood()
{
    return tr("the server's message is not understood");
}
