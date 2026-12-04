import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ColumnLayout {
    id: soundtrack

    required property color secondaryText
    required property var formatTime
    required property real maximumAutomaticHeight
    readonly property int songRowHeight: 44
    readonly property int automaticRows: Math.max(1,
        Math.floor((maximumAutomaticHeight - importRow.implicitHeight - spacing) / songRowHeight))
    readonly property real minimumBodyHeight: importRow.implicitHeight
        + (songList.count > 0 ? spacing + songRowHeight : (emptyMessage.visible ? spacing + emptyMessage.implicitHeight : 0))
    spacing: 4

    RowLayout {
        id: importRow
        Layout.fillWidth: true
        Button {
            objectName: "importSongsButton"
            text: qsTr("Import Songs")
            Material.roundedScale: theme.radius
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
            required property int index
            required property var modelData
            width: ListView.view.width - 8
            height: soundtrack.songRowHeight
            spacing: 2

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Label {
                    objectName: "songTitle" + index
                    Layout.fillWidth: true
                    text: modelData.name
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                }
                Label {
                    text: soundtrack.formatTime(modelData.durationUs)
                    color: soundtrack.secondaryText
                }
            }
            ToolButton {
                id: moveUp
                objectName: "moveSongUp" + index
                Layout.preferredWidth: 34
                enabled: index > 0
                text: "↑"
                Accessible.name: qsTr("Move song up")
                ToolTip.text: moveUp.Accessible.name
                ToolTip.visible: hovered
                onClicked: backend.moveSong(index, index - 1)
            }
            ToolButton {
                id: moveDown
                objectName: "moveSongDown" + index
                Layout.preferredWidth: 34
                enabled: index + 1 < songList.count
                text: "↓"
                Accessible.name: qsTr("Move song down")
                ToolTip.text: moveDown.Accessible.name
                ToolTip.visible: hovered
                onClicked: backend.moveSong(index, index + 1)
            }
            ToolButton {
                id: remove
                objectName: "removeSong" + index
                Layout.preferredWidth: 34
                text: "×"
                Accessible.name: qsTr("Remove song")
                ToolTip.text: remove.Accessible.name
                ToolTip.visible: hovered
                onClicked: backend.removeSong(index)
            }
        }
    }
}
