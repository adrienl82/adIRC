// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QSslCertificate>
#include <QVariantMap>

// A certificate, as the dialogs show it
namespace CertificateInfo {

// "AB:CD:…" from a fingerprint in hex, on two lines of half each
QString formatFingerprint(const QString &hex);

// subject, subjectOrganization, issuer, issuerOrganization, selfSigned,
// validFrom, validUntil (yyyy-MM-dd), expired, notYetValid, names (the host
// names it is for), keyType ("RSA 2048"), fingerprint (in hex, see
// IrcConnection::fingerprint()) and fingerprintText (formatted)
QVariantMap describe(const QSslCertificate &certificate);

} // namespace CertificateInfo
