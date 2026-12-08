// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import AdIrc

// A line of the logs in a list (a search result, a mention): where and when
// it was said, then what
ItemDelegate {
    id: hit

    required property int index
    required property string timeText
    required property string network
    required property string buffer
    required property int kind
    required property string sender
    required property string senderColor
    required property string html

    // The one chosen
    property bool selected: false
    // The network after the conversation
    property bool showNetwork: false

    width: ListView.view.width
    Accessible.name: (showNetwork && buffer !== network ? buffer + ", " + network : buffer) + ", "
                     + Theme.spokenLine(kind, sender, Accessible.stripHtml(html)) + ", " + timeText
    leftInset: 6
    rightInset: 6
    leftPadding: 16
    rightPadding: 14
    topPadding: 8
    bottomPadding: 8

    background: Rectangle {
        radius: 6
        color: hit.selected ? Theme.selection : hit.hovered ? Theme.hover : "transparent"
    }

    contentItem: ColumnLayout {
        spacing: 3

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Label {
                Layout.fillWidth: true
                text: hit.showNetwork && hit.buffer !== hit.network ? hit.buffer + "  ·  " + hit.network : hit.buffer
                elide: Text.ElideRight
                color: Theme.textSecondary
                font.pixelSize: Theme.smallFontSize
                font.weight: Font.DemiBold
            }
            Label {
                text: hit.timeText
                color: Theme.textMuted
                font.pixelSize: Theme.smallFontSize
            }
        }

        Text {
            Layout.fillWidth: true
            text: Theme.logLineHtml(hit.kind, hit.sender, hit.senderColor, hit.html)
            textFormat: Text.RichText
            wrapMode: Text.Wrap
            maximumLineCount: 4
            elide: Text.ElideRight
            color: Theme.text
            font.pixelSize: Theme.fontSize - 1
        }
    }
}
