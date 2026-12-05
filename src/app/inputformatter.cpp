// SPDX-License-Identifier: GPL-3.0-or-later
#include "inputformatter.h"

#include <QSyntaxHighlighter>
#include <QTextCursor>
#include <QTextDocument>

namespace {

// The preview of each line: the markers muted, the numbers of a color on
// that color, the text in its style
class FormatPreview : public QSyntaxHighlighter
{
public:
    explicit FormatPreview(InputFormatter *owner)
        : QSyntaxHighlighter(static_cast<QObject *>(owner))
        , m_owner(owner)
    {
    }

protected:
    void highlightBlock(const QString &text) override
    {
        for (const IrcFormatter::Run &run : IrcFormatter::markerRuns(text)) {
            QTextCharFormat format;
            if (run.code) {
                if (run.swatch.isEmpty()) {
                    format.setForeground(m_owner->codeColor());
                } else {
                    format.setBackground(QColor(run.swatch));
                    format.setForeground(QColor(IrcFormatter::textColorOn(run.swatch)));
                }
                setFormat(int(run.start), int(run.length), format);
                continue;
            }
            if (run.bold)
                format.setFontWeight(QFont::DemiBold);
            if (run.italic)
                format.setFontItalic(true);
            if (run.underline)
                format.setFontUnderline(true);
            if (run.strike)
                format.setFontStrikeOut(true);
            if (run.mono)
                format.setFontFamilies(QStringList{m_owner->monoFamily()});
            QColor fg = run.fg.isEmpty() ? QColor() : QColor(run.fg);
            QColor bg = run.bg.isEmpty() ? QColor() : QColor(run.bg);
            if (run.reverse) {
                const QColor text = fg.isValid() ? fg : m_owner->textColor();
                fg = bg.isValid() ? bg : m_owner->backgroundColor();
                bg = text;
            } else if (!fg.isValid() && bg.isValid()) {
                fg = QColor(IrcFormatter::textColorOn(run.bg)); // as the messages show it
            }
            if (fg.isValid())
                format.setForeground(fg);
            if (bg.isValid())
                format.setBackground(bg);
            setFormat(int(run.start), int(run.length), format);
        }
    }

private:
    InputFormatter *m_owner;
};

} // namespace

InputFormatter::InputFormatter(QObject *parent)
    : QObject(parent)
    , m_highlighter(new FormatPreview(this))
{
}

void InputFormatter::setDocument(QQuickTextDocument *document)
{
    if (m_document == document)
        return;
    if (m_textDocument)
        disconnect(m_textDocument, nullptr, this, nullptr);
    m_document = document;
    m_textDocument = document ? document->textDocument() : nullptr;
    m_highlighter->setDocument(m_textDocument);
    if (m_textDocument)
        connect(m_textDocument, &QTextDocument::contentsChange, this, &InputFormatter::onContentsChange);
    emit documentChanged();
}

void InputFormatter::setCodeColor(const QColor &color)
{
    if (m_codeColor == color)
        return;
    m_codeColor = color;
    m_highlighter->rehighlight();
    emit previewChanged();
}

void InputFormatter::setTextColor(const QColor &color)
{
    if (m_textColor == color)
        return;
    m_textColor = color;
    m_highlighter->rehighlight();
    emit previewChanged();
}

void InputFormatter::setBackgroundColor(const QColor &color)
{
    if (m_backgroundColor == color)
        return;
    m_backgroundColor = color;
    m_highlighter->rehighlight();
    emit previewChanged();
}

void InputFormatter::setMonoFamily(const QString &family)
{
    if (m_monoFamily == family)
        return;
    m_monoFamily = family;
    m_highlighter->rehighlight();
    emit previewChanged();
}

QStringList InputFormatter::palette() const
{
    QStringList colors;
    for (int i = 0; i < 16; ++i)
        colors << IrcFormatter::paletteColor(i);
    return colors;
}

QVariantMap InputFormatter::toggle(int code, int start, int end)
{
    return apply(IrcFormatter::toggle(text(), start, end, char16_t(code)));
}

QVariantMap InputFormatter::setColor(int fg, int bg, int start, int end)
{
    return apply(IrcFormatter::setColor(text(), start, end, fg, bg));
}

QVariantMap InputFormatter::clear(int start, int end)
{
    return apply(IrcFormatter::clear(text(), start, end));
}

// The text of the document, one character for each position, a line break
// for each new line
QString InputFormatter::text() const
{
    if (!m_textDocument)
        return {};
    QString text = m_textDocument->toRawText();
    for (QChar &c : text) {
        switch (c.unicode()) {
        case QChar::ParagraphSeparator:
        case QChar::LineSeparator:
        case 0xfdd0: // QTextBeginningOfFrame
        case 0xfdd1: // QTextEndOfFrame
            c = u'\n';
            break;
        default:
            break;
        }
    }
    return text;
}

// Replaces what changed, in one step to undo
QVariantMap InputFormatter::apply(const IrcFormatter::Edit &edit)
{
    if (m_textDocument) {
        const QString old = text();
        const qsizetype common = qMin(old.size(), edit.text.size());
        qsizetype prefix = 0;
        while (prefix < common && old.at(prefix) == edit.text.at(prefix))
            ++prefix;
        qsizetype suffix = 0;
        while (suffix < common - prefix
               && old.at(old.size() - 1 - suffix) == edit.text.at(edit.text.size() - 1 - suffix))
            ++suffix;
        if (old != edit.text) {
            QTextCursor cursor(m_textDocument);
            cursor.beginEditBlock();
            cursor.setPosition(int(prefix));
            cursor.setPosition(int(old.size() - suffix), QTextCursor::KeepAnchor);
            cursor.insertText(edit.text.mid(prefix, edit.text.size() - suffix - prefix));
            cursor.endEditBlock();
        }
    }
    return {{QStringLiteral("start"), int(edit.start)}, {QStringLiteral("end"), int(edit.end)}};
}

// Codes pasted (or dropped) in the input become markers, once the change
// is over
void InputFormatter::onContentsChange(int position, int removed, int added)
{
    Q_UNUSED(removed);
    if (added <= 0 || m_conversionPending || !m_textDocument)
        return;
    for (int i = position; i < position + added; ++i) {
        if (IrcFormatter::isFormattingCode(m_textDocument->characterAt(i))) {
            m_conversionPending = true;
            QMetaObject::invokeMethod(this, &InputFormatter::convertCodes, Qt::QueuedConnection);
            return;
        }
    }
}

void InputFormatter::convertCodes()
{
    m_conversionPending = false;
    if (!m_textDocument)
        return;
    const QString content = text();
    QTextCursor cursor(m_textDocument);
    bool editing = false;
    for (qsizetype i = 0; i < content.size(); ++i) {
        if (!IrcFormatter::isFormattingCode(content.at(i)))
            continue;
        if (!editing) {
            // Undone with the paste
            cursor.joinPreviousEditBlock();
            editing = true;
        }
        cursor.setPosition(int(i));
        cursor.setPosition(int(i) + 1, QTextCursor::KeepAnchor);
        cursor.insertText(QString(IrcFormatter::marker(content.at(i).unicode())));
    }
    if (editing)
        cursor.endEditBlock();
}
