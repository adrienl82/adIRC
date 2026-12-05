// SPDX-License-Identifier: GPL-3.0-or-later
#include "certificateinfo.h"

#include "ircconnection.h"

#include <QDateTime>
#include <QSslKey>

namespace CertificateInfo {

QString formatFingerprint(const QString &hex)
{
    QStringList bytes;
    for (qsizetype i = 0; i + 1 < hex.size(); i += 2)
        bytes << hex.mid(i, 2).toUpper();
    const qsizetype half = (bytes.size() + 1) / 2;
    return bytes.mid(0, half).join(u':') + u'\n' + bytes.mid(half).join(u':');
}

QVariantMap describe(const QSslCertificate &certificate)
{
    const auto first = [](const QStringList &values) { return values.value(0); };
    QString keyType;
    switch (certificate.publicKey().algorithm()) {
    case QSsl::Rsa:
        keyType = QStringLiteral("RSA");
        break;
    case QSsl::Ec:
        keyType = QStringLiteral("EC");
        break;
    case QSsl::Dsa:
        keyType = QStringLiteral("DSA");
        break;
    default:
        break;
    }
    if (!keyType.isEmpty() && certificate.publicKey().length() > 0)
        keyType += u' ' + QString::number(certificate.publicKey().length());

    const QDateTime now = QDateTime::currentDateTimeUtc();
    const QString fingerprint = IrcConnection::fingerprint(certificate);
    return {
        {QStringLiteral("subject"), first(certificate.subjectInfo(QSslCertificate::CommonName))},
        {QStringLiteral("subjectOrganization"), first(certificate.subjectInfo(QSslCertificate::Organization))},
        {QStringLiteral("issuer"), first(certificate.issuerInfo(QSslCertificate::CommonName))},
        {QStringLiteral("issuerOrganization"), first(certificate.issuerInfo(QSslCertificate::Organization))},
        {QStringLiteral("selfSigned"), certificate.isSelfSigned()},
        {QStringLiteral("validFrom"), certificate.effectiveDate().toUTC().date().toString(Qt::ISODate)},
        {QStringLiteral("validUntil"), certificate.expiryDate().toUTC().date().toString(Qt::ISODate)},
        {QStringLiteral("expired"), certificate.expiryDate() < now},
        {QStringLiteral("notYetValid"), certificate.effectiveDate() > now},
        {QStringLiteral("names"), QStringList(certificate.subjectAlternativeNames().values(QSsl::DnsEntry))},
        {QStringLiteral("keyType"), keyType},
        {QStringLiteral("fingerprint"), fingerprint},
        {QStringLiteral("fingerprintText"), formatFingerprint(fingerprint)},
    };
}

} // namespace CertificateInfo
