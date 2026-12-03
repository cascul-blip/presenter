import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: page
    required property color panelColor
    required property color secondaryText
    property string selectedPictureId: ""
    readonly property color conflictColor: theme.light ? "#b42318" : "#ff7373"

    Connections {
        target: backend
        function onProjectChanged() { page.selectedPictureId = "" }
    }

    function formatTime(microseconds, showTenths) {
        const totalTenths = showTenths
            ? Math.round(Math.abs(microseconds) / 100000)
            : Math.round(Math.abs(microseconds) / 1000000) * 10
        const sign = microseconds < 0 && totalTenths > 0 ? "−" : ""
        const totalSeconds = Math.floor(totalTenths / 10)
        const minutes = Math.floor(totalSeconds / 60)
        const seconds = totalSeconds % 60
        const base = sign + String(minutes).padStart(2, "0") + ":" + String(seconds).padStart(2, "0")
        return showTenths ? base + "." + (totalTenths % 10) : base
    }

    DropArea {
        anchors.fill: parent
        enabled: backend.projectFolder !== ""
        onEntered: drag => { drag.accepted = drag.hasUrls && (drag.supportedActions & Qt.CopyAction) !== 0 }
        onDropped: drop => {
            backend.importMediaUrls(drop.urls)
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
            Button {
                objectName: "undoButton"
                text: qsTr("Undo")
                enabled: backend.canUndo
                Material.roundedScale: theme.radius
                onClicked: backend.undo()
            }
            Button {
                objectName: "redoButton"
                text: qsTr("Redo")
                enabled: backend.canRedo
                Material.roundedScale: theme.radius
                onClicked: backend.redo()
            }
            Button {
                objectName: "exportButton"
                text: qsTr("Export")
                enabled: backend.exportReady && !backend.choosingExportDestination && !backend.exportInProgress
                Material.roundedScale: theme.radius
                onClicked: backend.startExport()
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 16

            Storyboard {
                objectName: "storyboard"
                Layout.fillWidth: true
                Layout.fillHeight: true
                panelColor: page.panelColor
                secondaryText: page.secondaryText
                formatTime: page.formatTime
                conflictColor: page.conflictColor
                selectedPictureId: page.selectedPictureId
                onPictureSelected: pictureId => { page.selectedPictureId = pictureId }
            }

            ColumnLayout {
                id: dock
                Layout.minimumWidth: 340
                Layout.maximumWidth: 340
                Layout.fillHeight: true
                spacing: 16

                Preview {
                    Layout.fillWidth: true
                    dockHeight: dock.height
                    secondaryText: page.secondaryText
                    formatTime: page.formatTime
                }
                PictureInspector {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.minimumHeight: 88
                    Layout.preferredHeight: picture ? 205 : 110
                    panelColor: page.panelColor
                    secondaryText: page.secondaryText
                    conflictColor: page.conflictColor
                    formatTime: page.formatTime
                    selectedPictureId: page.selectedPictureId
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
