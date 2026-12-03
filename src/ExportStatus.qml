import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

RowLayout {
    visible: backend.exportInProgress || backend.exportMessage !== ""
    spacing: 16

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 4

        Label {
            objectName: "exportStatusText"
            Layout.fillWidth: true
            text: {
                if (backend.exportCancelling)
                    return qsTr("Canceling export…")
                if (!backend.exportInProgress)
                    return backend.exportMessage
                if (backend.exportProgress === 0)
                    return qsTr("Preparing export…")
                return qsTr("Exporting video… %1%").arg(Math.floor(backend.exportProgress * 100))
            }
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: backend.exportError ? theme.colors.red : theme.foreground
        }

        ProgressBar {
            objectName: "exportProgressBar"
            Layout.fillWidth: true
            visible: backend.exportInProgress
            value: backend.exportProgress
            indeterminate: backend.exportProgress === 0
            Accessible.name: qsTr("Export progress")
        }
    }

    Button {
        objectName: "cancelExportButton"
        visible: backend.exportInProgress
        enabled: !backend.exportCancelling
        text: qsTr("Cancel")
        Material.roundedScale: theme.radius
        onClicked: backend.cancelExport()
    }
    Button {
        visible: !backend.exportInProgress
        text: qsTr("Dismiss")
        Material.roundedScale: theme.radius
        onClicked: backend.dismissExportMessage()
    }
}
