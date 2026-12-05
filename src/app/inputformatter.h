// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ircformatter.h"

#include <QColor>
#include <QObject>
#include <QPointer>
#include <QQuickTextDocument>
#include <QStringList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class QSyntaxHighlighter;
class QTextDocument;

// The formatting of the message being written. Its codes are shown as
// markers (IrcFormatter::toMarkers) and the text between them in its style;
// the formatting commands (bold, colors...) change the document of the
// input, each one a single step to undo; codes pasted in become markers.
class InputFormatter : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickTextDocument *document READ document WRITE setDocument NOTIFY documentChanged)
    // The preview: the color of the markers, the text and background colors
    // that Reverse swaps, the font of Monospace
    Q_PROPERTY(QColor codeColor READ codeColor WRITE setCodeColor NOTIFY previewChanged)
    Q_PROPERTY(QColor textColor READ textColor WRITE setTextColor NOTIFY previewChanged)
    Q_PROPERTY(QColor backgroundColor READ backgroundColor WRITE setBackgroundColor NOTIFY previewChanged)
    Q_PROPERTY(QString monoFamily READ monoFamily WRITE setMonoFamily NOTIFY previewChanged)
    // The 16 colors of the mIRC palette, "#rrggbb"
    Q_PROPERTY(QStringList palette READ palette CONSTANT)

public:
    explicit InputFormatter(QObject *parent = nullptr);

    QQuickTextDocument *document() const { return m_document; }
    void setDocument(QQuickTextDocument *document);
    QColor codeColor() const { return m_codeColor; }
    void setCodeColor(const QColor &color);
    QColor textColor() const { return m_textColor; }
    void setTextColor(const QColor &color);
    QColor backgroundColor() const { return m_backgroundColor; }
    void setBackgroundColor(const QColor &color);
    QString monoFamily() const { return m_monoFamily; }
    void setMonoFamily(const QString &family);
    QStringList palette() const;

    // On the selection from start to end (the cursor when they are equal);
    // they return the selection after: {start, end}
    // Bold (2), Italic (0x1D), Underline (0x1F), Strike (0x1E), Monospace
    // (0x11) or Reverse (0x16)
    Q_INVOKABLE QVariantMap toggle(int code, int start, int end);
    // Colors 0 to 15, 99 for the default, -1 to leave one as it is
    Q_INVOKABLE QVariantMap setColor(int fg, int bg, int start, int end);
    Q_INVOKABLE QVariantMap clear(int start, int end);

signals:
    void documentChanged();
    void previewChanged();

private:
    QString text() const;
    QVariantMap apply(const IrcFormatter::Edit &edit);
    void onContentsChange(int position, int removed, int added);
    void convertCodes();

    QPointer<QQuickTextDocument> m_document;
    QPointer<QTextDocument> m_textDocument;
    QSyntaxHighlighter *m_highlighter = nullptr;
    QColor m_codeColor = QColor(0x6c, 0x73, 0x83);
    QColor m_textColor = Qt::white;
    QColor m_backgroundColor = Qt::black;
    QString m_monoFamily = QStringLiteral("monospace");
    bool m_conversionPending = false;
};
