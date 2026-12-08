import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: inspector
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

    readonly property bool hasTimingConflicts: timing !== null && timing.conflicts.length > 0

    readonly property real minimumAutomaticBodyHeight: picture ? Math.min(110, implicitHeight) : implicitHeight
    readonly property bool canMovePicture: picture !== null && backend.draggedPictureId === ""

    objectName: "inspector"
    implicitHeight: picture ? detailsContent.implicitHeight
        : selectedPictureIds.length > 1 ? multiSelection.implicitHeight : selectionHint.implicitHeight

    function movePicture(offset: int): void {
        const slot = picture.slot + (offset < 0 ? -1 : 2)
        if (backend.beginPictureDrag(picture.id)) {
            backend.previewPictureDrag(slot)
            backend.commitPictureDrag()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 6

        Label {
            id: selectionHint
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: inspector.selectedPictureIds.length === 0
            text: qsTr("Select a Picture to inspect it.")
            wrapMode: Text.Wrap
            color: inspector.secondaryText
        }
        ColumnLayout {
            id: multiSelection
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
            WorkspaceButton {
                objectName: "bulkRemoveButton"
                text: qsTr("Remove %1 Pictures").arg(inspector.selectedPictureIds.length)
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
            contentWidth: Math.max(0, availableWidth - 8)
            contentHeight: detailsContent.implicitHeight
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

            ColumnLayout {
                id: detailsContent
                width: details.contentWidth
                height: implicitHeight
                spacing: 5

                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: Math.max(56, pictureSummary.implicitHeight + 16)
                    color: Qt.tint(theme.background, Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.09))
                    radius: Math.max(6, theme.radius)

                    RowLayout {
                        id: pictureSummary
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 10

                        Image {
                            objectName: "inspectedPictureImage"
                            Layout.preferredWidth: 60
                            Layout.preferredHeight: 34
                            source: inspector.picture ? inspector.picture.source : ""
                            sourceSize.width: Math.ceil(120 * Screen.devicePixelRatio)
                            sourceSize.height: Math.ceil(68 * Screen.devicePixelRatio)
                            asynchronous: true
                            autoTransform: true
                            fillMode: Image.PreserveAspectCrop
                            clip: true
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            Label {
                                objectName: "inspectedPictureName"
                                Layout.fillWidth: true
                                text: inspector.picture ? inspector.picture.name : ""
                                textFormat: Text.PlainText
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                            }
                            Label {
                                objectName: "inspectedVideoDuration"
                                Layout.fillWidth: true
                                visible: inspector.picture !== null && Boolean(inspector.picture.isVideo)
                                text: inspector.picture && inspector.picture.isVideo
                                    ? qsTr("Duration: %1").arg(inspector.formatTime(inspector.picture.durationUs)) : ""
                                color: inspector.secondaryText
                                font.family: "monospace"
                                font.pixelSize: 11
                                elide: Text.ElideRight
                            }
                            Label {
                                Layout.fillWidth: true
                                visible: inspector.timing !== null && inspector.timing.timed
                                text: inspector.timing && inspector.timing.timed
                                    ? qsTr("%1 – %2").arg(inspector.formatTime(inspector.timing.startUs))
                                    .arg(inspector.formatTime(inspector.timing.endUs)) : ""
                                color: inspector.secondaryText
                                font.family: "monospace"
                                font.pixelSize: 11
                                elide: Text.ElideRight
                            }
                        }
                    }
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
                    visible: inspector.picture !== null && !inspector.picture.isVideo
                    start: false
                    pictureId: inspector.picture ? inspector.picture.id : ""
                    timing: inspector.timing
                    canEditTiming: inspector.canEditTiming
                    formatTime: inspector.formatTime
                }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: 1
                    color: theme.colors.selection
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 2

                    WorkspaceButton {
                        objectName: "movePictureEarlier"
                        text: "↑ " + qsTr("Move earlier")
                        leftPadding: 5
                        rightPadding: 5
                        font.pixelSize: 12
                        enabled: inspector.canMovePicture && inspector.picture.slot > 0
                        onClicked: inspector.movePicture(-1)
                    }
                    WorkspaceButton {
                        objectName: "movePictureLater"
                        text: "↓ " + qsTr("Move later")
                        leftPadding: 5
                        rightPadding: 5
                        font.pixelSize: 12
                        enabled: inspector.canMovePicture && inspector.picture.slot + 1 < backend.pictures.length
                        onClicked: inspector.movePicture(1)
                    }
                    Item { Layout.fillWidth: true }
                }
            }
        }
    }
}
