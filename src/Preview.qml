import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: preview

    required property color secondaryText
    required property var formatTime

    readonly property real aspectRatio: 16 / 9
    readonly property real preferredMonitorHeight: width / aspectRatio
    readonly property int spacing: 7
    readonly property real controlsAndSpacingHeight: controls.implicitHeight + spacing
    readonly property real minimumAutomaticBodyHeight: controlsAndSpacingHeight + Math.min(72, preferredMonitorHeight)
    readonly property real minimumBodyHeight: controlsAndSpacingHeight + 40
    readonly property bool hasSoundtrack: backend.soundtrackDurationUs > 0

    implicitHeight: controlsAndSpacingHeight + preferredMonitorHeight

    Rectangle {
        objectName: "previewMonitor"
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(parent.width, Math.max(0, controls.y - preview.spacing) * preview.aspectRatio)
        height: width / preview.aspectRatio
        color: "black"
        radius: Math.max(6, theme.radius)

        Image {
            objectName: "previewPicture"
            anchors.fill: parent
            source: backend.previewPictureUrl
            sourceSize.width: Math.ceil(width * Screen.devicePixelRatio)
            sourceSize.height: Math.ceil(height * Screen.devicePixelRatio)
            fillMode: Image.PreserveAspectFit
            autoTransform: true
        }
    }

    RowLayout {
        id: controls
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        spacing: preview.spacing

        ToolButton {
            id: playButton
            objectName: "previewPlayButton"
            Layout.preferredWidth: 30
            Layout.preferredHeight: 32
            padding: 0
            enabled: preview.hasSoundtrack
            text: backend.previewPlaying ? "Ⅱ" : "▶"
            Accessible.name: backend.previewPlaying ? qsTr("Pause") : qsTr("Play")
            ToolTip.text: playButton.Accessible.name
            ToolTip.visible: hovered
            onClicked: backend.togglePreviewPlayback()
        }

        Label {
            text: preview.formatTime(backend.previewPositionUs, true)
            font.family: "monospace"
            font.pixelSize: 11
        }

        Slider {
            id: scrubber
            objectName: "previewScrubber"
            Layout.fillWidth: true
            Layout.minimumWidth: 24
            Layout.preferredHeight: 32
            padding: 0
            enabled: preview.hasSoundtrack
            Accessible.name: qsTr("Soundtrack scrubber")
            to: backend.soundtrackDurationUs
            value: backend.previewPositionUs
            stepSize: Math.max(1000, to / 100)
            onMoved: backend.seekPreview(Math.round(value))

            background: Rectangle {
                x: scrubber.leftPadding + scrubber.handle.width / 2
                y: scrubber.topPadding + (scrubber.availableHeight - height) / 2
                width: Math.max(0, scrubber.availableWidth - scrubber.handle.width)
                height: 4
                radius: 2
                color: theme.colors.selection

                Rectangle {
                    x: scrubber.mirrored ? parent.width - width : 0
                    width: scrubber.position * parent.width
                    height: parent.height
                    radius: parent.radius
                    color: theme.accent
                }

                Repeater {
                    model: backend.songSeams
                    Rectangle {
                        required property int index
                        required property double modelData
                        readonly property double fraction: modelData / scrubber.to
                        objectName: "previewSongSeam" + index
                        x: (scrubber.mirrored ? 1 - fraction : fraction) * parent.width - width / 2
                        y: (parent.height - height) / 2
                        width: 2
                        height: 10
                        color: theme.foreground
                    }
                }
            }

            handle: Rectangle {
                x: scrubber.leftPadding + scrubber.visualPosition * Math.max(0, scrubber.availableWidth - width)
                y: scrubber.topPadding + (scrubber.availableHeight - height) / 2
                width: 11
                height: 11
                radius: width / 2
                color: scrubber.enabled ? theme.accent : theme.colors.selection
                border.width: scrubber.visualFocus ? 1 : 0
                border.color: theme.foreground
            }
        }

        Label {
            text: preview.formatTime(backend.soundtrackDurationUs, true)
            color: preview.secondaryText
            font.family: "monospace"
            font.pixelSize: 11
        }
    }
}
