import QtQuick
import QtQuick.Controls

Button {
    id: control

    property bool primary: false
    property string glyph: ""
    property color ink: primary ? theme.accentForeground : theme.foreground
    property color activeBackground: theme.colors.selection
    readonly property color hoverBackground: primary
        ? (theme.light ? Qt.darker(theme.accent, 1.08) : Qt.lighter(theme.accent, 1.12))
        : Qt.tint(activeBackground, Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, theme.light ? 0.16 : 0.22))
    readonly property color pressedBackground: primary
        ? Qt.darker(theme.accent, 1.18)
        : Qt.tint(activeBackground, Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, theme.light ? 0.26 : 0.34))
    readonly property color hoverBorder: primary
        ? Qt.rgba(theme.accentForeground.r, theme.accentForeground.g, theme.accentForeground.b, 0.45)
        : Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, theme.light ? 0.55 : 0.65)

    hoverEnabled: true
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
            ? (!control.enabled
                ? Qt.tint(theme.background, Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.32))
                : control.down ? control.pressedBackground
                : control.hovered ? control.hoverBackground
                : theme.accent)
            : (control.down ? control.pressedBackground
                : control.hovered && control.enabled ? control.hoverBackground
                : control.checked ? control.activeBackground
                : "transparent")
        border.width: control.visualFocus ? 2 : (control.enabled && (control.hovered || control.down) ? 1 : 0)
        border.color: control.visualFocus
            ? (control.primary ? theme.accentForeground : theme.accent)
            : (control.down ? (control.primary ? theme.accentForeground : theme.accent) : control.hoverBorder)
    }
}
