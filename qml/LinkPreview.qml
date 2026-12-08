// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import AdIrc

// The preview of a link under its message (MessageView): the title,
// description and picture of a page, an image, or the type and size of a
// file. Loaded once the Preview button of its message was clicked; a click
// opens the link.
AbstractButton {
    id: card

    required property string url
    // The room there is
    property real maxWidth: 480

    // What Client.previews knows of the link: read again when it changes
    // (a binding on its revision would be compiled away, the value unused)
    property var info: Client.previews.preview(url)
    readonly property bool ready: info.state === "ready"
    readonly property bool isPage: ready && info.kind === "page"
    readonly property bool isImage: ready && info.kind === "image" && info.image !== ""
    readonly property bool isFile: ready && !isPage && !isImage
    // The picture of a page: wide under its text, or small at its side
    readonly property bool largePicture: isPage && info.image !== "" && info.largeImage
    readonly property bool smallPicture: isPage && info.image !== "" && !info.largeImage

    function join(parts) {
        return parts.filter(part => part && part.length > 0).join(" · ")
    }

    // Forgotten since (only so many are kept): loaded again
    onInfoChanged: if (info.state === "none") Qt.callLater(() => Client.previews.request(card.url))
    Component.onCompleted: Client.previews.request(url)

    Connections {
        target: Client.previews
        function onChanged() { card.info = Client.previews.preview(card.url) }
    }

    width: !ready ? Math.min(maxWidth, statusText.implicitWidth + leftPadding + rightPadding)
                  : isImage ? Math.min(maxWidth, Math.max(picture.width, 160) + leftPadding + rightPadding)
                            : maxWidth
    implicitHeight: contentItem.implicitHeight + topPadding + bottomPadding
    padding: ready ? 10 : 2
    leftPadding: isPage || isFile ? 16 : padding
    hoverEnabled: true
    focusPolicy: Qt.NoFocus
    onClicked: Qt.openUrlExternally(url)

    HoverHandler { cursorShape: Qt.PointingHandCursor }
    ToolTip.visible: hovered
    ToolTip.delay: 700
    ToolTip.text: url
    Accessible.role: Accessible.Link
    Accessible.name: (info.title || info.fileName || "") !== "" ? (info.title || info.fileName) + ", " + url : url

    background: Rectangle {
        visible: card.ready
        radius: 8
        color: card.hovered ? Theme.hover : Theme.surface
        border.color: Theme.border

        Rectangle {
            visible: card.isPage || card.isFile
            x: 6
            y: 8
            width: 3
            height: parent.height - 16
            radius: 1.5
            color: Theme.accent
        }
    }

    contentItem: Item {
        implicitHeight: !card.ready ? statusText.implicitHeight
                                    : card.isPage ? pageView.implicitHeight
                                                  : card.isImage ? imageView.implicitHeight
                                                                 : fileView.implicitHeight

        // Loading, or why there is no preview
        Label {
            id: statusText
            visible: !card.ready
            width: parent.width
            text: card.join([card.info.host, card.info.state === "failed" ? card.info.error
                                                                          : qsTr("Loading the preview…")])
            color: Theme.textMuted
            font.pixelSize: Theme.smallFontSize
            elide: Text.ElideRight
        }

        // A page
        Item {
            id: pageView
            visible: card.isPage
            width: parent.width
            implicitHeight: card.largePicture ? pageText.implicitHeight + 8 + largeImage.height
                                              : Math.max(pageText.implicitHeight, card.smallPicture ? 64 : 0)

            Column {
                id: pageText
                width: parent.width - (card.smallPicture ? 64 + 12 : 0)
                spacing: 3

                Label {
                    width: parent.width
                    visible: text.length > 0
                    text: card.info.site || ""
                    color: Theme.textMuted
                    font.pixelSize: Theme.smallFontSize
                    elide: Text.ElideRight
                }
                Label {
                    width: parent.width
                    text: card.info.title || card.info.host || ""
                    color: Theme.link
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }
                Label {
                    width: parent.width
                    visible: text.length > 0
                    text: card.info.description || ""
                    color: Theme.textSecondary
                    font.pixelSize: Theme.smallFontSize
                    wrapMode: Text.Wrap
                    maximumLineCount: 3
                    elide: Text.ElideRight
                }
            }
            Image {
                visible: card.smallPicture
                anchors.right: parent.right
                width: 64
                height: 64
                source: card.smallPicture ? card.info.image : ""
                fillMode: Image.PreserveAspectCrop
                clip: true
                smooth: true
                mipmap: true
            }
            Image {
                id: largeImage

                readonly property real fit: Math.min(1, parent.width / Math.max(1, card.info.imageWidth),
                                                     220 / Math.max(1, card.info.imageHeight))

                visible: card.largePicture
                y: pageText.implicitHeight + 8
                width: card.largePicture ? Math.round(card.info.imageWidth * fit) : 0
                height: card.largePicture ? Math.round(card.info.imageHeight * fit) : 0
                source: card.largePicture ? card.info.image : ""
                fillMode: Image.PreserveAspectFit
                smooth: true
                mipmap: true
            }
        }

        // An image
        Column {
            id: imageView
            visible: card.isImage
            width: parent.width
            spacing: 6

            Image {
                id: picture

                readonly property real fit: Math.min(1, (card.maxWidth - card.leftPadding - card.rightPadding)
                                                        / Math.max(1, card.info.imageWidth),
                                                     320 / Math.max(1, card.info.imageHeight))

                width: card.isImage ? Math.round(card.info.imageWidth * fit) : 0
                height: card.isImage ? Math.round(card.info.imageHeight * fit) : 0
                source: card.isImage ? card.info.image : ""
                fillMode: Image.PreserveAspectFit
                smooth: true
                mipmap: true
            }
            Label {
                width: parent.width
                text: card.join([card.info.fileName, card.info.sizeText])
                color: Theme.textMuted
                font.pixelSize: Theme.smallFontSize
                elide: Text.ElideMiddle
            }
        }

        // Another file: what it is, not what it holds
        Column {
            id: fileView
            visible: card.isFile
            width: parent.width
            spacing: 3

            Label {
                width: parent.width
                text: card.info.fileName || card.info.host || ""
                color: Theme.link
                font.weight: Font.DemiBold
                elide: Text.ElideMiddle
            }
            Label {
                width: parent.width
                text: card.join([card.info.host, card.info.type || qsTr("Unknown type"), card.info.sizeText])
                color: Theme.textSecondary
                font.pixelSize: Theme.smallFontSize
                elide: Text.ElideRight
            }
        }
    }
}
