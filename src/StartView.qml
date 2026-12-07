import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: page
    required property color panelColor
    required property color secondaryText

    ColumnLayout {
        width: Math.min(parent.width - 96, 570)
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.topMargin: Math.min(96, parent.height / 7)
        anchors.bottomMargin: 36
        spacing: 16

        Image {
            source: "qrc:/presenter.svg"
            sourceSize.width: 48
            sourceSize.height: 48
            Layout.preferredWidth: 48
            Layout.preferredHeight: 48
        }
        Label {
            text: "Presenter"
            font.pixelSize: 42
            font.weight: Font.DemiBold
        }
        RowLayout {
            Layout.topMargin: 4
            spacing: 12
            Button {
                id: createButton
                objectName: "newProjectButton"
                text: qsTr("New Project")
                highlighted: true
                hoverEnabled: true
                Material.roundedScale: theme.radius
                contentItem: Label {
                    text: createButton.text
                    font: createButton.font
                    color: theme.accentForeground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                background: Rectangle {
                    implicitHeight: 44
                    radius: theme.radius
                    color: createButton.down
                        ? Qt.darker(theme.accent, 1.2)
                        : (createButton.hovered
                            ? (theme.light ? Qt.darker(theme.accent, 1.08) : Qt.lighter(theme.accent, 1.12))
                            : theme.accent)
                    border.width: createButton.visualFocus ? 2 : (createButton.hovered ? 1 : 0)
                    border.color: createButton.visualFocus
                        ? theme.accentForeground
                        : Qt.rgba(theme.accentForeground.r, theme.accentForeground.g, theme.accentForeground.b, 0.45)
                }
                onClicked: backend.newProject()
            }
            Button {
                id: openButton
                objectName: "openProjectButton"
                text: qsTr("Open Project")
                hoverEnabled: true
                Material.roundedScale: theme.radius
                background: Rectangle {
                    implicitHeight: 44
                    radius: theme.radius
                    color: openButton.down
                        ? theme.colors.selection
                        : (openButton.hovered
                            ? Qt.tint(theme.colors.selection, Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, theme.light ? 0.16 : 0.22))
                            : page.panelColor)
                    border.width: openButton.visualFocus ? 2 : 1
                    border.color: openButton.visualFocus
                        ? theme.accent
                        : (openButton.hovered
                            ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, theme.light ? 0.55 : 0.65)
                            : theme.colors.selection)
                }
                onClicked: backend.openProject()
            }
        }

        Label {
            objectName: "recentProjectsHeading"
            Layout.topMargin: 25
            text: qsTr("Recent Projects")
            font.pixelSize: 20
            font.weight: Font.DemiBold
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.maximumHeight: 330
            color: page.panelColor
            radius: theme.radius

            Label {
                anchors.fill: parent
                anchors.margins: 20
                text: qsTr("Projects you open will appear here.")
                visible: recentProjects.count === 0
                color: page.secondaryText
                wrapMode: Text.Wrap
            }
            ListView {
                id: recentProjects
                anchors.fill: parent
                anchors.margins: 8
                clip: true
                model: backend.recentProjects
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    required property string modelData
                    objectName: "recentProjectButton"
                    width: ListView.view.width
                    text: modelData
                    Material.roundedScale: theme.radius
                    onClicked: backend.openRecentProject(modelData)
                    contentItem: Label {
                        text: modelData
                        elide: Text.ElideMiddle
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
        Item { Layout.fillHeight: true }
    }
}
