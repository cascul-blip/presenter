import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: board
    required property color panelColor
    required property color secondaryText
    required property color conflictColor
    required property var formatTime
    required property string selectedPictureId
    signal pictureSelected(string pictureId)

    property var cardItems: []
    property string insertionCard: ""
    property int insertionSide: 0

    function timePerPixel(entry, duration) {
        return duration > 0 ? duration / entry.width : backend.soundtrackDurationUs / scroll.width
    }

    function timeAt(entry, data, position) {
        const localX = entry.mapFromItem(null, position.x, position.y).x
        const x = board.LayoutMirroring.enabled ? entry.width - localX : localX
        return data.startUs + Math.max(0, Math.min(entry.width, x)) *
            timePerPixel(entry, data.endUs - data.startUs)
    }

    function previewDrop(position, origin, source) {
        const local = scroll.mapFromItem(null, position.x, position.y)
        if (!scroll.contains(local) || backend.draggedPictureId === "") {
            insertionCard = ""
            return false
        }

        let closest = null
        let distance = Infinity
        for (const card of cardItems) {
            if (!card || !card.picture || !card.visible)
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
        const slot = closest.picture.slot + (after ? 1 : 0)
        if (source.picture.hasFixedStart && backend.soundtrackDurationUs > 0) {
            const start = source.picture.startUs
            let rate = timePerPixel(source, source.picture.timed ? source.picture.endUs - start : 0)
            const direction = board.LayoutMirroring.enabled ? -1 : 1
            let proposal = start + (position.x - origin.x) * direction * rate
            if (source.picture.timed) {
                const grabbedTime = timeAt(source, source.picture, origin) - start
                const timeTarget = blackZoneAt(position) || closest
                const data = timeTarget.zoneData || timeTarget.picture
                proposal = timeAt(timeTarget, data, position) - grabbedTime
                rate = timePerPixel(timeTarget, data.endUs - data.startUs)
            }
            backend.previewFixedPictureDrag(slot, Math.round(proposal), Math.round(rate * 8))
        } else {
            backend.previewPictureDrag(slot)
        }
        const actual = backend.pictureInsertionSlot
        const marker = actual === slot ? closest :
            cardItems.find(card => card && card.picture && card.picture.slot === actual)
            || cardItems.find(card => card && card.picture && card.picture.slot === actual - 1)
        const markerAfter = marker && actual > marker.picture.slot
        insertionCard = marker ? marker.picture.id : ""
        insertionSide = markerAfter !== board.LayoutMirroring.enabled ? 1 : -1
        return true
    }

    function blackZoneAt(position) {
        for (let i = 0; i < sections.count; ++i) {
            const section = sections.itemAt(i)
            const zone = section ? section.item : null
            if (zone && zone.zoneData && zone.zoneData.timed && !zone.hasPictures
                && zone.contains(zone.mapFromItem(null, position.x, position.y)))
                return zone
        }
        return null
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
                    id: sections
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

                                    Rectangle {
                                        objectName: "blackZone" + zoneData.index
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: blackLabel.implicitHeight + 12
                                        visible: zoneData.timed && !hasPictures
                                        color: "black"
                                        radius: theme.radius
                                        Label {
                                            id: blackLabel
                                            anchors.centerIn: parent
                                            color: "white"
                                            text: qsTr("Black Screen")
                                        }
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
                                                id: card
                                                required property var modelData
                                                width: cards.cardWidth
                                                picture: modelData
                                                panelColor: board.panelColor
                                                secondaryText: board.secondaryText
                                                conflictColor: board.conflictColor
                                                formatTime: board.formatTime
                                                selected: board.selectedPictureId === picture.id
                                                insertionSide: board.insertionCard === picture.id
                                                               && backend.pictureInsertionSlot >= 0
                                                    ? board.insertionSide : 0
                                                onPictureSelected: pictureId => board.pictureSelected(pictureId)
                                                onDragMoved: (position, origin) => board.previewDrop(position, origin, card)
                                                onDragReleased: (position, origin) => {
                                                    if (board.previewDrop(position, origin, card))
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
