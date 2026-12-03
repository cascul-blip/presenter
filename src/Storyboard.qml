import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: board
    required property color panelColor
    required property color secondaryText
    required property var formatTime
    required property string selectedPictureId
    signal pictureSelected(string pictureId)

    property var cardItems: []
    property string insertionCard: ""
    property int insertionSide: 0

    function previewDrop(position) {
        const local = scroll.mapFromItem(null, position.x, position.y)
        if (!scroll.contains(local) || backend.draggedPictureId === "") {
            insertionCard = ""
            return false
        }

        let closest = null
        let distance = Infinity
        for (const card of cardItems) {
            if (!card || !card.visible)
                continue
            const point = card.mapFromItem(null, position.x, position.y)
            const dx = Math.max(-point.x, 0, point.x - card.width)
            const dy = Math.max(-point.y, 0, point.y - card.height)
            const nextDistance = dx * dx + dy * dy
            if (nextDistance < distance) {
                closest = card
                distance = nextDistance
            }
        }
        if (!closest)
            return false

        const right = closest.mapFromItem(null, position.x, position.y).x >= closest.width / 2
        const after = right !== board.LayoutMirroring.enabled
        insertionCard = closest.picture.id
        insertionSide = right ? 1 : -1
        backend.previewPictureDrag(closest.picture.slot + (after ? 1 : 0))
        return true
    }

    Shortcut {
        sequence: "Escape"
        enabled: backend.draggedPictureId !== ""
        onActivated: backend.cancelPictureDrag()
    }

    color: panelColor
    radius: theme.radius

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 20
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Storyboard")
                font.pixelSize: 20
                font.weight: Font.DemiBold
            }
            Button {
                objectName: "importPicturesButton"
                text: qsTr("Import Pictures")
                Material.roundedScale: theme.radius
                onClicked: backend.importPictures()
            }
        }

        Flickable {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentHeight: zones.height
            contentWidth: width
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}

            Column {
                id: zones
                width: scroll.width - 12
                spacing: 12

                Repeater {
                    model: backend.storyboard
                    delegate: Loader {
                        id: section
                        required property var modelData
                        width: zones.width

                        sourceComponent: modelData.kind === "seam" ? seam : zone

                        Component {
                            id: seam
                            RowLayout {
                                spacing: 12
                                Rectangle {
                                    Layout.preferredHeight: 1
                                    Layout.preferredWidth: 20
                                    color: theme.accent
                                }
                                Label {
                                    objectName: "songSeam" + section.modelData.index
                                    text: qsTr("Song Seam · %1").arg(board.formatTime(section.modelData.timeUs))
                                    color: board.secondaryText
                                }
                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 1
                                    color: theme.accent
                                }
                            }
                        }

                        Component {
                            id: zone
                            Rectangle {
                                property var zoneData: section.modelData
                                property bool hasPictures: zoneData.pictures.length > 0

                                objectName: zoneData.timed ? "storyboardZone" + zoneData.index : "unscheduledPictures"
                                color: Qt.tint(board.panelColor,
                                    Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.06))
                                radius: theme.radius
                                implicitHeight: group.implicitHeight + 20

                                ColumnLayout {
                                    id: group
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    anchors.margins: 10
                                    spacing: 10

                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        font.weight: Font.DemiBold
                                        text: {
                                            if (!zoneData.timed)
                                                return hasPictures ? qsTr("Unscheduled Pictures")
                                                                   : qsTr("No Pictures in this Project.")
                                            if (!hasPictures)
                                                return qsTr("Empty Zone · %1 – %2")
                                                    .arg(board.formatTime(zoneData.startUs))
                                                    .arg(board.formatTime(zoneData.endUs))
                                            return qsTr("Zone %1 · %2 – %3").arg(zoneData.index + 1)
                                                .arg(board.formatTime(zoneData.startUs))
                                                .arg(board.formatTime(zoneData.endUs))
                                        }
                                    }

                                    Label {
                                        visible: zoneData.timed && !hasPictures
                                        color: board.secondaryText
                                        text: qsTr("Black Screen")
                                    }

                                    Flow {
                                        id: cards
                                        Layout.fillWidth: true
                                        visible: hasPictures
                                        spacing: 10
                                        readonly property int columns: Math.max(1, Math.min(zoneData.pictures.length,
                                            Math.floor((width + spacing) / 122)))
                                        readonly property int cardWidth: Math.min(174,
                                            Math.floor((width + spacing) / columns - spacing))

                                        Repeater {
                                            model: zoneData.pictures
                                            onItemAdded: (index, item) => board.cardItems.push(item)
                                            onItemRemoved: (index, item) => {
                                                const registered = board.cardItems.indexOf(item)
                                                if (registered >= 0)
                                                    board.cardItems.splice(registered, 1)
                                            }
                                            delegate: PictureCard {
                                                required property var modelData
                                                width: cards.cardWidth
                                                picture: modelData
                                                panelColor: board.panelColor
                                                secondaryText: board.secondaryText
                                                formatTime: board.formatTime
                                                selected: board.selectedPictureId === picture.id
                                                insertionSide: board.insertionCard === picture.id
                                                               && backend.pictureInsertionSlot >= 0
                                                    ? board.insertionSide : 0
                                                onPictureSelected: pictureId => board.pictureSelected(pictureId)
                                                onDragMoved: position => board.previewDrop(position)
                                                onDragReleased: position => {
                                                    if (board.previewDrop(position))
                                                        backend.commitPictureDrag()
                                                    else
                                                        backend.cancelPictureDrag()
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
        }
    }
}
