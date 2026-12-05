// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QSslCertificate>
#include <QSslKey>
#include <QString>

// Our own certificate (CertFP): a PEM file with the certificate and its
// private key, as made by
//   openssl req -x509 -new -newkey rsa:4096 -sha256 -days 1096 -nodes
//           -keyout nick.pem -out nick.pem
// Networks know us by its fingerprint, and sign us in with it (SASL
// EXTERNAL). RSA keys everywhere; EC keys with the OpenSSL backend of Qt
// (Linux), the others passing keys on as PKCS#12, which Qt makes for RSA only.
struct ClientCertificate
{
    QSslCertificate certificate;
    QSslKey key;
    QString error; // why it cannot be used ("" when it can)

    bool isUsable() const { return error.isEmpty(); }

    static ClientCertificate load(const QString &path);
};
