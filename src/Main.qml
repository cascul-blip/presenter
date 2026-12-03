import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: window
    width: 1080
    height: 720
    minimumWidth: 760
    minimumHeight: 540
    visible: true
    title: backend.projectFolder ? qsTr("%1 — Presenter").arg(backend.projectName) : "Presenter"
    color: theme.background
    property bool closingAfterExport: false

    onClosing: event => {
        if (backend.exportInProgress) {
            event.accepted = false
            closingAfterExport = true
            backend.cancelExport()
        }
    }
    Connections {
        target: backend
        function onExportChanged() {
            if (window.closingAfterExport && !backend.exportInProgress)
                window.close()
        }
    }

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.background: theme.background
    Material.foreground: theme.foreground
    Material.accent: theme.accent

    readonly property color panelColor: Qt.tint(theme.background,
        Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.055))
    readonly property color secondaryText: Qt.tint(theme.background,
        Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.75))

    Shortcut {
        sequence: "Ctrl+N"
        enabled: !help.opened
        onActivated: backend.newProject()
    }
    Shortcut {
        sequence: "Ctrl+O"
        enabled: !help.opened
        onActivated: backend.openProject()
    }
    Shortcut {
        sequence: "Ctrl+W"
        enabled: backend.projectFolder !== "" && !help.opened
        onActivated: backend.closeProject()
    }
    Shortcut {
        sequence: "Ctrl+Z"
        enabled: backend.canUndo && !help.opened
        onActivated: backend.undo()
    }
    Shortcut {
        sequence: "Ctrl+Shift+Z"
        enabled: backend.canRedo && !help.opened
        onActivated: backend.redo()
    }
    Shortcut {
        sequence: "Ctrl+Q"
        onActivated: window.close()
    }
    Shortcut {
        sequences: ["F1", "Ctrl+?"]
        onActivated: help.open()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        LayoutMirroring.enabled: translator.rightToLeft
        LayoutMirroring.childrenInherit: true

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: backend.projectFolder !== "" ? 1 : 0

            StartView {
                objectName: "startView"
                panelColor: window.panelColor
                secondaryText: window.secondaryText
            }
            Workspace {
                objectName: "workspace"
                panelColor: window.panelColor
                secondaryText: window.secondaryText
                shortcutsEnabled: !help.opened
            }
        }

        ExportStatus {
            Layout.fillWidth: true
            Layout.leftMargin: 24
            Layout.rightMargin: 24
            Layout.bottomMargin: 16
        }

        Label {
            Layout.fillWidth: true
            Layout.margins: 16
            visible: backend.errorMessage !== ""
            text: backend.errorMessage
            wrapMode: Text.Wrap
            color: theme.colors.red
        }
    }

    Dialog {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        width: Math.min(420, window.width - 48)
        title: qsTr("Keyboard Shortcuts")
        modal: true
        focus: true
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: window.panelColor
            border.color: theme.colors.selection
            radius: theme.radius
        }
        contentItem: GridLayout {
            columns: 2
            columnSpacing: 32
            rowSpacing: 12
            LayoutMirroring.enabled: translator.rightToLeft
            LayoutMirroring.childrenInherit: true
            Label { text: qsTr("New Project") }
            Label { text: "Ctrl+N" }
            Label { text: qsTr("Open Project") }
            Label { text: "Ctrl+O" }
            Label { text: qsTr("Close Project") }
            Label { text: "Ctrl+W" }
            Label { text: qsTr("Undo") }
            Label { text: "Ctrl+Z" }
            Label { text: qsTr("Redo") }
            Label { text: "Ctrl+Shift+Z" }
            Label { text: qsTr("Select All Pictures") }
            Label { text: "Ctrl+A" }
            Label { text: qsTr("Clear Selection") }
            Label { text: "Escape" }
            Label { text: qsTr("Remove Selected Pictures") }
            Label { text: "Delete / Backspace" }
            Label { text: qsTr("Quit") }
            Label { text: "Ctrl+Q" }
            Label { text: qsTr("Keyboard Shortcuts") }
            Label { text: "F1 / Ctrl+?" }
        }
        footer: DialogButtonBox {
            LayoutMirroring.enabled: translator.rightToLeft
            LayoutMirroring.childrenInherit: true
            // The single explicit action uses the same live catalog as the rest of the window.
            Button {
                text: qsTr("Close")
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
                Material.roundedScale: theme.radius
            }
        }
    }
}
