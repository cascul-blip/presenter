import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: board
    required property color panelColor
    required property color secondaryText
    required property color conflictColor
    required property color fixedColor
    required property var formatTime
    required property var selectedPictureIds
    signal pictureClicked(string pictureId, int modifiers)
    signal selectionReplaced(string pictureId)
    signal backgroundClicked()

    readonly property var thumbnailSizes: [
        { name: "Small", label: qsTr("Small"), width: 122 },
        { name: "Medium", label: qsTr("Medium"), width: 164 },
        { name: "Large", label: qsTr("Large"), width: 240 }
    ]
    property int thumbnailSizeIndex: 1
    property var cardItems: []
    property var seamItems: []
    property string insertionCard: ""
    property int insertionSide: 0
    property int highlightedSeamIndex: -1
    property int highlightedEmptyZoneIndex: -1
    property point dragPointerPosition: Qt.point(0, 0)
    property point dragOriginPosition: Qt.point(0, 0)
    property var dragSourceCard: null
    property int autoScrollVelocity: 0

    function clearDropTarget() {
        insertionCard = ""
        highlightedSeamIndex = -1
        highlightedEmptyZoneIndex = -1
        autoScrollVelocity = 0
    }

    function startCardDrag(pictureId) {
        if (selectedPictureIds.indexOf(pictureId) >= 0)
            return backend.beginPictureDrag(selectedPictureIds)
        if (!backend.beginPictureDrag(pictureId))
            return false
        selectionReplaced(pictureId)
        return true
    }

    Connections {
        target: backend
        function onPictureDragChanged() {
            if (backend.draggedPictureId === "") {
                board.dragSourceCard = null
                board.clearDropTarget()
            }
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

    function updateAutoScroll(localY) {
        const edge = 48
        const maxScroll = Math.max(0, scroll.contentHeight - scroll.height)
        if (maxScroll <= 0) {
            autoScrollVelocity = 0
            return
        }
        if (localY >= 0 && localY < edge && scroll.contentY > 0)
            autoScrollVelocity = -Math.max(4, Math.round((edge - localY) / 3))
        else if (localY <= scroll.height && localY > scroll.height - edge && scroll.contentY < maxScroll)
            autoScrollVelocity = Math.max(4, Math.round((localY - (scroll.height - edge)) / 3))
        else
            autoScrollVelocity = 0
    }

    function previewDrop(position, origin, source) {
        const local = scroll.mapFromItem(null, position.x, position.y)
        if (!scroll.contains(local) || backend.draggedPictureId === "") {
            clearDropTarget()
            return false
        }

        dragPointerPosition = position
        dragOriginPosition = origin
        dragSourceCard = source
        updateAutoScroll(local.y)

        const draggedIds = backend.draggedPictureIds
        const isMultiDrag = draggedIds.length > 1
        const leadingCard = isMultiDrag
            ? cardItems.find(card => card && card.picture && card.picture.id === draggedIds[0])
            : source
        const leadingPicture = (leadingCard && leadingCard.picture) ? leadingCard.picture : source.picture
        const isFullyFlexible = !leadingPicture.hasFixedStart && !leadingPicture.hasFixedEnd
        const isFixedStart = leadingPicture.hasFixedStart
        const snapSingleFixed = !isMultiDrag && isFixedStart

        if ((isFullyFlexible || isFixedStart || isMultiDrag) && backend.soundtrackDurationUs > 0) {
            const targetSeam = seamAt(position)
            if (targetSeam)
                return previewSeamDrop(targetSeam, snapSingleFixed)

            const emptyZone = blackZoneAt(position)
            if (emptyZone) {
                insertionCard = ""
                highlightedSeamIndex = -1
                highlightedEmptyZoneIndex = emptyZone.zoneData.index
                if (snapSingleFixed)
                    previewFixedDragOnTarget(emptyZone, emptyZone.zoneData.slot, position, origin, source)
                else
                    backend.previewPictureDragWithFixedStart(emptyZone.zoneData.slot, emptyZone.zoneData.startUs)
                return true
            }

            const trailingSeam = trailingSeamAt(position)
            if (trailingSeam)
                return previewSeamDrop(trailingSeam, snapSingleFixed)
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
        const targetInSelection = draggedIds.indexOf(closest.picture.id) >= 0
        if (isFullyFlexible && backend.soundtrackDurationUs > 0
            && !after && closest.picture.hasFixedStart && !targetInSelection) {
            backend.previewFixedStartTransferDrag(closest.picture.slot)
            insertionCard = closest.picture.id
            insertionSide = board.LayoutMirroring.enabled ? 1 : -1
            return true
        }
        if (!isMultiDrag && isFixedStart && backend.soundtrackDurationUs > 0)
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

        GridLayout {
            id: header
            readonly property bool sizesFitInline: width >= heading.implicitWidth + importButton.implicitWidth
                + thumbnailControls.implicitWidth + 2 * columnSpacing

            Layout.fillWidth: true
            columns: sizesFitInline ? 3 : 2
            columnSpacing: 8

            Label {
                id: heading
                Layout.row: 0
                Layout.column: 0
                Layout.fillWidth: true
                text: qsTr("Storyboard")
                font.pixelSize: 20
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }

            ButtonGroup {
                id: thumbnailGroup
            }

            RowLayout {
                id: thumbnailControls
                Layout.row: header.sizesFitInline ? 0 : 1
                Layout.column: header.sizesFitInline ? 1 : 0
                Layout.columnSpan: header.sizesFitInline ? 1 : 2
                Layout.alignment: Qt.AlignRight
                Layout.minimumWidth: 0
                spacing: 4

                Repeater {
                    model: board.thumbnailSizes
                    delegate: Button {
                        required property int index
                        required property var modelData

                        objectName: "storyboardThumbnail" + modelData.name
                        Layout.minimumWidth: 0
                        text: modelData.label
                        checkable: true
                        checked: board.thumbnailSizeIndex === index
                        ButtonGroup.group: thumbnailGroup
                        Material.roundedScale: theme.radius
                        onClicked: board.thumbnailSizeIndex = index
                    }
                }
            }

            Button {
                id: importButton
                objectName: "importPicturesButton"
                Layout.row: 0
                Layout.column: header.sizesFitInline ? 2 : 1
                text: qsTr("Import Pictures")
                Material.roundedScale: theme.radius
                onClicked: backend.importPictures()
            }
        }

        Flickable {
            id: scroll
            objectName: "storyboardScroll"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentHeight: zones.height
            contentWidth: width
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}

            MouseArea {
                objectName: "storyboardBackground"
                z: -1
                width: scroll.width
                height: Math.max(scroll.height, zones.height)
                onClicked: {
                    board.forceActiveFocus()
                    board.backgroundClicked()
                }
            }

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
                                readonly property bool isDropTarget: !!seamData && seamData.index !== undefined
                                property bool dropHighlighted: isDropTarget
                                    && board.highlightedSeamIndex === seamData.index

                                objectName: isDropTarget ? "songSeamDrop" + seamData.index : ""
                                width: parent ? parent.width : 0
                                implicitHeight: Math.max(seamRow.implicitHeight + 12, 28)
                                radius: theme.radius
                                color: dropHighlighted
                                    ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.18)
                                    : "transparent"
                                border.color: theme.accent
                                border.width: dropHighlighted ? 1 : 0

                                Component.onCompleted: {
                                    if (isDropTarget)
                                        board.seamItems.push(seamRoot)
                                }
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
                                        id: leadingSeamLine
                                        Layout.preferredHeight: 1
                                        implicitWidth: 20
                                        color: theme.accent
                                    }
                                    Label {
                                        objectName: seamRoot.isDropTarget ? "songSeam" + seamRoot.seamData.index : "songOpening"
                                        Layout.maximumWidth: Math.max(0, seamRow.width - leadingSeamLine.implicitWidth
                                            - 2 * seamRow.spacing - trailingSeamLine.Layout.minimumWidth)
                                        text: seamRoot.seamData
                                            ? qsTr("%2 · %1").arg(board.formatTime(seamRoot.seamData.timeUs))
                                                .arg(seamRoot.seamData.name)
                                            : ""
                                        textFormat: Text.PlainText
                                        elide: Text.ElideMiddle
                                        color: board.secondaryText
                                    }
                                    Rectangle {
                                        id: trailingSeamLine
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 20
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
                                width: parent ? parent.width : 0
                                spacing: 10

                                Repeater {
                                    model: cards.flowData ? cards.flowData.pictures : []
                                    onItemAdded: (index, item) => board.cardItems.push(item)
                                    onItemRemoved: (index, item) => {
                                        const registered = board.cardItems.indexOf(item)
                                        if (registered >= 0)
                                            board.cardItems.splice(registered, 1)
                                    }
                                    delegate: PictureCard {
                                        id: card
                                        required property var modelData
                                        width: Math.min(cards.width, board.thumbnailSizes[board.thumbnailSizeIndex].width)
                                        picture: modelData
                                        panelColor: board.panelColor
                                        secondaryText: board.secondaryText
                                        conflictColor: board.conflictColor
                                        fixedColor: board.fixedColor
                                        formatTime: board.formatTime
                                        selected: board.selectedPictureIds.indexOf(picture.id) >= 0
                                        dragged: backend.draggedPictureIds.indexOf(picture.id) >= 0
                                        startDrag: board.startCardDrag
                                        insertionSide: board.insertionCard === picture.id
                                                       && backend.pictureInsertionSlot >= 0
                                            ? board.insertionSide : 0
                                        onPictureClicked: (pictureId, modifiers) => board.pictureClicked(pictureId, modifiers)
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
                                id: zoneRoot
                                property var zoneData: section.modelData
                                property bool hasPictures: zoneData.pictures.length > 0
                                property bool dropHighlighted: zoneData.timed && !hasPictures
                                    && board.highlightedEmptyZoneIndex === zoneData.index
                                property bool editingName: false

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
                                        visible: !zoneData.timed
                                        wrapMode: Text.Wrap
                                        font.weight: Font.DemiBold
                                        text: hasPictures ? qsTr("Unscheduled Pictures")
                                                          : qsTr("No Pictures in this Project.")
                                    }

                                    RowLayout {
                                        id: zoneHeader
                                        Layout.fillWidth: true
                                        visible: zoneData.timed
                                        spacing: 0

                                        readonly property string defaultZoneLabel: zoneRoot.hasPictures
                                            ? qsTr("Zone %1").arg(zoneData.defaultNumber)
                                            : qsTr("Empty Zone")
                                        readonly property string displayZoneName: zoneData.name && zoneData.name.length > 0
                                            ? zoneData.name
                                            : defaultZoneLabel

                                        function beginRename() {
                                            zoneNameField.text = zoneData.name ? zoneData.name : ""
                                            zoneRoot.editingName = true
                                            zoneNameField.forceActiveFocus()
                                            zoneNameField.selectAll()
                                        }

                                        function commitRename() {
                                            if (!zoneRoot.editingName)
                                                return
                                            zoneRoot.editingName = false
                                            backend.renameZone(zoneData.index, zoneNameField.text)
                                        }

                                        Label {
                                            id: zoneNameLabel
                                            objectName: zoneData.timed ? "zoneName" + zoneData.index : ""
                                            visible: !zoneRoot.editingName
                                            Layout.maximumWidth: Math.max(40, group.width - zoneTimeLabel.implicitWidth - 4)
                                            elide: Text.ElideRight
                                            font.weight: Font.DemiBold
                                            text: zoneHeader.displayZoneName
                                            textFormat: Text.PlainText

                                            MouseArea {
                                                objectName: zoneData.timed ? "zoneNameButton" + zoneData.index : ""
                                                anchors.fill: parent
                                                cursorShape: Qt.PointingHandCursor
                                                Accessible.role: Accessible.Button
                                                Accessible.name: zoneNameLabel.text
                                                Accessible.onPressAction: zoneHeader.beginRename()
                                                onClicked: zoneHeader.beginRename()
                                            }
                                        }

                                        TextField {
                                            id: zoneNameField
                                            objectName: zoneData.timed ? "zoneNameField" + zoneData.index : ""
                                            visible: zoneRoot.editingName
                                            Layout.fillWidth: true
                                            placeholderText: zoneHeader.defaultZoneLabel
                                            selectByMouse: true
                                            font.weight: Font.DemiBold
                                            topPadding: 2
                                            bottomPadding: 2
                                            onAccepted: {
                                                const targetBoard = board
                                                zoneHeader.commitRename()
                                                if (targetBoard)
                                                    targetBoard.forceActiveFocus()
                                            }
                                            onActiveFocusChanged: {
                                                if (!activeFocus)
                                                    zoneHeader.commitRename()
                                            }
                                            Keys.onEscapePressed: event => {
                                                zoneRoot.editingName = false
                                                board.forceActiveFocus()
                                                event.accepted = true
                                            }
                                        }

                                        Label {
                                            id: zoneTimeLabel
                                            objectName: zoneData.timed ? "zoneTime" + zoneData.index : ""
                                            font.weight: Font.DemiBold
                                            text: zoneData.timed
                                                ? qsTr(" · %1 – %2")
                                                    .arg(board.formatTime(zoneData.startUs))
                                                    .arg(board.formatTime(zoneData.endUs))
                                                : ""
                                        }

                                        Item {
                                            visible: !zoneRoot.editingName
                                            Layout.fillWidth: true
                                        }
                                    }

                                    Loader {
                                        readonly property var modelData: zoneData.openingSong
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: item ? item.implicitHeight : 0
                                        active: !!modelData
                                        visible: active
                                        sourceComponent: seam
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

    Timer {
        id: autoScrollTimer
        interval: 16
        repeat: true
        running: backend.draggedPictureId !== "" && board.autoScrollVelocity !== 0
        onTriggered: {
            const maxScroll = Math.max(0, scroll.contentHeight - scroll.height)
            const nextY = Math.max(0, Math.min(maxScroll, scroll.contentY + board.autoScrollVelocity))
            if (nextY !== scroll.contentY) {
                scroll.contentY = nextY
                if (board.dragSourceCard)
                    board.previewDrop(board.dragPointerPosition, board.dragOriginPosition, board.dragSourceCard)
            }
        }
    }

    Rectangle {
        id: multiDragBadge
        objectName: "multiDragBadge"
        visible: backend.draggedPictureIds.length > 1
        z: 10
        readonly property point localPos: board.mapFromItem(
            null, board.dragPointerPosition.x, board.dragPointerPosition.y)
        x: Math.max(8, Math.min(board.width - width - 8, localPos.x + 14))
        y: Math.max(8, Math.min(board.height - height - 8, localPos.y + 14))
        width: multiDragBadgeLabel.implicitWidth + 16
        height: multiDragBadgeLabel.implicitHeight + 8
        radius: theme.radius
        color: board.panelColor
        border.color: theme.accent
        border.width: 1

        Label {
            id: multiDragBadgeLabel
            objectName: "multiDragBadgeLabel"
            anchors.centerIn: parent
            font.weight: Font.DemiBold
            text: qsTr("%1 Pictures").arg(backend.draggedPictureIds.length)
        }
    }
}
