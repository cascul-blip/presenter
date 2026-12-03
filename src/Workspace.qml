import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: page
    required property color panelColor
    required property color secondaryText
    property bool shortcutsEnabled: true
    property var selectedPictureIds: []
    property string selectionAnchorId: ""
    readonly property color conflictColor: theme.light ? "#b42318" : "#ff7373"
    readonly property color fixedColor: theme.light ? "#15803d" : "#4ade80"
    readonly property bool editingText: {
        const focused = page.Window.activeFocusItem
        return focused !== null && focused.cursorPosition !== undefined && !focused.readOnly
    }

    function orderedPictureIds() {
        return backend.pictures.map(card => card.id)
    }

    function selectSingle(pictureId) {
        selectedPictureIds = pictureId ? [pictureId] : []
        selectionAnchorId = pictureId || ""
    }

    function toggleSelection(pictureId) {
        const next = selectedPictureIds.slice()
        const index = next.indexOf(pictureId)
        if (index >= 0)
            next.splice(index, 1)
        else
            next.push(pictureId)
        const order = orderedPictureIds()
        selectedPictureIds = order.filter(id => next.includes(id))
        selectionAnchorId = pictureId
    }

    function selectRange(pictureId) {
        const order = orderedPictureIds()
        const anchorIndex = order.indexOf(selectionAnchorId)
        const targetIndex = order.indexOf(pictureId)
        if (targetIndex < 0)
            return
        if (anchorIndex < 0) {
            selectSingle(pictureId)
            return
        }
        const from = Math.min(anchorIndex, targetIndex)
        const to = Math.max(anchorIndex, targetIndex)
        selectedPictureIds = order.slice(from, to + 1)
    }

    function handlePictureClicked(pictureId, modifiers) {
        if (modifiers & Qt.ShiftModifier)
            selectRange(pictureId)
        else if (modifiers & Qt.ControlModifier)
            toggleSelection(pictureId)
        else
            selectSingle(pictureId)
    }

    function selectAllPictures() {
        const order = orderedPictureIds()
        selectedPictureIds = order
        selectionAnchorId = order.length > 0 ? order[0] : ""
    }

    function clearSelection() {
        selectedPictureIds = []
        selectionAnchorId = ""
    }

    function pruneSelection() {
        const existing = new Set(orderedPictureIds())
        selectedPictureIds = selectedPictureIds.filter(id => existing.has(id))
        if (!existing.has(selectionAnchorId))
            selectionAnchorId = selectedPictureIds.length > 0 ? selectedPictureIds[0] : ""
    }

    function requestRemoveSelected() {
        if (selectedPictureIds.length === 0 || backend.draggedPictureIds.length > 0)
            return
        if (selectedPictureIds.length === 1) {
            const id = selectedPictureIds[0]
            clearSelection()
            backend.removePicture(id)
            return
        }
        bulkRemoveDialog.count = selectedPictureIds.length
        bulkRemoveDialog.open()
    }

    Connections {
        target: backend
        function onProjectChanged() { page.clearSelection() }
        function onTimelineChanged() { page.pruneSelection() }
    }

    Shortcut {
        sequence: "Ctrl+A"
        enabled: page.shortcutsEnabled && !bulkRemoveDialog.opened && !page.editingText
            && backend.draggedPictureIds.length === 0 && backend.pictures.length > 0
        onActivated: page.selectAllPictures()
    }
    Shortcut {
        sequence: "Escape"
        enabled: page.shortcutsEnabled && !bulkRemoveDialog.opened
            && backend.draggedPictureIds.length === 0 && page.selectedPictureIds.length > 0
        onActivated: page.clearSelection()
    }
    Shortcut {
        sequences: ["Delete", "Backspace"]
        enabled: page.shortcutsEnabled && !bulkRemoveDialog.opened && !page.editingText
            && backend.draggedPictureIds.length === 0 && page.selectedPictureIds.length > 0
        onActivated: page.requestRemoveSelected()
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
                fixedColor: page.fixedColor
                selectedPictureIds: page.selectedPictureIds
                onPictureClicked: (pictureId, modifiers) => { page.handlePictureClicked(pictureId, modifiers) }
                onSelectionReplaced: pictureId => { page.selectSingle(pictureId) }
                onBackgroundClicked: { page.clearSelection() }
            }

            ColumnLayout {
                id: dock
                Layout.minimumWidth: 360
                Layout.maximumWidth: 360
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
                    Layout.preferredHeight: page.selectedPictureIds.length === 1 ? 205
                        : (page.selectedPictureIds.length > 1 ? 140 : 110)
                    panelColor: page.panelColor
                    secondaryText: page.secondaryText
                    conflictColor: page.conflictColor
                    formatTime: page.formatTime
                    selectedPictureIds: page.selectedPictureIds
                    onRemoveSelectedRequested: page.requestRemoveSelected()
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

    Dialog {
        id: bulkRemoveDialog
        objectName: "bulkRemoveDialog"
        property int count: 0
        anchors.centerIn: Overlay.overlay
        width: Math.max(240, Math.min(400, page.width - 48))
        title: qsTr("Remove Pictures")
        modal: true
        focus: true
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: page.panelColor
            border.color: theme.colors.selection
            radius: theme.radius
        }
        contentItem: ColumnLayout {
            LayoutMirroring.enabled: translator.rightToLeft
            LayoutMirroring.childrenInherit: true
            Label {
                objectName: "bulkRemoveMessage"
                text: qsTr("You are about to remove %1 Pictures.").arg(bulkRemoveDialog.count)
            }
        }
        footer: DialogButtonBox {
            LayoutMirroring.enabled: translator.rightToLeft
            LayoutMirroring.childrenInherit: true
            Button {
                objectName: "cancelBulkRemove"
                text: qsTr("Cancel")
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
                Material.roundedScale: theme.radius
            }
            Button {
                objectName: "confirmBulkRemove"
                text: qsTr("Remove")
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
                Material.roundedScale: theme.radius
            }
        }
        onAccepted: {
            const ids = page.selectedPictureIds.slice()
            page.clearSelection()
            backend.removePictures(ids)
        }
    }
}
