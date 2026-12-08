import QtQuick
import QtQuick.Controls

Rectangle {
    id: card
    required property var picture
    required property real thumbnailHeight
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
    signal pictureDoubleClicked(string pictureId)
    signal dragMoved(point position, point origin)
    signal dragReleased(point position, point origin)

    readonly property var interval: backend.pictureDragPreview[picture.id] || picture
    readonly property bool hasTimingConflict: interval.conflicts.length > 0
    readonly property bool hasFixedTime: interval.hasFixedStart || interval.hasFixedEnd

    objectName: "pictureCard" + picture.slot
    height: thumbnailHeight + 52
    color: Qt.tint(panelColor, hasTimingConflict ? Qt.rgba(conflictColor.r, conflictColor.g, conflictColor.b, 0.10)
        : selected ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.15)
        : Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, hovered ? 0.09 : 0.045))
    opacity: dragged ? 0.45 : 1.0
    border.color: hasTimingConflict ? conflictColor : selected || pointer.activeFocus ? theme.accent
        : Qt.tint(panelColor, Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, hovered ? 0.3 : 0.14))
    border.width: selected || pointer.activeFocus ? 2 : 1
    radius: 8

    readonly property bool hovered: pointer.containsMouse || reuse.hovered || remove.hovered
    readonly property bool showActions: selected || hovered || reuse.activeFocus || remove.activeFocus

    Item {
        id: thumbnail
        objectName: "pictureThumbnail" + card.picture.slot
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: 4
        height: card.thumbnailHeight
        clip: true

        Rectangle {
            anchors.fill: parent
            color: theme.background
        }
        Image {
            anchors.fill: parent
            source: card.picture.source
            sourceSize.width: 512
            sourceSize.height: 288
            asynchronous: true
            autoTransform: true
            fillMode: Image.PreserveAspectCrop
        }

        Row {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.margins: 5
            spacing: 4

            Label {
                leftPadding: 5
                rightPadding: 5
                topPadding: 2
                bottomPadding: 2
                text: String(card.picture.slot + 1).padStart(2, "0")
                color: "white"
                font.family: "monospace"
                font.pixelSize: 10
                background: Rectangle {
                    color: "#cc141416"
                    radius: 4
                }
            }

            Label {
                objectName: "pictureVideoBadge" + card.picture.slot
                visible: Boolean(card.picture.isVideo)
                leftPadding: 5
                rightPadding: 5
                topPadding: 2
                bottomPadding: 2
                text: "🎞"
                Accessible.name: qsTr("Video Clip")
                color: "white"
                font.pixelSize: 10
                background: Rectangle {
                    color: "#cc141416"
                    radius: 4
                }
            }
        }

        Label {
            objectName: "pictureFixed" + card.picture.slot
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.margins: 5
            padding: 4
            visible: card.hasFixedTime
            text: "◆"
            Accessible.name: qsTr("Fixed Time")
            color: card.fixedColor
            font.pixelSize: 10
            background: Rectangle {
                color: "#e6141416"
                radius: 4
            }
        }
    }

    Label {
        id: caption
        objectName: "pictureName" + card.picture.slot
        anchors.top: thumbnail.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.topMargin: 6
        anchors.leftMargin: 9
        anchors.rightMargin: 9
        text: card.picture.name
        textFormat: Text.PlainText
        elide: Text.ElideRight
        font.pixelSize: 12
        font.weight: Font.DemiBold
    }

    Label {
        id: range
        objectName: "pictureTime" + card.picture.slot
        anchors.top: caption.bottom
        anchors.left: caption.left
        anchors.right: caption.right
        anchors.topMargin: 2
        text: card.hasTimingConflict ? qsTr("Timing Conflict") : card.interval.timed || card.hasFixedTime
            ? qsTr("%1 – %2")
                .arg(card.interval.timed || card.interval.hasFixedStart ? card.formatTime(card.interval.startUs) : "—")
                .arg(card.interval.timed || card.interval.hasFixedEnd ? card.formatTime(card.interval.endUs) : "—")
            : qsTr("Timing unavailable")
        color: card.hasTimingConflict ? card.conflictColor : card.secondaryText
        font.family: "monospace"
        font.pixelSize: 11
        elide: Text.ElideRight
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
        Accessible.description: range.text
        Accessible.onPressAction: card.pictureClicked(card.picture.id, Qt.NoModifier)
        ToolTip.text: card.picture.name
        ToolTip.visible: hoverEnabled && containsMouse && caption.truncated && !pressed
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
        onDoubleClicked: {
            if (!moved)
                card.pictureDoubleClicked(card.picture.id)
        }
        onCanceled: backend.cancelPictureDrag()
    }

    Rectangle {
        anchors.right: thumbnail.right
        anchors.bottom: thumbnail.bottom
        anchors.margins: 5
        width: actions.implicitWidth
        height: actions.implicitHeight
        radius: 5
        color: "#e6141416"
        opacity: card.showActions && backend.draggedPictureId === "" ? 1 : 0

        Row {
            id: actions

            WorkspaceButton {
                id: reuse
                objectName: "reusePicture" + card.picture.slot
                glyph: "+"
                text: qsTr("Reuse Picture")
                width: 25
                height: 26
                ink: "white"
                activeBackground: "#414146"
                onClicked: backend.reusePicture(card.picture.id)
            }
            WorkspaceButton {
                id: remove
                objectName: "removePicture" + card.picture.slot
                glyph: "×"
                text: qsTr("Remove Picture")
                width: 25
                height: 26
                ink: "white"
                activeBackground: "#414146"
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
