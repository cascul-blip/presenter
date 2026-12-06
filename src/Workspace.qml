import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: page
    required property color panelColor
    required property color secondaryText
    property bool shortcutsEnabled: true
    property bool rightPaneVisible: true
    property var selectedPictureIds: []
    property string selectionAnchorId: ""
    readonly property color conflictColor: theme.light ? "#b42318" : "#ff7373"
    readonly property color fixedColor: theme.light ? "#15803d" : "#4ade80"
    readonly property color outlineColor: Qt.tint(panelColor,
        Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.14))
    readonly property bool compact: height < 650
    readonly property bool hasTimingConflict: backend.pictures.some(picture => picture.conflicts.length > 0)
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
        else {
            selectSingle(pictureId)
            const picture = backend.pictures.find(card => card.id === pictureId)
            if (picture && picture.timed && picture.startUs < picture.endUs
                && picture.conflicts.length === 0 && !backend.previewPlaying)
                backend.seekPreview(picture.startUs)
        }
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

    function openPicturePopup(pictureId) {
        const picture = backend.pictures.find(card => card.id === pictureId)
        if (!picture || !picture.source)
            return
        picturePopup.pictureSource = picture.source
        picturePopup.pictureName = picture.name
        picturePopup.open()
    }

    Connections {
        target: backend
        function onProjectChanged() {
            picturePopup.close()
            page.clearSelection()
        }
        function onTimelineChanged() { page.pruneSelection() }
    }

    Shortcut {
        sequence: "Ctrl+A"
        enabled: page.shortcutsEnabled && !bulkRemoveDialog.opened && !picturePopup.opened && !page.editingText
            && backend.draggedPictureIds.length === 0 && backend.pictures.length > 0
        onActivated: page.selectAllPictures()
    }
    Shortcut {
        sequence: "Escape"
        enabled: page.shortcutsEnabled && !bulkRemoveDialog.opened && !picturePopup.opened
            && backend.draggedPictureIds.length === 0 && page.selectedPictureIds.length > 0
        onActivated: page.clearSelection()
    }
    Shortcut {
        sequences: ["Delete", "Backspace"]
        enabled: page.shortcutsEnabled && !bulkRemoveDialog.opened && !picturePopup.opened && !page.editingText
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
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: page.compact ? 52 : 64
            color: page.panelColor

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: page.outlineColor
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: page.compact ? 12 : 20
                anchors.rightMargin: anchors.leftMargin
                spacing: 8

                WorkspaceButton {
                    objectName: "closeProjectButton"
                    text: qsTr("Close Project")
                    glyph: mirrored ? "→" : "←"
                    onClicked: backend.closeProject()
                }
                Image {
                    Layout.preferredWidth: 27
                    Layout.preferredHeight: 27
                    source: "qrc:/presenter.svg"
                    sourceSize.width: 54
                    sourceSize.height: 54
                }
                Label {
                    text: "Presenter"
                    font.pixelSize: 15
                    font.weight: Font.Bold
                }
                Rectangle {
                    Layout.leftMargin: 4
                    Layout.rightMargin: 4
                    Layout.preferredWidth: 1
                    Layout.preferredHeight: 20
                    color: page.outlineColor
                }
                Label {
                    Layout.fillWidth: true
                    text: backend.projectName
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                }
                WorkspaceButton {
                    objectName: "undoButton"
                    text: qsTr("Undo")
                    glyph: mirrored ? "↷" : "↶"
                    enabled: backend.canUndo
                    onClicked: backend.undo()
                }
                WorkspaceButton {
                    objectName: "redoButton"
                    text: qsTr("Redo")
                    glyph: mirrored ? "↶" : "↷"
                    enabled: backend.canRedo
                    onClicked: backend.redo()
                }
                WorkspaceButton {
                    objectName: "rightPaneToggle"
                    text: page.rightPaneVisible ? qsTr("Hide Right Pane") : qsTr("Show Right Pane")
                    glyph: "◫"
                    onClicked: page.rightPaneVisible = !page.rightPaneVisible
                }
                WorkspaceButton {
                    objectName: "exportButton"
                    text: qsTr("Export Video")
                    primary: true
                    enabled: backend.exportReady && !backend.choosingExportDestination && !backend.exportInProgress
                    onClicked: backend.startExport()
                }
            }
        }

        Label {
            Layout.fillWidth: true
            visible: page.hasTimingConflict
            text: qsTr("Resolve the Timing Conflict to export.")
            color: page.conflictColor
            leftPadding: 20
            rightPadding: 20
            topPadding: 7
            bottomPadding: 7
            wrapMode: Text.Wrap
            font.pixelSize: 12
            font.weight: Font.DemiBold
            background: Rectangle {
                color: Qt.tint(page.panelColor,
                    Qt.rgba(page.conflictColor.r, page.conflictColor.g, page.conflictColor.b, 0.14))
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: page.compact ? 10 : 16
            spacing: page.compact ? 8 : 14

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
                onPictureDoubleClicked: pictureId => { page.openPicturePopup(pictureId) }
                onSelectionReplaced: pictureId => { page.selectSingle(pictureId) }
                onBackgroundClicked: { page.clearSelection() }
            }

            RightPane {
                objectName: "rightPane"
                Layout.preferredWidth: Math.max(248, Math.min(390, Math.round(page.width * 0.28)))
                Layout.fillHeight: true
                visible: page.rightPaneVisible
                panelColor: page.panelColor
                secondaryText: page.secondaryText
                conflictColor: page.conflictColor
                formatTime: page.formatTime
                selectedPictureIds: page.selectedPictureIds
                onRemoveSelectedRequested: page.requestRemoveSelected()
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

    Popup {
        id: picturePopup
        objectName: "picturePopup"
        property url pictureSource: ""
        property string pictureName: ""
        anchors.centerIn: Overlay.overlay
        width: Math.round((Overlay.overlay ? Overlay.overlay.width : page.width) * 2 / 3)
        height: Math.round((Overlay.overlay ? Overlay.overlay.height : page.height) * 2 / 3)
        modal: true
        focus: true
        padding: 12
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        Material.roundedScale: theme.radius
        Overlay.modal: Rectangle {
            color: Qt.rgba(0, 0, 0, 0.55)
        }
        background: Rectangle {
            color: theme.background
            border.color: page.outlineColor
            border.width: 1
            radius: theme.radius
        }
        contentItem: Image {
            objectName: "picturePopupImage"
            source: picturePopup.pictureSource
            asynchronous: true
            autoTransform: true
            fillMode: Image.PreserveAspectFit
            Accessible.role: Accessible.Graphic
            Accessible.name: picturePopup.pictureName
        }
    }
}
