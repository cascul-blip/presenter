import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: section

    required property string title
    required property color panelColor
    required property color secondaryText
    required property real preferredBodyHeight
    required property real minimumBodyHeight
    required property real maximumHeight
    property real minimumAutomaticBodyHeight: preferredBodyHeight
    property real allocatedGrowth: availableGrowth
    property string summary: ""
    property bool summaryOnlyWhenMinimized: false
    property string summaryObjectName: objectName + "Summary"
    property bool minimized: false
    property real requestedHeight: 0
    default property alias bodyItems: body.data

    readonly property real headerHeight: header.height
    readonly property real expandedChrome: headerHeight + handle.height
    readonly property bool automaticSize: !minimized && requestedHeight === 0
    readonly property real reservedHeight: minimized ? headerHeight
        : automaticSize ? expandedChrome + minimumAutomaticBodyHeight : clampManualHeight(requestedHeight)
    readonly property real availableGrowth: automaticSize ? preferredBodyHeight - minimumAutomaticBodyHeight : 0

    implicitHeight: reservedHeight + Math.min(availableGrowth, allocatedGrowth)
    color: panelColor
    radius: Math.max(8, theme.radius)
    border.width: 1
    border.color: theme.colors.selection
    clip: true

    function clampManualHeight(height: real): real {
        return Math.max(expandedChrome + minimumBodyHeight, Math.min(height, maximumHeight))
    }

    RowLayout {
        id: header
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: 14
        anchors.rightMargin: 8
        height: section.maximumHeight < 520 ? 36 : 42
        spacing: 6

        Label {
            Layout.fillWidth: true
            text: section.title
            elide: Text.ElideRight
            font.pixelSize: 14
            font.weight: Font.DemiBold
        }
        Label {
            objectName: section.summaryObjectName
            visible: text.length > 0 && (!section.summaryOnlyWhenMinimized || section.minimized)
            text: section.summary
            color: section.secondaryText
            font.family: "monospace"
            font.pixelSize: 11
        }
        ToolButton {
            id: disclosure
            objectName: section.objectName + "Toggle"
            Layout.preferredWidth: 25
            Layout.preferredHeight: 30
            padding: 0
            hoverEnabled: true
            text: section.minimized ? "▴" : "▾"
            Accessible.name: section.minimized ? qsTr("Expand %1").arg(section.title)
                                              : qsTr("Minimize %1").arg(section.title)
            ToolTip.text: Accessible.name
            ToolTip.visible: hovered
            background: Rectangle {
                radius: 6
                color: disclosure.down
                    ? Qt.tint(theme.colors.selection, Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, theme.light ? 0.26 : 0.34))
                    : (disclosure.hovered
                        ? Qt.tint(theme.colors.selection, Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, theme.light ? 0.16 : 0.22))
                        : "transparent")
                border.width: disclosure.visualFocus ? 2 : (disclosure.hovered || disclosure.down ? 1 : 0)
                border.color: disclosure.visualFocus || disclosure.down
                    ? theme.accent
                    : Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, theme.light ? 0.55 : 0.65)
            }
            onClicked: section.minimized = !section.minimized
        }
    }

    Item {
        id: body
        anchors.top: header.bottom
        anchors.bottom: handle.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        visible: !section.minimized
    }

    MouseArea {
        id: handle
        objectName: section.objectName + "ResizeHandle"
        anchors.bottom: parent.bottom
        width: parent.width
        height: 12
        visible: !section.minimized
        hoverEnabled: true
        cursorShape: Qt.SizeVerCursor
        preventStealing: true
        ToolTip.text: qsTr("Drag to resize. Double-click to reset.")
        ToolTip.visible: containsMouse && !pressed
        ToolTip.delay: 750

        property real pressY
        property real pressHeight

        onPressed: mouse => {
            pressY = mapToItem(null, mouse.x, mouse.y).y
            pressHeight = section.height
        }
        onPositionChanged: mouse => {
            if (!pressed)
                return
            const dy = mapToItem(null, mouse.x, mouse.y).y - pressY
            section.requestedHeight = section.clampManualHeight(pressHeight + dy)
        }
        onDoubleClicked: section.requestedHeight = 0

        Rectangle {
            anchors.centerIn: parent
            width: 28
            height: 2
            radius: 1
            opacity: handle.containsMouse || handle.pressed || section.requestedHeight > 0 ? 1 : 0.55
            color: handle.containsMouse || handle.pressed ? theme.accent : theme.colors.selection
        }
    }
}
