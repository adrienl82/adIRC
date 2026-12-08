// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QList>
#include <QString>
#include <QStringView>

#include <optional>

// The encoding of a network's text. UTF-8 is the norm today; the older
// networks of Western Europe wrote Windows-1252, ISO-8859-1 (Latin-1) or
// ISO-8859-15 (Latin-9), a byte for each character.
//
// Reading: a line that is valid UTF-8 is read as UTF-8, whatever the
// network's encoding: text in one of the others with a letter beyond ASCII
// is almost never valid UTF-8, and many networks have both. Another line is
// read in the network's single-byte encoding, Windows-1252 on a UTF-8
// network. The bytes 0x80 to 0x9F, control characters in Latin-1 and
// Latin-9 that nobody writes, are read as Windows-1252 has them (€, ’, œ...),
// as browsers read Latin-1 (WHATWG Encoding Standard).
//
// Writing: in the network's encoding. A character it has no byte for is
// written "?".
class TextEncoding
{
public:
    enum Id { Utf8, Windows1252, Latin1, Latin9 };

    TextEncoding() = default;
    TextEncoding(Id id) : m_id(id) {}

    Id id() const { return m_id; }
    bool isUtf8() const { return m_id == Utf8; }
    // As adIRC.ini writes it: "UTF-8", "Windows-1252", "ISO-8859-1",
    // "ISO-8859-15"
    QString name() const;
    // From its name or one of its aliases (CP1252, Latin1, ISO8859-15,
    // Latin-9...), case ignored; none for another encoding
    static std::optional<TextEncoding> named(QStringView name);
    static QList<TextEncoding> all();

    QString decode(QByteArrayView bytes) const;
    // `lossy`, if given, tells whether a character had no byte, and was
    // written "?"
    QByteArray encode(QStringView text, bool *lossy = nullptr) const;
    // The text as it goes: "?" for each character the encoding has no byte
    // for (the text itself in UTF-8)
    QString writable(QStringView text) const;
    bool canWrite(QStringView text) const;

    bool operator==(const TextEncoding &other) const = default;

private:
    Id m_id = Utf8;
};
