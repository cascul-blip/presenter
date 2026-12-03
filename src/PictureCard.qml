import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: card
    required property var picture
    required property color panelColor
    required property color secondaryText
    required property color conflictColor
    required property color fixedColor
    required property var formatTime
    required property bool selected
    required property bool dragged
    required property var startDrag
    property int insertionSide: 0
    signal pictureClicked(string pictureId, int modifiers)
    signal dragMoved(point position, point origin)
    signal dragReleased(point position, point origin)

    readonly property var interval: backend.pictureDragPreview[picture.id] || picture
    readonly property bool hasTimingConflict: interval.conflicts.length > 0
    readonly property bool hasFixedTime: interval.hasFixedStart || interval.hasFixedEnd

    objectName: "pictureCard" + picture.slot
    height: body.implicitHeight + 12
    color: panelColor
    opacity: dragged ? 0.45 : 1.0
    border.color: hasTimingConflict ? conflictColor : (selected ? theme.accent : "transparent")
    border.width: hasTimingConflict || selected ? 1 : 0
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
                    text: card.interval.timed || card.interval.hasFixedStart || card.interval.hasFixedEnd
                        ? qsTr("%1 – %2")
                            .arg(card.interval.timed || card.interval.hasFixedStart ? card.formatTime(card.interval.startUs) : "—")
                            .arg(card.interval.timed || card.interval.hasFixedEnd ? card.formatTime(card.interval.endUs) : "—")
                        : qsTr("Timing unavailable")
                    color: card.secondaryText
                    font.pixelSize: 12
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    // Reserve the line to keep the drop slots stable during the drag.
                    text: card.hasTimingConflict ? qsTr("Timing Conflict") : card.interval.timed ? qsTr("%1 duration")
                        .arg(card.formatTime(card.interval.endUs - card.interval.startUs)) : " "
                    color: card.hasTimingConflict ? card.conflictColor : card.secondaryText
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
                Accessible.onPressAction: card.pictureClicked(card.picture.id, Qt.NoModifier)
                ToolTip.text: range.text
                ToolTip.visible: hoverEnabled && containsMouse && range.truncated && !pressed
                Keys.onSpacePressed: card.pictureClicked(card.picture.id, Qt.NoModifier)
                Keys.onReturnPressed: card.pictureClicked(card.picture.id, Qt.NoModifier)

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
                    if (!moved && distance >= Qt.styleHints.startDragDistance)
                        moved = card.startDrag(card.picture.id)
                    if (moved)
                        card.dragMoved(mapToItem(null, mouse.x, mouse.y), mapToItem(null, pressPosition.x, pressPosition.y))
                }
                onReleased: mouse => {
                    if (moved)
                        card.dragReleased(mapToItem(null, mouse.x, mouse.y), mapToItem(null, pressPosition.x, pressPosition.y))
                }
                onClicked: mouse => {
                    if (!moved)
                        card.pictureClicked(card.picture.id, mouse.modifiers)
                }
                onCanceled: backend.cancelPictureDrag()
            }
        }

        RowLayout {
            Layout.fillWidth: true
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
            Label {
                objectName: "pictureFixed" + card.picture.slot
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                Layout.rightMargin: 4
                visible: card.hasFixedTime
                text: "Fixed"
                color: card.fixedColor
                font.pixelSize: 12
                horizontalAlignment: Text.AlignRight
                elide: Text.ElideRight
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
