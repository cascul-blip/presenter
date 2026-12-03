import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

RowLayout {
    id: control
    required property bool start
    required property string pictureId
    required property var timing
    required property bool canEditTiming
    required property var formatTime

    readonly property string title: start ? qsTr("Fixed Start") : qsTr("Fixed End")
    readonly property bool fixed: timing ? (start ? timing.hasFixedStart : timing.hasFixedEnd) : false
    readonly property string displayTime: timing && (timing.timed || fixed)
        ? String((start ? timing.startUs : timing.endUs) / 1000000) : ""

    spacing: 4

    CheckBox {
        objectName: control.start ? "fixedStartCheck" : "fixedEndCheck"
        text: control.title
        checked: control.fixed
        enabled: control.canEditTiming && control.timing !== null && (control.fixed || control.timing.timed)
        nextCheckState: function() {
            backend.toggleFixedTime(control.pictureId, control.start, !control.fixed)
            return control.fixed ? Qt.Checked : Qt.Unchecked
        }
    }
    TextField {
        property bool editingDraft: false

        objectName: control.start ? "fixedStartTime" : "fixedEndTime"
        Layout.fillWidth: true
        Layout.minimumWidth: 48
        text: control.displayTime
        enabled: control.canEditTiming && control.fixed
        Accessible.name: qsTr("%1 in seconds").arg(control.title)
        ToolTip.text: Accessible.name
        ToolTip.visible: hovered
        selectByMouse: true
        inputMethodHints: Qt.ImhFormattedNumbersOnly
        validator: RegularExpressionValidator { regularExpression: /-?(?:[0-9]+(?:\.[0-9]{0,6})?|\.[0-9]{1,6})/ }
        onTextEdited: editingDraft = true
        Keys.onPressed: event => {
            // TextField claims these shortcuts even after a value has been committed.
            if (editingDraft || event.key !== Qt.Key_Z)
                return
            if (event.modifiers === Qt.ControlModifier) {
                backend.undo()
                event.accepted = true
            } else if (event.modifiers === (Qt.ControlModifier | Qt.ShiftModifier)) {
                backend.redo()
                event.accepted = true
            }
        }
        onEditingFinished: {
            editingDraft = false
            const microseconds = Math.round(Number(text) * 1000000)
            if (acceptableInput && Number.isSafeInteger(microseconds) && text !== control.displayTime)
                backend.setFixedTime(control.pictureId, control.start, microseconds)
            text = Qt.binding(() => control.displayTime)
        }
    }
    Button {
        id: snap
        objectName: control.start ? "snapFixedStart" : "snapFixedEnd"
        text: qsTr("Snap")
        leftPadding: 10
        rightPadding: 10
        Accessible.name: control.start ? qsTr("Snap Fixed Start to Song Seam") : qsTr("Snap Fixed End to Song Seam")
        enabled: control.canEditTiming && control.pictureId !== "" && backend.songSeams.length > 0
        Material.roundedScale: theme.radius
        ToolTip.text: Accessible.name
        ToolTip.visible: hovered && !choices.visible
        onClicked: choices.open()

        Menu {
            id: choices
            objectName: control.start ? "snapFixedStartMenu" : "snapFixedEndMenu"
            y: snap.height
            Instantiator {
                model: backend.songSeams
                delegate: MenuItem {
                    required property var modelData
                    required property int index
                    objectName: (control.start ? "startSongSeam" : "endSongSeam") + index
                    text: control.formatTime(modelData)
                    onTriggered: backend.snapFixedTime(control.pictureId, control.start, modelData)
                }
                onObjectAdded: (index, object) => choices.insertItem(index, object)
                onObjectRemoved: (index, object) => choices.removeItem(object)
            }
        }
    }
}
