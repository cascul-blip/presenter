import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: page
    required property color panelColor
    required property color secondaryText

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 18

        RowLayout {
            spacing: 16
            Button {
                text: qsTr("Close Project")
                Material.roundedScale: theme.radius
                onClicked: backend.closeProject()
            }
            Label {
                Layout.fillWidth: true
                text: backend.projectName
                elide: Text.ElideRight
                font.pixelSize: 24
                font.weight: Font.DemiBold
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 16

            Rectangle {
                objectName: "storyboard"
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: page.panelColor
                radius: theme.radius

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 20
                    spacing: 16
                    Label {
                        text: qsTr("Storyboard")
                        font.pixelSize: 20
                        font.weight: Font.DemiBold
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        text: qsTr("No Pictures in this Project.")
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        color: page.secondaryText
                    }
                }
            }

            ColumnLayout {
                Layout.minimumWidth: 310
                Layout.maximumWidth: 310
                Layout.fillHeight: true
                spacing: 16

                Label {
                    text: qsTr("Preview")
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: width * 9 / 16
                    color: "black"
                    radius: theme.radius
                }
                Rectangle {
                    objectName: "inspector"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    color: page.panelColor
                    radius: theme.radius

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 16
                        spacing: 8
                        Label {
                            text: qsTr("Picture Inspector")
                            font.pixelSize: 16
                            font.weight: Font.DemiBold
                        }
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Select a Picture to inspect it.")
                            wrapMode: Text.Wrap
                            color: page.secondaryText
                        }
                        Item { Layout.fillHeight: true }
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    color: page.panelColor
                    radius: theme.radius

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 16
                        spacing: 8
                        Label {
                            text: qsTr("Soundtrack")
                            font.pixelSize: 16
                            font.weight: Font.DemiBold
                        }
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("No songs in the Soundtrack.")
                            wrapMode: Text.Wrap
                            color: page.secondaryText
                        }
                        Item { Layout.fillHeight: true }
                    }
                }
            }
        }
    }
}
