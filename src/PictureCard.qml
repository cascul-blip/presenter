import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: card
    required property var picture
    required property color panelColor
    required property color secondaryText
    required property var formatTime
    required property bool selected
    property int insertionSide: 0
    signal pictureSelected(string pictureId)
    signal dragMoved(point position)
    signal dragReleased(point position)

    readonly property var interval: backend.pictureDragPreview[picture.id] || picture

    objectName: "pictureCard" + picture.slot
    height: body.implicitHeight + 12
    color: panelColor
    border.color: selected ? theme.accent : "transparent"
    radius: theme.radius

    ColumnLayout {
        id: body
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 6
        spacing: 4

        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: summary.implicitHeight

            ColumnLayout {
                id: summary
                anchors.left: parent.left
                anchors.right: parent.right
                spacing: 4

                Image {
                    Layout.fillWidth: true
                    Layout.preferredHeight: (card.width - 12) * 9 / 16
                    source: card.picture.source
                    sourceSize.width: 320
                    sourceSize.height: 180
                    asynchronous: true
                    autoTransform: true
                    fillMode: Image.PreserveAspectFit
                }
                Label {
                    objectName: "pictureName" + card.picture.slot
                    Layout.fillWidth: true
                    text: card.picture.name
                    font.weight: Font.DemiBold
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                }
                Label {
                    id: range
                    objectName: "pictureTime" + card.picture.slot
                    Layout.fillWidth: true
                    text: card.interval.timed
                        ? qsTr("%1 – %2").arg(card.formatTime(card.interval.startUs)).arg(card.formatTime(card.interval.endUs))
                        : qsTr("Timing unavailable")
                    color: card.secondaryText
                    font.pixelSize: 12
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    // Reserve the line to keep the drop slots stable during the drag.
                    text: card.interval.timed ? qsTr("%1 duration")
                        .arg(card.formatTime(card.interval.endUs - card.interval.startUs)) : " "
                    color: card.secondaryText
                    font.pixelSize: 12
                    elide: Text.ElideRight
                }
            }

            MouseArea {
                id: pointer
                objectName: "pictureDragHandle" + card.picture.slot
                anchors.fill: parent
                activeFocusOnTab: true
                preventStealing: true
                hoverEnabled: true
                cursorShape: moved && pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                Accessible.role: Accessible.Button
                Accessible.name: card.picture.name
                Accessible.onPressAction: card.pictureSelected(card.picture.id)
                ToolTip.text: range.text
                ToolTip.visible: hoverEnabled && containsMouse && range.truncated && !pressed
                Keys.onSpacePressed: card.pictureSelected(card.picture.id)
                Keys.onReturnPressed: card.pictureSelected(card.picture.id)

                property point pressPosition
                property bool moved: false

                onPressed: mouse => {
                    moved = false
                    pressPosition = Qt.point(mouse.x, mouse.y)
                    forceActiveFocus()
                }
                onPositionChanged: mouse => {
                    if (!pressed)
                        return
                    const distance = Math.hypot(mouse.x - pressPosition.x, mouse.y - pressPosition.y)
                    if (!moved && distance >= Qt.styleHints.startDragDistance) {
                        moved = backend.beginPictureDrag(card.picture.id)
                        if (moved)
                            card.pictureSelected(card.picture.id)
                    }
                    if (moved)
                        card.dragMoved(mapToItem(null, mouse.x, mouse.y))
                }
                onReleased: mouse => {
                    if (moved)
                        card.dragReleased(mapToItem(null, mouse.x, mouse.y))
                }
                onClicked: {
                    if (!moved)
                        card.pictureSelected(card.picture.id)
                }
                onCanceled: backend.cancelPictureDrag()
            }
        }

        RowLayout {
            spacing: 0

            ToolButton {
                id: reuse
                objectName: "reusePicture" + card.picture.slot
                Layout.preferredWidth: 34
                Layout.preferredHeight: 28
                text: "+"
                Accessible.name: qsTr("Reuse Picture")
                ToolTip.text: reuse.Accessible.name
                ToolTip.visible: hovered
                onClicked: backend.reusePicture(card.picture.id)
            }
            ToolButton {
                id: remove
                objectName: "removePicture" + card.picture.slot
                Layout.preferredWidth: 34
                Layout.preferredHeight: 28
                text: "×"
                Accessible.name: qsTr("Remove Picture")
                ToolTip.text: remove.Accessible.name
                ToolTip.visible: hovered
                onClicked: backend.removePicture(card.picture.id)
            }
        }
    }

    Rectangle {
        objectName: "pictureInsertion" + card.picture.slot
        visible: card.insertionSide !== 0
        x: card.insertionSide < 0 ? -6 : card.width + 3
        width: 3
        height: parent.height
        color: theme.accent
        radius: width / 2
    }
}
