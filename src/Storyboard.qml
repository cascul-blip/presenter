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
    property var seamItems: []
    property string insertionCard: ""
    property int insertionSide: 0
    property int highlightedSeamIndex: -1
    property int highlightedEmptyZoneIndex: -1

    function clearDropTarget() {
        insertionCard = ""
        highlightedSeamIndex = -1
        highlightedEmptyZoneIndex = -1
    }

    Connections {
        target: backend
        function onPictureDragChanged() {
            if (backend.draggedPictureId === "")
                board.clearDropTarget()
        }
    }

    function timePerPixel(entry, duration) {
        return duration > 0 ? duration / entry.width : backend.soundtrackDurationUs / scroll.width
    }

    function timeAt(entry, data, position) {
        const localX = entry.mapFromItem(null, position.x, position.y).x
        const x = board.LayoutMirroring.enabled ? entry.width - localX : localX
        return data.startUs + Math.max(0, Math.min(entry.width, x)) *
            timePerPixel(entry, data.endUs - data.startUs)
    }

    function seamAt(position) {
        for (const seamItem of seamItems) {
            if (!seamItem || !seamItem.seamData || !seamItem.visible)
                continue
            if (seamItem.contains(seamItem.mapFromItem(null, position.x, position.y)))
                return seamItem
        }
        return null
    }

    function previewSeamDrop(targetSeam, isFixedStart) {
        insertionCard = ""
        highlightedEmptyZoneIndex = -1
        highlightedSeamIndex = targetSeam.seamData.index
        if (isFixedStart)
            backend.previewFixedPictureDrag(targetSeam.seamData.slot, targetSeam.seamData.timeUs, 0)
        else
            backend.previewPictureDragWithFixedStart(targetSeam.seamData.slot, targetSeam.seamData.timeUs)
        return true
    }

    function previewFixedDragOnTarget(timeTarget, slot, position, origin, source) {
        const start = source.picture.startUs
        let rate = timePerPixel(source, source.picture.timed ? source.picture.endUs - start : 0)
        const direction = board.LayoutMirroring.enabled ? -1 : 1
        let proposal = start + (position.x - origin.x) * direction * rate
        if (source.picture.timed) {
            const grabbedTime = timeAt(source, source.picture, origin) - start
            const data = timeTarget.zoneData || timeTarget.picture
            proposal = timeAt(timeTarget, data, position) - grabbedTime
            rate = timePerPixel(timeTarget, data.endUs - data.startUs)
        }
        backend.previewFixedPictureDrag(slot, Math.round(proposal), Math.round(rate * 8))
    }

    function trailingSeamAt(position) {
        let lastSeam = null
        let lastSeamBottom = -Infinity
        for (const seamItem of seamItems) {
            if (!seamItem || !seamItem.seamData || !seamItem.visible)
                continue
            const bottom = seamItem.mapToItem(zones, 0, seamItem.height).y
            if (bottom >= lastSeamBottom) {
                lastSeamBottom = bottom
                lastSeam = seamItem
            }
        }
        if (!lastSeam)
            return null
        const pointerY = zones.mapFromItem(null, position.x, position.y).y
        if (pointerY < lastSeamBottom)
            return null
        for (const card of cardItems) {
            if (!card || !card.visible)
                continue
            if (card.mapToItem(zones, 0, card.height).y > lastSeamBottom + 1)
                return null
        }
        for (let i = 0; i < sections.count; ++i) {
            const section = sections.itemAt(i)
            const z = section ? section.item : null
            if (z && z.zoneData && z.zoneData.timed && !z.hasPictures && z.visible) {
                const topInZ = lastSeam.mapToItem(z, 0, 0).y
                const insideZ = topInZ >= 0 && topInZ < z.height
                if (!insideZ && z.mapToItem(zones, 0, z.height).y > lastSeamBottom + 1)
                    return null
            }
        }
        return lastSeam
    }

    function previewDrop(position, origin, source) {
        const local = scroll.mapFromItem(null, position.x, position.y)
        if (!scroll.contains(local) || backend.draggedPictureId === "") {
            clearDropTarget()
            return false
        }

        const isFullyFlexible = !source.picture.hasFixedStart && !source.picture.hasFixedEnd
        const isFixedStart = source.picture.hasFixedStart

        if ((isFullyFlexible || isFixedStart) && backend.soundtrackDurationUs > 0) {
            const targetSeam = seamAt(position)
            if (targetSeam)
                return previewSeamDrop(targetSeam, isFixedStart)

            const emptyZone = blackZoneAt(position)
            if (emptyZone) {
                insertionCard = ""
                highlightedSeamIndex = -1
                highlightedEmptyZoneIndex = emptyZone.zoneData.index
                if (isFullyFlexible)
                    backend.previewPictureDragWithFixedStart(emptyZone.zoneData.slot, emptyZone.zoneData.startUs)
                else
                    previewFixedDragOnTarget(emptyZone, emptyZone.zoneData.slot, position, origin, source)
                return true
            }

            const trailingSeam = trailingSeamAt(position)
            if (trailingSeam)
                return previewSeamDrop(trailingSeam, isFixedStart)
        }

        highlightedSeamIndex = -1
        highlightedEmptyZoneIndex = -1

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
        if (isFullyFlexible && backend.soundtrackDurationUs > 0
            && !after && closest.picture.hasFixedStart && closest.picture.id !== source.picture.id) {
            backend.previewFixedStartTransferDrag(closest.picture.slot)
            insertionCard = closest.picture.id
            insertionSide = board.LayoutMirroring.enabled ? 1 : -1
            return true
        }
        if (isFixedStart && backend.soundtrackDurationUs > 0)
            previewFixedDragOnTarget(closest, slot, position, origin, source)
        else
            backend.previewPictureDrag(slot)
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
                            Rectangle {
                                id: seamRoot
                                readonly property var seamData: parent ? parent.modelData : null
                                property bool dropHighlighted: seamData !== null
                                    && board.highlightedSeamIndex === seamData.index

                                objectName: seamData ? "songSeamDrop" + seamData.index : "songSeamDrop"
                                width: parent ? parent.width : 0
                                implicitHeight: Math.max(seamRow.implicitHeight + 12, 28)
                                radius: theme.radius
                                color: dropHighlighted
                                    ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.18)
                                    : "transparent"
                                border.color: theme.accent
                                border.width: dropHighlighted ? 1 : 0

                                Component.onCompleted: board.seamItems.push(seamRoot)
                                Component.onDestruction: {
                                    const registered = board.seamItems.indexOf(seamRoot)
                                    if (registered >= 0)
                                        board.seamItems.splice(registered, 1)
                                }

                                RowLayout {
                                    id: seamRow
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.leftMargin: 6
                                    anchors.rightMargin: 6
                                    spacing: 12
                                    Rectangle {
                                        Layout.preferredHeight: 1
                                        Layout.preferredWidth: 20
                                        color: theme.accent
                                    }
                                    Label {
                                        objectName: seamRoot.seamData ? "songSeam" + seamRoot.seamData.index : "songSeam"
                                        text: seamRoot.seamData
                                            ? qsTr("Song Seam · %1").arg(board.formatTime(seamRoot.seamData.timeUs))
                                            : ""
                                        color: board.secondaryText
                                    }
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 1
                                        color: theme.accent
                                    }
                                }
                            }
                        }

                        Component {
                            id: pictureFlow
                            Flow {
                                id: cards
                                readonly property var flowData: parent ? parent.modelData : null
                                readonly property var flowPictures: flowData ? flowData.pictures : []
                                width: parent ? parent.width : 0
                                spacing: 10
                                readonly property int columns: Math.max(1, Math.min(flowPictures.length,
                                    Math.floor((width + spacing) / 122)))
                                readonly property int cardWidth: Math.max(1, Math.min(174,
                                    Math.floor((width + spacing) / columns - spacing)))

                                Repeater {
                                    model: cards.flowPictures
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
                                        Component.onDestruction: {
                                            const registered = board.cardItems.indexOf(card)
                                            if (registered >= 0)
                                                board.cardItems.splice(registered, 1)
                                        }
                                    }
                                }
                            }
                        }

                        Component {
                            id: zone
                            Rectangle {
                                property var zoneData: section.modelData
                                property bool hasPictures: zoneData.pictures.length > 0
                                property bool dropHighlighted: zoneData.timed && !hasPictures
                                    && board.highlightedEmptyZoneIndex === zoneData.index

                                objectName: zoneData.timed ? "storyboardZone" + zoneData.index : "unscheduledPictures"
                                color: Qt.tint(board.panelColor,
                                    Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.06))
                                border.color: theme.accent
                                border.width: dropHighlighted ? 2 : 0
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

                                    Repeater {
                                        model: zoneData.segments
                                        delegate: Loader {
                                            required property var modelData
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: item ? item.implicitHeight : 0
                                            sourceComponent: modelData.kind === "seam" ? seam : pictureFlow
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
