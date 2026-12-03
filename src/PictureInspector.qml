import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: inspector
    required property color panelColor
    required property color secondaryText
    required property color conflictColor
    required property var selectedPictureIds
    required property var formatTime
    signal removeSelectedRequested()

    readonly property var picture: selectedPictureIds.length === 1
        ? (backend.pictures.find(card => card.id === selectedPictureIds[0]) || null)
        : null
    readonly property var dragTiming: picture ? backend.pictureDragPreview[picture.id] : null
    readonly property var timing: dragTiming || picture
    readonly property bool canEditTiming: backend.soundtrackDurationUs > 0 && backend.draggedPictureId === ""

    objectName: "inspector"
    color: panelColor
    radius: theme.radius
    border.width: timing && timing.conflicts.length > 0 ? 1 : 0
    border.color: conflictColor

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 6

        Label {
            Layout.fillWidth: true
            text: qsTr("Picture Inspector")
            font.pixelSize: 16
            font.weight: Font.DemiBold
        }
        Label {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: inspector.selectedPictureIds.length === 0
            text: qsTr("Select a Picture to inspect it.")
            wrapMode: Text.Wrap
            color: inspector.secondaryText
        }
        ColumnLayout {
            objectName: "multiSelectionSummary"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: inspector.selectedPictureIds.length > 1
            spacing: 8

            Label {
                objectName: "multiSelectionCount"
                Layout.fillWidth: true
                text: qsTr("%1 Pictures selected").arg(inspector.selectedPictureIds.length)
                wrapMode: Text.Wrap
            }
            Button {
                objectName: "bulkRemoveButton"
                text: qsTr("Remove %1 Pictures").arg(inspector.selectedPictureIds.length)
                Material.roundedScale: theme.radius
                onClicked: inspector.removeSelectedRequested()
            }
            Item { Layout.fillHeight: true }
        }
        ScrollView {
            id: details
            objectName: "pictureInspectorDetails"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: inspector.picture !== null
            clip: true
            contentWidth: availableWidth - 12
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

            ColumnLayout {
                width: details.contentWidth
                spacing: 4

                Image {
                    objectName: "inspectedPictureImage"
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(124, width * 9 / 16)
                    source: inspector.picture ? inspector.picture.source : ""
                    sourceSize.width: 640
                    sourceSize.height: 360
                    asynchronous: true
                    autoTransform: true
                    fillMode: Image.PreserveAspectFit
                }
                Label {
                    objectName: "inspectedPictureName"
                    Layout.fillWidth: true
                    text: inspector.picture ? inspector.picture.name : ""
                    textFormat: Text.PlainText
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                Repeater {
                    model: inspector.timing ? inspector.timing.conflicts : []
                    Label {
                        required property string modelData
                        objectName: "pictureTimingConflict"
                        Layout.fillWidth: true
                        text: modelData
                        wrapMode: Text.Wrap
                        color: inspector.conflictColor
                    }
                }
                Label {
                    objectName: "pictureTimingNeedsAudio"
                    Layout.fillWidth: true
                    visible: backend.soundtrackDurationUs <= 0
                    text: qsTr("Add a song to edit timing.")
                    wrapMode: Text.Wrap
                    color: inspector.secondaryText
                }
                FixedTimeControl {
                    Layout.fillWidth: true
                    start: true
                    pictureId: inspector.picture ? inspector.picture.id : ""
                    timing: inspector.timing
                    canEditTiming: inspector.canEditTiming
                    formatTime: inspector.formatTime
                }
                FixedTimeControl {
                    Layout.fillWidth: true
                    start: false
                    pictureId: inspector.picture ? inspector.picture.id : ""
                    timing: inspector.timing
                    canEditTiming: inspector.canEditTiming
                    formatTime: inspector.formatTime
                }
            }
        }
    }
}
