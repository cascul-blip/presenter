import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: page
    required property color panelColor
    required property color secondaryText

    function formatTime(microseconds) {
        const seconds = Math.floor(microseconds / 1000000)
        const fraction = microseconds % 1000000
        const timestamp = Math.floor(seconds / 60) + ":" + String(seconds % 60).padStart(2, "0")
        return fraction === 0 ? timestamp : timestamp + "." + String(fraction).padStart(6, "0").replace(/0+$/, "")
    }

    DropArea {
        anchors.fill: parent
        enabled: backend.projectFolder !== ""
        onEntered: drag => { drag.accepted = drag.hasUrls && (drag.supportedActions & Qt.CopyAction) !== 0 }
        onDropped: drop => {
            backend.importSongUrls(drop.urls)
            drop.accept(Qt.CopyAction)
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 18

        RowLayout {
            spacing: 16
            Button {
                text: qsTr("Close Project")
                Material.roundedScale: theme.radius
                onClicked: backend.closeProject()
            }
            Label {
                Layout.fillWidth: true
                text: backend.projectName
                elide: Text.ElideRight
                font.pixelSize: 24
                font.weight: Font.DemiBold
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 16

            Rectangle {
                objectName: "storyboard"
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: page.panelColor
                radius: theme.radius

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 20
                    spacing: 16
                    Label {
                        text: qsTr("Storyboard")
                        font.pixelSize: 20
                        font.weight: Font.DemiBold
                    }
                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        Label {
                            anchors.fill: parent
                            visible: seamList.count === 0
                            text: qsTr("No Pictures in this Project.")
                            wrapMode: Text.Wrap
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            color: page.secondaryText
                        }
                        ListView {
                            id: seamList
                            anchors.fill: parent
                            clip: true
                            spacing: 12
                            model: backend.songSeams
                            ScrollBar.vertical: ScrollBar {}
                            delegate: RowLayout {
                                required property int index
                                required property var modelData
                                width: ListView.view.width
                                spacing: 12
                                Rectangle {
                                    Layout.preferredHeight: 1
                                    Layout.preferredWidth: 20
                                    color: theme.accent
                                }
                                Label {
                                    objectName: "songSeam" + index
                                    text: qsTr("Song Seam · %1").arg(page.formatTime(modelData))
                                    color: page.secondaryText
                                }
                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 1
                                    color: theme.accent
                                }
                            }
                        }
                    }
                }
            }

            ColumnLayout {
                Layout.minimumWidth: 310
                Layout.maximumWidth: 310
                Layout.fillHeight: true
                spacing: 16

                Label {
                    text: qsTr("Preview")
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: width * 9 / 16
                    color: "black"
                    radius: theme.radius
                }
                Rectangle {
                    objectName: "inspector"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredHeight: 110
                    color: page.panelColor
                    radius: theme.radius

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 16
                        spacing: 8
                        Label {
                            text: qsTr("Picture Inspector")
                            font.pixelSize: 16
                            font.weight: Font.DemiBold
                        }
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Select a Picture to inspect it.")
                            wrapMode: Text.Wrap
                            color: page.secondaryText
                        }
                        Item { Layout.fillHeight: true }
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredHeight: 230
                    color: page.panelColor
                    radius: theme.radius

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 16
                        spacing: 8
                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("Soundtrack")
                                font.pixelSize: 16
                                font.weight: Font.DemiBold
                            }
                            Label {
                                visible: songList.count > 0
                                text: qsTr("%1 total").arg(page.formatTime(backend.soundtrackDurationUs))
                                color: page.secondaryText
                            }
                        }
                        RowLayout {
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
                                color: page.secondaryText
                                elide: Text.ElideRight
                            }
                        }
                        Item {
                            Layout.fillWidth: true
                            Layout.fillHeight: true

                            Label {
                                anchors.fill: parent
                                visible: songList.count === 0 && !backend.importingSongs
                                text: qsTr("No songs in the Soundtrack.")
                                wrapMode: Text.Wrap
                                color: page.secondaryText
                            }
                            ListView {
                                id: songList
                                anchors.fill: parent
                                clip: true
                                model: backend.soundtrack
                                ScrollBar.vertical: ScrollBar {}
                                delegate: RowLayout {
                                    required property int index
                                    required property var modelData
                                    width: ListView.view.width - 8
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
                                            text: page.formatTime(modelData.durationUs)
                                            color: page.secondaryText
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
                    }
                }
            }
        }
    }
}
