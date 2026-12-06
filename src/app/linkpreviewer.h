// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QQuickImageProvider>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class QNetworkAccessManager;
class QNetworkReply;

// What a link leads to, read without a browser for its preview
namespace LinkPreview {

// What a web page says of itself in its head: Open Graph (og:title...),
// Twitter cards, or its <title> and description
struct Page
{
    QString title;
    QString description;
    QString site; // og:site_name, or the host without "www."
    QUrl image;   // absolute, http or https; empty when there is none
};

// The head of a page: `html` as received (its beginning at least), in
// `charset` when the server named it, otherwise in the one its <meta> names,
// or UTF-8. `url`: where it was found, for the relative addresses.
Page parsePage(const QByteArray &html, const QByteArray &charset, const QUrl &url);

// The text of some HTML (a <title>, the value of an attribute): its
// entities (&amp; &eacute; &#233; &#xE9;...) decoded, white space and
// control characters made single spaces
QString htmlText(QStringView html);

// Whether a host is this computer or on its local network: localhost, a
// name without a dot or under .local, a loopback, private or link-local
// address
bool isLocalHost(const QString &host);

// Whether a redirection is followed (or the picture of a page loaded): to
// http or https, not from https to http, and onto the local network only
// from it
bool follows(const QUrl &from, const QUrl &to);

// The picture in `data` scaled down to fit in `bounds`, and its size before.
// Null when it cannot be read, is an SVG, or has more than `maxPixels`
// pixels.
QImage thumbnail(const QByteArray &data, const QSize &bounds, QSize *original = nullptr,
                 qint64 maxPixels = 40'000'000);

} // namespace LinkPreview

// The previews of links (MessageView's Preview button): loaded when the user
// asks for them, never before. A page gives its title, description and
// picture, an image a picture of it, any other file its type and size,
// without being downloaded. Nothing of the user goes with the requests: no
// cookies, no credentials, no Referer.
class LinkPreviewer : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Client.previews")
    // Changes with any preview: for the bindings on preview()
    Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
    // What is read of a page (its head is enough), of an image
    static constexpr qint64 MaxPageBytes = 1 << 20;
    static constexpr qint64 MaxImageBytes = 10 << 20;
    // The pictures are made this large at most
    static constexpr QSize PictureBounds{640, 480};

    explicit LinkPreviewer(QObject *parent = nullptr);
    ~LinkPreviewer() override;

    // Loads the previews of these links not loaded yet, and again those that
    // failed: the user asked for them
    Q_INVOKABLE void load(const QStringList &urls);
    // Loads it when it is not known (it was forgotten): a preview shown again
    Q_INVOKABLE void request(const QString &url);
    // {state: "none", "loading", "ready" or "failed", kind: "page", "image"
    // or "file", host, title, description, site, image (an image:// URL, ""
    // when there is none), imageWidth, imageHeight, largeImage (the picture
    // of a page is to be shown wide, under its text), type (of the content),
    // size (bytes, -1 when unknown), sizeText, fileName, error (why it
    // failed)}
    Q_INVOKABLE QVariantMap preview(const QString &url) const;

    int revision() const { return m_revision; }

    // How long a server may stay silent (the whole request: twice that)
    void setTimeout(int ms) { m_timeoutMs = ms; }
    // How many previews are kept, and how many with a picture: the least
    // recently asked for are forgotten
    void setLimits(int previews, int pictures);

    // The picture of a preview, from any thread: image://preview/<id>
    static QImage picture(const QString &id);

signals:
    void changed();

private:
    enum class State { Loading, Ready, Failed };
    enum class Kind { Page, Image, File };
    // Reading the link itself, or the picture its page names
    enum class Stage { Link, Picture };

    struct Entry
    {
        State state = State::Loading;
        Kind kind = Kind::Page;
        Stage stage = Stage::Link;
        QString title;
        QString description;
        QString site;
        QString type;
        QString fileName;
        QString error;
        qint64 size = -1;
        QString pictureId;
        QSize pictureSize;
        quint64 used = 0;   // when it was last asked for
        quint64 serial = 0; // its loading: what comes for an older one is dropped
        QNetworkReply *reply = nullptr;
        bool typeKnown = false; // the headers of the reply were read
        QByteArray data;
        QByteArray charset;
        qsizetype scanned = 0; // of the page, looking for the end of its head
        QUrl url;              // where the reply is now, after redirections
    };

    struct Decoded
    {
        QImage image;
        QSize original;
    };

    void start(const QString &url);
    void get(const QString &key, const QUrl &url);
    // The entry this reply is loading, if it still is
    Entry *loading(const QString &key, const QNetworkReply *reply);
    void onRedirected(const QString &key, QNetworkReply *reply, const QUrl &to);
    // Returns false when the reply was stopped
    bool onHeaders(const QString &key, QNetworkReply *reply);
    void onData(const QString &key, QNetworkReply *reply);
    void onFinished(const QString &key, QNetworkReply *reply);
    void readPage(const QString &key);
    void decode(const QString &key);
    void onDecoded(const QString &key, quint64 serial, const Decoded &result);
    // The link failed, or only the picture of its page
    void fail(const QString &key, const QString &error);
    void ready(const QString &key);
    void stop(Entry &e);
    void forget(Entry &e);
    void prune();
    void touch();
    QString errorText(const QNetworkReply *reply) const;

    QNetworkAccessManager *m_network = nullptr;
    QHash<QString, Entry> m_entries;
    quint64 m_clock = 0;
    quint64 m_serial = 0;
    int m_revision = 0;
    int m_timeoutMs = 15000;
    int m_maxPreviews = 200;
    int m_maxPictures = 60;
};

// image://preview/<id>: the pictures of the previews
class PreviewImageProvider : public QQuickImageProvider
{
public:
    PreviewImageProvider();
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};
