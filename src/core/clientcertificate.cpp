// SPDX-License-Identifier: GPL-3.0-or-later
#include "clientcertificate.h"

#include <QCoreApplication>
#include <QFile>
#include <QRegularExpression>
#include <QSslSocket>

#include <optional>

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("ClientCertificate", text);
}

// The algorithm of a key in PKCS#8 ("BEGIN PRIVATE KEY"): the object
// identifier near its start
std::optional<QSsl::KeyAlgorithm> pkcs8Algorithm(const QByteArray &der)
{
    const QByteArray head = der.left(32);
    if (head.contains(QByteArray::fromHex("06092a864886f70d010101"))) // rsaEncryption
        return QSsl::Rsa;
    if (head.contains(QByteArray::fromHex("06072a8648ce3d0201"))) // id-ecPublicKey
        return QSsl::Ec;
    return std::nullopt;
}

} // namespace

ClientCertificate ClientCertificate::load(const QString &path)
{
    ClientCertificate result;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        result.error = tr("it cannot be read (%1)").arg(file.errorString());
        return result;
    }
    const QByteArray data = file.read(1024 * 1024); // a few KB
    const QList<QSslCertificate> certificates = QSslCertificate::fromData(data, QSsl::Pem);
    if (certificates.isEmpty()) {
        result.error = tr("there is no certificate in it (a PEM file is expected)");
        return result;
    }
    result.certificate = certificates.first();

    // The key alone: some TLS backends only read a key that the data starts with
    static const QRegularExpression block(QStringLiteral("-----BEGIN ((?:[A-Z]+ )?)PRIVATE KEY-----.*?"
                                                         "-----END \\1PRIVATE KEY-----"),
                                          QRegularExpression::DotMatchesEverythingOption);
    const QRegularExpressionMatch match = block.match(QString::fromLatin1(data));
    if (!match.hasMatch()) {
        result.error = tr("there is no private key in it");
        return result;
    }
    const QString pem = match.captured(0);
    const QString kind = match.captured(1).trimmed();
    if (kind == QLatin1String("ENCRYPTED") || pem.contains(QLatin1String("Proc-Type: 4,ENCRYPTED"))) {
        result.error = tr("its private key is protected by a passphrase, which adIRC does not support");
        return result;
    }

    std::optional<QSsl::KeyAlgorithm> algorithm;
    if (kind == QLatin1String("RSA")) {
        algorithm = QSsl::Rsa;
    } else if (kind == QLatin1String("EC")) {
        algorithm = QSsl::Ec;
    } else if (kind.isEmpty()) {
        // PKCS#8: the algorithm is inside
        const QStringList lines = pem.split(u'\n', Qt::SkipEmptyParts);
        QByteArray base64;
        for (qsizetype i = 1; i + 1 < lines.size(); ++i)
            base64 += lines.at(i).trimmed().toLatin1();
        algorithm = pkcs8Algorithm(QByteArray::fromBase64(base64));
    }
    if (!algorithm) {
        result.error = tr("its kind of key is not supported (RSA or EC keys are)");
        return result;
    }
    if (*algorithm != QSsl::Rsa && QSslSocket::activeBackend() != QLatin1String("openssl")) {
        result.error = tr("its key is not an RSA key, the only kind adIRC can use on this system");
        return result;
    }
    result.key = QSslKey(pem.toLatin1(), *algorithm, QSsl::Pem, QSsl::PrivateKey);
    if (result.key.isNull())
        result.error = tr("its private key cannot be read");
    return result;
}
