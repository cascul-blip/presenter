import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ColumnLayout {
    id: preview
    required property color secondaryText
    required property var formatTime
    required property real dockHeight
    // Leave room for the controls, Inspector, and Soundtrack in short windows.
    readonly property real monitorWidth: Math.min(width, 240, Math.max(176, (dockHeight - 320) * 16 / 9))
    readonly property bool hasSoundtrack: backend.soundtrackDurationUs > 0
    spacing: 6

    RowLayout {
        Layout.fillWidth: true
        Label {
            Layout.fillWidth: true
            text: qsTr("Preview")
            font.pixelSize: 16
            font.weight: Font.DemiBold
        }
        Label {
            objectName: "previewTime"
            text: qsTr("%1 / %2").arg(preview.formatTime(backend.previewPositionUs, true))
                                .arg(preview.formatTime(backend.soundtrackDurationUs, true))
            color: preview.secondaryText
        }
    }

    Rectangle {
        objectName: "previewMonitor"
        Layout.alignment: Qt.AlignHCenter
        Layout.preferredWidth: preview.monitorWidth
        Layout.preferredHeight: preview.monitorWidth * 9 / 16
        color: "black"
        radius: theme.radius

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
        Layout.fillWidth: true
        spacing: 6

        Button {
            objectName: "previewPlayButton"
            enabled: preview.hasSoundtrack
            text: backend.previewPlaying ? qsTr("Pause") : qsTr("Play")
            Material.roundedScale: theme.radius
            onClicked: backend.togglePreviewPlayback()
        }

        Slider {
            id: scrubber
            objectName: "previewScrubber"
            Layout.fillWidth: true
            enabled: preview.hasSoundtrack
            Accessible.name: qsTr("Soundtrack scrubber")
            to: backend.soundtrackDurationUs
            value: backend.previewPositionUs
            stepSize: Math.max(1000, to / 100)
            onMoved: backend.seekPreview(Math.round(value))

            background: Rectangle {
                x: scrubber.leftPadding + scrubber.handle.width / 2
                y: scrubber.topPadding + (scrubber.availableHeight - height) / 2
                width: scrubber.availableWidth - scrubber.handle.width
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
        }
    }
}
