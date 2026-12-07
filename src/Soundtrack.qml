import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ColumnLayout {
    id: soundtrack

    required property color secondaryText
    required property var formatTime
    required property real maximumAutomaticHeight
    readonly property int songRowHeight: 38
    readonly property int automaticRows: Math.max(1,
        Math.floor((maximumAutomaticHeight - importRow.implicitHeight - spacing) / songRowHeight))
    readonly property real minimumBodyHeight: importRow.implicitHeight
        + (songList.count > 0 ? spacing + songRowHeight : (emptyMessage.visible ? spacing + emptyMessage.implicitHeight : 0))
    spacing: 4

    RowLayout {
        id: importRow
        Layout.fillWidth: true
        WorkspaceButton {
            objectName: "importSongsButton"
            Layout.preferredHeight: 34
            text: qsTr("Import Songs")
            font.pixelSize: 12
            onClicked: backend.importSongs()
        }
        Label {
            Layout.fillWidth: true
            visible: backend.importingSongs
            text: qsTr("Importing songs…")
            color: soundtrack.secondaryText
            elide: Text.ElideRight
        }
    }

    Label {
        id: emptyMessage
        Layout.fillWidth: true
        visible: songList.count === 0 && !backend.importingSongs
        text: qsTr("No songs in the Soundtrack.")
        wrapMode: Text.Wrap
        color: soundtrack.secondaryText
    }

    ListView {
        id: songList
        objectName: "songList"
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.preferredHeight: Math.min(count, soundtrack.automaticRows) * soundtrack.songRowHeight
        visible: count > 0
        clip: true
        model: backend.soundtrack
        ScrollBar.vertical: ScrollBar {}
        delegate: RowLayout {
            id: songRow
            required property int index
            required property var modelData
            width: ListView.view.width - 8
            height: soundtrack.songRowHeight
            spacing: 2

            ItemDelegate {
                id: seekSong
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 0
                padding: 3
                Accessible.name: songRow.modelData.name
                onClicked: backend.seekPreview(songRow.index === 0 ? 0 : backend.songSeams[songRow.index - 1])

                background: Rectangle {
                    color: seekSong.down
                        ? Qt.tint(theme.colors.selection, Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, theme.light ? 0.26 : 0.34))
                        : (seekSong.hovered
                            ? Qt.tint(theme.colors.selection, Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, theme.light ? 0.16 : 0.22))
                            : "transparent")
                    radius: 6
                    border.width: seekSong.visualFocus ? 2 : (seekSong.hovered || seekSong.down ? 1 : 0)
                    border.color: seekSong.visualFocus || seekSong.down
                        ? theme.accent
                        : Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, theme.light ? 0.55 : 0.65)
                }

                contentItem: RowLayout {
                    spacing: 7

                    Rectangle {
                        Layout.preferredWidth: 25
                        Layout.preferredHeight: 24
                        radius: 5
                        color: Qt.tint(theme.background,
                            Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, theme.light ? 0.16 : 0.22))

                        Label {
                            anchors.centerIn: parent
                            text: "♫"
                            color: theme.light ? theme.foreground : theme.accent
                        }
                    }
                    Label {
                        objectName: "songTitle" + songRow.index
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: songRow.modelData.name
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                    }
                    Label {
                        text: soundtrack.formatTime(songRow.modelData.durationUs)
                        color: soundtrack.secondaryText
                        font.family: "monospace"
                        font.pixelSize: 11
                    }
                }
            }
            WorkspaceButton {
                id: moveUp
                objectName: "moveSongUp" + index
                Layout.preferredWidth: 25
                Layout.preferredHeight: 30
                padding: 0
                leftPadding: 0
                rightPadding: 0
                enabled: index > 0
                glyph: "↑"
                text: qsTr("Move song up")
                onClicked: backend.moveSong(index, index - 1)
            }
            WorkspaceButton {
                id: moveDown
                objectName: "moveSongDown" + index
                Layout.preferredWidth: 25
                Layout.preferredHeight: 30
                padding: 0
                leftPadding: 0
                rightPadding: 0
                enabled: index + 1 < songList.count
                glyph: "↓"
                text: qsTr("Move song down")
                onClicked: backend.moveSong(index, index + 1)
            }
            WorkspaceButton {
                id: remove
                objectName: "removeSong" + index
                Layout.preferredWidth: 25
                Layout.preferredHeight: 30
                padding: 0
                leftPadding: 0
                rightPadding: 0
                glyph: "×"
                text: qsTr("Remove song")
                onClicked: backend.removeSong(index)
            }
        }
    }
}
