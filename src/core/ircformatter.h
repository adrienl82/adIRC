// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

// Converts mIRC-style formatting codes (bold, italic, colors...) to HTML.
// https://modern.ircdocs.horse/formatting.html
namespace IrcFormatter {

// Rich text (Qt subset of HTML) with styles and clickable links.
QString toHtml(const QString &text, const QString &linkColor = QStringLiteral("#7aa2f7"));

// Plain text with every formatting code removed.
QString strip(const QString &text);

// Escapes HTML and turns URLs into links. No IRC formatting handling.
QString linkify(const QString &plain, const QString &linkColor = QStringLiteral("#7aa2f7"));

} // namespace IrcFormatter
