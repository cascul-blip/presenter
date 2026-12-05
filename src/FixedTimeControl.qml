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
        ? control.formatTime(start ? timing.startUs : timing.endUs, true) : ""

    readonly property var timePattern: /([-−])?([0-9]+):([0-5][0-9])(?:\.([0-9]))?/

    function parseTime(input) {
        const match = control.timePattern.exec(input)
        if (!match || match[0] !== input)
            return null
        const negative = match[1] !== undefined
        const minutes = Number(match[2])
        const seconds = Number(match[3])
        const tenths = match[4] !== undefined ? Number(match[4]) : 0
        const microseconds = ((minutes * 60 + seconds) * 10 + tenths) * 100000
        if (!Number.isSafeInteger(microseconds))
            return null
        return negative ? -microseconds : microseconds
    }

    spacing: 5

    CheckBox {
        id: fixedCheck
        objectName: control.start ? "fixedStartCheck" : "fixedEndCheck"
        Layout.fillWidth: true
        Layout.minimumWidth: 65
        Layout.preferredHeight: 31
        text: control.title
        padding: 0
        verticalPadding: 0
        spacing: 5
        font.pixelSize: 12
        font.weight: Font.DemiBold
        checked: control.fixed
        enabled: control.canEditTiming && control.timing !== null && (control.fixed || control.timing.timed)
        nextCheckState: function() {
            backend.toggleFixedTime(control.pictureId, control.start, !control.fixed)
            return control.fixed ? Qt.Checked : Qt.Unchecked
        }

        indicator: Rectangle {
            x: fixedCheck.mirrored ? fixedCheck.width - width : 0
            anchors.verticalCenter: parent.verticalCenter
            implicitWidth: 14
            implicitHeight: 14
            radius: 3
            color: fixedCheck.checked ? theme.accent : theme.colors.selection
            opacity: fixedCheck.enabled ? 1 : 0.55
            border.width: 1
            border.color: fixedCheck.visualFocus ? theme.foreground : theme.colors.selection

            Label {
                anchors.centerIn: parent
                visible: fixedCheck.checked
                text: "✓"
                color: theme.accentForeground
                font.pixelSize: 11
                font.weight: Font.Bold
            }
        }
    }
    TextField {
        id: timeField
        property bool editingDraft: false

        function resetDraft() {
            editingDraft = false
            text = Qt.binding(() => control.displayTime)
        }

        objectName: control.start ? "fixedStartTime" : "fixedEndTime"
        Layout.minimumWidth: 64
        Layout.preferredWidth: Math.max(67, Math.ceil(Math.max(timeMetrics.advanceWidth,
            timeMetrics.boundingRect.width)) + leftPadding + rightPadding)
        Layout.preferredHeight: 28
        leftPadding: 4
        rightPadding: 4
        topPadding: 4
        bottomPadding: 4
        horizontalAlignment: TextInput.AlignHCenter
        font.family: "monospace"
        font.pixelSize: 12
        text: control.displayTime
        enabled: control.canEditTiming && control.fixed
        Accessible.name: qsTr("%1 (mm:ss.t)").arg(control.title)
        ToolTip.text: Accessible.name
        ToolTip.visible: hovered
        selectByMouse: true

        TextMetrics {
            id: timeMetrics
            font: timeField.font
            text: control.displayTime || "00:00.0"
        }

        background: Rectangle {
            color: Qt.tint(theme.background, Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.09))
            radius: Math.max(5, theme.radius)
            border.width: 1
            border.color: timeField.activeFocus ? theme.accent : theme.colors.selection
            opacity: timeField.enabled ? 1 : 0.55
        }
        validator: RegularExpressionValidator { regularExpression: control.timePattern }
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
            if (text !== control.displayTime) {
                const microseconds = control.parseTime(text)
                if (acceptableInput && microseconds !== null)
                    backend.setFixedTime(control.pictureId, control.start, microseconds)
            }
            resetDraft()
        }
        onActiveFocusChanged: {
            if (!activeFocus && !acceptableInput)
                resetDraft()
        }
    }
    Button {
        id: snap
        objectName: control.start ? "snapFixedStart" : "snapFixedEnd"
        Layout.preferredWidth: implicitContentWidth + leftPadding + rightPadding
        Layout.preferredHeight: 31
        text: qsTr("Snap")
        flat: true
        leftPadding: 4
        rightPadding: 4
        font.pixelSize: 12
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
