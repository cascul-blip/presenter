import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ScrollView {
    id: pane

    required property color panelColor
    required property color secondaryText
    required property color conflictColor
    required property var formatTime
    required property var selectedPictureIds
    signal removeSelectedRequested()

    readonly property real surplus: Math.max(0, availableHeight - 2 * sections.spacing
        - soundtrackSection.headerHeight - previewSection.reservedHeight - inspectorSection.reservedHeight)
    readonly property real previewGrowth: Math.min(previewSection.availableGrowth,
        Math.max(pane.availableHeight < 520 ? 0 : surplus / 2, surplus - inspectorSection.availableGrowth))

    clip: true
    contentWidth: availableWidth
    contentHeight: sections.height
    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
    ScrollBar.vertical.policy: pane.contentHeight > pane.availableHeight ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff

    ColumnLayout {
        id: sections
        readonly property real scrollBarWidth: pane.ScrollBar.vertical ? pane.ScrollBar.vertical.implicitWidth : 0
        width: Math.max(0, pane.availableWidth - scrollBarWidth)
        x: pane.mirrored ? scrollBarWidth : 0
        height: implicitHeight
        spacing: pane.availableHeight < 520 ? 8 : 12

        PaneSection {
            id: previewSection
            objectName: "previewSection"
            Layout.fillWidth: true
            title: qsTr("Preview")
            summaryObjectName: "previewTime"
            summaryOnlyWhenMinimized: true
            panelColor: pane.panelColor
            secondaryText: pane.secondaryText
            summary: qsTr("%1 / %2").arg(pane.formatTime(backend.previewPositionUs, true))
                                   .arg(pane.formatTime(backend.soundtrackDurationUs, true))
            preferredBodyHeight: preview.implicitHeight
            minimumAutomaticBodyHeight: preview.minimumAutomaticBodyHeight
            minimumBodyHeight: preview.minimumBodyHeight
            allocatedGrowth: pane.previewGrowth
            maximumHeight: pane.availableHeight

            Preview {
                id: preview
                anchors.fill: parent
                secondaryText: pane.secondaryText
                formatTime: pane.formatTime
            }
        }

        PaneSection {
            id: inspectorSection
            objectName: "inspectorSection"
            Layout.fillWidth: true
            title: qsTr("Picture Inspector")
            panelColor: pane.panelColor
            secondaryText: pane.secondaryText
            summary: inspector.picture
                ? qsTr("%1 / %2").arg(String(inspector.picture.slot + 1).padStart(2, "0")).arg(backend.pictures.length)
                : ""
            preferredBodyHeight: inspector.implicitHeight
            minimumAutomaticBodyHeight: inspector.minimumAutomaticBodyHeight
            minimumBodyHeight: 72
            allocatedGrowth: pane.surplus - pane.previewGrowth
            maximumHeight: pane.availableHeight
            border.color: inspector.hasTimingConflicts ? pane.conflictColor : theme.colors.selection

            PictureInspector {
                id: inspector
                anchors.fill: parent
                secondaryText: pane.secondaryText
                conflictColor: pane.conflictColor
                formatTime: pane.formatTime
                selectedPictureIds: pane.selectedPictureIds
                onRemoveSelectedRequested: pane.removeSelectedRequested()
            }
        }

        PaneSection {
            id: soundtrackSection
            objectName: "soundtrackSection"
            Layout.fillWidth: true
            title: qsTr("Soundtrack")
            panelColor: pane.panelColor
            secondaryText: pane.secondaryText
            summary: qsTr("%1 total").arg(pane.formatTime(backend.soundtrackDurationUs))
            preferredBodyHeight: soundtrack.implicitHeight
            minimumBodyHeight: soundtrack.minimumBodyHeight
            maximumHeight: pane.availableHeight

            Soundtrack {
                id: soundtrack
                anchors.fill: parent
                secondaryText: pane.secondaryText
                formatTime: pane.formatTime
                maximumAutomaticHeight: pane.availableHeight - soundtrackSection.expandedChrome
            }
        }
    }
}
