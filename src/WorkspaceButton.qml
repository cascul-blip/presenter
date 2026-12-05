import QtQuick
import QtQuick.Controls

Button {
    id: control

    property bool primary: false
    property string glyph: ""
    property color ink: primary ? theme.accentForeground : theme.foreground
    property color activeBackground: theme.colors.selection

    padding: 7
    leftPadding: 9
    rightPadding: 9
    implicitHeight: Math.max(30, implicitContentHeight + topPadding + bottomPadding)
    implicitWidth: Math.max(30, implicitContentWidth + leftPadding + rightPadding)
    font.pixelSize: 12
    font.weight: Font.DemiBold
    Accessible.name: text
    ToolTip.text: text
    ToolTip.visible: glyph !== "" && (hovered || visualFocus)

    contentItem: Text {
        text: control.glyph || control.text
        font.family: control.font.family
        font.pixelSize: control.glyph ? 16 : control.font.pixelSize
        font.weight: control.font.weight
        textFormat: Text.PlainText
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        color: control.ink
        opacity: control.enabled ? 1 : 0.45
    }

    background: Rectangle {
        radius: 7
        color: control.primary
            ? (control.enabled ? theme.accent
                               : Qt.tint(theme.background, Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.32)))
            : (control.down || control.checked || control.hovered ? control.activeBackground : "transparent")
        border.width: control.visualFocus ? 2 : 0
        border.color: control.primary ? theme.accentForeground : theme.accent
    }
}
