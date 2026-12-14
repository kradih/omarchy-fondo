import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1110
    height: 660
    minimumWidth: 800
    minimumHeight: 574
    visible: true
    title: "Fondo"
    color: clean ? "black" : theme.background
    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.foreground: theme.foreground
    Material.background: theme.background

    property bool clean: false
    property bool trayAvailable: false
    onVisibleChanged: if (visible) backend.prepare()
    readonly property color ink: theme.foreground
    readonly property color subtle: Qt.alpha(ink, 0.79)
    readonly property color line: Qt.alpha(ink, 0.20)
    readonly property color panel: Qt.tint(theme.background, Qt.alpha(ink, 0.055))
    readonly property int gutter: width < 1000 ? 16 : 24
    readonly property bool dialogOpen: prompt.visible || help.visible || cameraPanel.visible
    readonly property var labels: [qsTr("Peaks"), qsTr("Aurora"), qsTr("Dunes"), qsTr("City"), qsTr("Custom")]
    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property string cameraStatus: backend.live ? qsTr("Live") : backend.idle ? qsTr("Idle")
                                           : backend.running ? qsTr("Starting…") : qsTr("Camera off")

    Action {
        id: capture
        text: backend.running ? qsTr("Stop camera") : qsTr("Start camera")
        onTriggered: backend.toggle()
    }

    TrayPanel {
        objectName: "trayPanel"
        captureAction: capture
        sceneNames: win.labels
        cameraStatus: win.cameraStatus
    }

    Shortcut { sequence: "Space"; enabled: !win.dialogOpen && capture.enabled; onActivated: capture.trigger() }
    Shortcut { sequence: "C"; enabled: !win.dialogOpen && !win.clean && backend.camera >= 0; onActivated: cameraPanel.open() }
    Shortcut { sequence: "Q"; enabled: !win.dialogOpen; onActivated: Qt.quit() }
    Shortcut { sequence: "F"; enabled: !win.dialogOpen; onActivated: win.clean = !win.clean }
    Shortcut { sequence: "Escape"; enabled: !win.dialogOpen && win.clean; onActivated: win.clean = false }
    Shortcut { sequence: "M"; enabled: !win.dialogOpen; onActivated: backend.setMirror(!backend.mirror) }
    Shortcut { sequence: "V"; enabled: !win.dialogOpen; onActivated: capture.trigger() }
    Shortcut { sequence: "R"; enabled: !win.dialogOpen; onActivated: backend.regenerate() }
    Shortcut { sequence: "T"; enabled: !win.dialogOpen && !backend.generating; onActivated: prompt.open() }
    Shortcut { sequence: "1"; enabled: !win.dialogOpen; onActivated: backend.choose(0) }
    Shortcut { sequence: "2"; enabled: !win.dialogOpen; onActivated: backend.choose(1) }
    Shortcut { sequence: "3"; enabled: !win.dialogOpen; onActivated: backend.choose(2) }
    Shortcut { sequence: "4"; enabled: !win.dialogOpen; onActivated: backend.choose(3) }
    Shortcut { sequence: "?"; enabled: !prompt.visible && !cameraPanel.visible; onActivated: help.opened ? help.close() : help.open() }

    component ActionButton: Button {
        id: action
        property bool primary: false
        property bool quiet: false
        hoverEnabled: true
        font.pixelSize: 14
        font.weight: Font.DemiBold
        horizontalPadding: 15
        verticalPadding: 8
        implicitHeight: primary ? 46 : 36
        implicitWidth: Math.max(36, implicitContentWidth + leftPadding + rightPadding)
        topInset: 0
        bottomInset: 0
        Material.roundedScale: theme.radius
        opacity: enabled ? 1 : 0.46
        background: Rectangle {
            radius: theme.radius
            border.width: action.quiet && !action.visualFocus ? 0 : 1
            border.color: action.visualFocus || action.hovered || action.primary ? theme.accent : win.line
            color: action.primary ? (action.down ? Qt.darker(theme.accent, 1.18) : theme.accent)
                                  : action.hovered ? Qt.alpha(win.ink, 0.1) : "transparent"
        }
        contentItem: Label {
            text: action.text
            color: action.primary ? theme.accentForeground : win.ink
            font: action.font
            verticalAlignment: Text.AlignVCenter
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
        }
    }

    component Picker: ComboBox {
        id: selector
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        Layout.preferredWidth: 250
        implicitHeight: 42
        font.pixelSize: 13
        Material.roundedScale: theme.radius
        opacity: enabled ? 1 : 0.65
        leftPadding: 12
        rightPadding: 32
        background: Rectangle {
            color: theme.background
            radius: theme.radius
            border.color: selector.activeFocus || selector.hovered ? theme.accent : win.line
        }
        contentItem: Label {
            verticalAlignment: Text.AlignVCenter
            text: selector.displayText
            elide: Text.ElideRight
            font: selector.font
            color: win.ink
        }
        ToolTip.visible: hovered && displayText.length > 29
        ToolTip.text: displayText
        ToolTip.delay: 450
    }

    component Heading: Label {
        font.pixelSize: 14
        font.weight: Font.DemiBold
        color: win.ink
    }

    Item {
        anchors.fill: parent
        anchors.margins: win.gutter
        visible: !win.clean
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true
        ColumnLayout {
            anchors.fill: parent
            spacing: 16
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Image { source: "qrc:/fondo.svg"; sourceSize.width: 36; sourceSize.height: 36 }
                Label { text: "Fondo"; font.pixelSize: 25; font.bold: true; color: win.ink }
                Item { Layout.fillWidth: true }
                Rectangle {
                    implicitWidth: 8; implicitHeight: 8; radius: 4
                    color: backend.live ? "#4cce92" : backend.idle ? "#409cff" : win.subtle
                }
                Label {
                    text: win.cameraStatus
                    color: win.ink
                    font.pixelSize: 14
                }
                Label {
                    visible: backend.live && backend.fps > 0
                    color: win.subtle
                    text: qsTr("%1 fps").arg(backend.fps)
                    font.pixelSize: 13
                }
                Rectangle { Layout.leftMargin: 5; Layout.rightMargin: 5; implicitWidth: 1; implicitHeight: 22; color: win.line }
                ActionButton {
                    objectName: "hideToTray"
                    visible: win.trayAvailable
                    text: qsTr("Hide to tray")
                    onClicked: win.hide()
                }
                ActionButton { text: qsTr("Clean view"); onClicked: win.clean = true }
                ActionButton { text: "?"; implicitWidth: 36; leftPadding: 0; rightPadding: 0; onClicked: help.open() }
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: win.gutter
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 12
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.minimumWidth: 1
                        Layout.minimumHeight: 1
                        Layout.preferredHeight: 406
                        radius: theme.radius
                        color: "black"
                        Image {
                            anchors.fill: parent
                            fillMode: Image.PreserveAspectFit
                            source: !win.visible || win.clean || backend.gallery === 0 ? "" : "image://fondo/preview/" + backend.revision
                            cache: false
                        }
                        TapHandler { onDoubleTapped: win.clean = true }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Label { text: qsTr("Background"); color: win.ink; font.pixelSize: 17; font.bold: true }
                        Item { Layout.fillWidth: true }
                        ActionButton {
                            text: backend.generating ? qsTr("Generating…") : qsTr("From text")
                            enabled: !backend.generating && backend.gallery > 0
                            onClicked: prompt.open()
                        }
                        ActionButton {
                            text: qsTr("New variation")
                            enabled: backend.gallery > 0 && backend.style < 4
                            onClicked: backend.regenerate()
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: false
                        Layout.preferredHeight: Math.max(74, Math.min(115, width / (backend.hasCustom ? 5 : 4) * 0.55))
                        spacing: 10
                        Repeater {
                            model: backend.hasCustom ? 5 : 4
                            delegate: Rectangle {
                                id: tile
                                required property int index
                                readonly property bool selected: backend.style === index
                                Layout.fillHeight: true
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                color: "transparent"
                                border.width: 2
                                border.color: selected ? theme.accent : hover.hovered ? win.subtle : "transparent"
                                radius: theme.radius
                                HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
                                TapHandler { onTapped: backend.choose(tile.index) }
                                Image {
                                    anchors.fill: parent
                                    anchors.margins: 4
                                    cache: false
                                    source: backend.gallery === 0 ? "" : "image://fondo/tile/" + tile.index + "/" + backend.gallery
                                    fillMode: Image.PreserveAspectCrop
                                    clip: true
                                    Rectangle {
                                        anchors.fill: parent
                                        gradient: Gradient {
                                            GradientStop { position: 0.3; color: "transparent" }
                                            GradientStop { position: 1; color: "#bc08091c" }
                                        }
                                    }
                                    Label {
                                        anchors.left: parent.left
                                        anchors.bottom: parent.bottom
                                        anchors.margins: 9
                                        text: win.labels[tile.index]
                                        font.pixelSize: 14
                                        font.weight: Font.DemiBold
                                        color: "white"
                                    }
                                    Rectangle {
                                        visible: tile.selected
                                        anchors.top: parent.top
                                        anchors.right: parent.right
                                        anchors.margins: 7
                                        width: 18; height: 18; radius: 9
                                        color: theme.accent
                                        Label { anchors.centerIn: parent; text: "✓"; font.pixelSize: 12; color: theme.accentForeground }
                                    }
                                }
                            }
                        }
                    }
                }
                Rectangle {
                    Layout.preferredWidth: win.width < 1000 ? 296 : 328
                    Layout.fillHeight: true
                    color: win.panel
                    radius: theme.radius
                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: win.width < 1000 ? 16 : 22
                        spacing: win.height < 630 ? 5 : 9
                        RowLayout {
                            Layout.fillWidth: true
                            Heading { text: qsTr("Camera") }
                            Item { Layout.fillWidth: true }
                            Label {
                                visible: backend.hasReaders && backend.cameras.length > 1
                                text: qsTr("In use")
                                color: win.subtle
                                font.pixelSize: 12
                            }
                            ActionButton {
                                objectName: "cameraControls"
                                text: qsTr("Controls")
                                enabled: backend.camera >= 0
                                implicitHeight: 28
                                horizontalPadding: 10
                                verticalPadding: 3
                                onClicked: cameraPanel.open()
                            }
                        }
                        Picker {
                            id: inputChoice
                            objectName: "camera"
                            model: backend.cameras
                            currentIndex: backend.camera
                            displayText: count ? currentText : qsTr("No camera detected")
                            enabled: count > 0 && !backend.hasReaders
                            onEnabledChanged: if (!enabled) popup.close()
                            onActivated: index => backend.selectCamera(index)
                        }
                        Heading { text: qsTr("Processor"); Layout.topMargin: 6 }
                        Picker {
                            objectName: "processor"
                            model: backend.processors
                            displayText: currentText.replace("GeForce ", "").replace(" Laptop GPU", "").replace("(R)", "")
                            currentIndex: backend.processor
                            onActivated: index => backend.selectProcessor(index)
                            popup.width: Math.max(width, 386)
                            popup.x: win.rightToLeft ? 0 : width - popup.width
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 16
                            Heading { text: qsTr("Quality") }
                            Picker {
                                objectName: "quality"
                                model: [qsTr("Eco"), qsTr("Balanced"), qsTr("Studio")]
                                currentIndex: backend.quality
                                onActivated: index => backend.selectQuality(index)
                                ToolTip.visible: hovered
                                ToolTip.text: [qsTr("Lightweight segmentation"),
                                               qsTr("Motion smoothing and sharper edges"),
                                               qsTr("Video matting with temporal memory. A fast GPU is recommended.")][backend.quality]
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            CheckBox {
                                text: qsTr("Mirror camera")
                                checked: backend.mirror
                                onClicked: backend.setMirror(checked)
                                font.pixelSize: 14
                                leftPadding: 0
                                rightPadding: 0
                            }
                            Item { Layout.fillWidth: true }
                            CheckBox {
                                objectName: "followPerson"
                                text: qsTr("Follow me")
                                checked: backend.autoFrame
                                enabled: backend.camera >= 0
                                onClicked: backend.setAutoFrame(checked)
                                font.pixelSize: 14
                                leftPadding: 0
                                rightPadding: 0
                            }
                        }
                        ActionButton {
                            objectName: "startButton"
                            Layout.fillWidth: true
                            primary: true
                            action: capture
                        }
                        Item { Layout.fillHeight: true; Layout.maximumHeight: 32 }
                        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: win.line }
                        Heading { text: qsTr("Virtual camera") }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: win.subtle
                            font.pixelSize: 13
                            lineHeight: 1.2
                            text: backend.published && backend.loopback ? qsTr("Choose Fondo Virtual Camera in Google Meet or another video app.")
                                  : backend.published ? qsTr("Choose Fondo in a PipeWire app. For Chromium, set up v4l2loopback as described in the README.")
                                  : backend.running ? qsTr("Connecting…")
                                  : qsTr("Start the virtual camera to make it available to other apps.")
                        }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            visible: backend.idle
                            text: qsTr("The webcam stays off until an app requests video.")
                            color: win.ink
                            font.pixelSize: 13
                        }
                        Item { Layout.fillHeight: true }
                        Label {
                            Layout.fillWidth: true
                            font.pixelSize: 12
                            color: win.subtle
                            text: backend.published && backend.loopback ? qsTr("V4L2  ·  1280 × 720")
                                  : backend.published ? qsTr("PipeWire  ·  1280 × 720") : ""
                        }
                    }
                }
            }
        }
    }

    Image {
        visible: win.clean
        anchors.fill: parent
        fillMode: Image.PreserveAspectFit
        cache: false
        source: win.visible && win.clean && backend.gallery ? "image://fondo/frame/" + backend.revision : ""
        TapHandler { onDoubleTapped: win.clean = false }
    }

    Rectangle {
        visible: !!backend.notice && !win.clean
        color: theme.background
        border.color: theme.accent
        radius: theme.radius
        width: Math.min(610, win.width-70)
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 30
        height: alert.implicitHeight + 32
        RowLayout {
            id: alert
            anchors.fill: parent
            anchors.margins: 16
            Label {
                Layout.fillWidth: true
                textFormat: Text.PlainText
                text: backend.notice
                wrapMode: Text.Wrap
                color: win.ink
            }
            ActionButton { text: qsTr("Dismiss"); onClicked: backend.dismiss() }
        }
    }

    component Sheet: Popup {
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 26
        background: Rectangle { color: theme.background; border.color: win.line; radius: theme.radius }
    }

    Popup {
        id: cameraPanel
        objectName: "cameraPanel"
        parent: Overlay.overlay
        modal: true
        dim: false
        focus: true
        padding: 18
        width: Math.min(374, win.width - win.gutter * 2)
        height: Math.min(win.height - win.gutter * 2, options.implicitHeight + 36)
        x: win.rightToLeft ? win.gutter : win.width - win.gutter - width
        y: (win.height - height) / 2
        onAboutToShow: backend.openControls()
        onClosed: backend.closeControls()
        background: Rectangle { color: theme.background; border.color: win.line; radius: theme.radius }
        ColumnLayout {
            id: options
            anchors.fill: parent
            spacing: 10
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Camera controls")
                    font.bold: true
                    font.pixelSize: 18
                    elide: Text.ElideRight
                }
                ActionButton { text: qsTr("Close"); onClicked: cameraPanel.close() }
            }
            ScrollView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                implicitHeight: settingsColumn.implicitHeight
                clip: true
                contentWidth: availableWidth
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ColumnLayout {
                    id: settingsColumn
                    width: parent.width - 8
                    spacing: 8
                    Heading {
                        Layout.fillWidth: true
                        text: backend.cameras[backend.camera] || qsTr("No camera detected")
                        elide: Text.ElideRight
                    }
                    RowLayout {
                        visible: backend.resolutions.length > 0
                        Layout.fillWidth: true
                        Label { text: qsTr("Capture"); color: win.subtle }
                        Picker {
                            objectName: "resolution"
                            model: backend.resolutions
                            currentIndex: backend.resolution
                            enabled: !backend.capturing
                            onActivated: index => backend.selectResolution(index)
                        }
                    }
                    Label {
                        visible: backend.capturing && backend.resolutions.length > 0
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: win.subtle
                        text: qsTr("Stop the camera to change resolution. Output stays at 720p.")
                    }
                    RowLayout {
                        visible: backend.controls.tracking !== undefined
                        Layout.fillWidth: true
                        Heading { text: qsTr("Camera face tracking"); Layout.fillWidth: true }
                        Switch {
                            objectName: "tracking"
                            checked: !!backend.controls.tracking
                            onClicked: backend.setControl("tracking", checked ? 1 : 0)
                        }
                    }
                    Label {
                        visible: backend.controls.tracking !== undefined
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 12
                        color: win.subtle
                        text: qsTr("Changing this setting also turns Follow me on or off. You can adjust framing separately below.")
                    }
                    Repeater {
                        model: [
                            ["zoom", qsTr("Zoom")], ["pan", qsTr("Pan")], ["tilt", qsTr("Tilt")],
                            ["brightness", qsTr("Brightness")], ["contrast", qsTr("Contrast")],
                            ["saturation", qsTr("Saturation")], ["sharpness", qsTr("Sharpness")]
                        ]
                        delegate: RowLayout {
                            id: setting
                            required property var modelData
                            readonly property string key: modelData[0]
                            readonly property var limits: backend.controls[key]
                            visible: !!limits
                            Layout.fillWidth: true
                            spacing: 6
                            Label {
                                Layout.preferredWidth: 82
                                text: setting.modelData[1]
                                elide: Text.ElideRight
                                font.pixelSize: 13
                            }
                            Slider {
                                id: slider
                                objectName: setting.key
                                Layout.fillWidth: true
                                Layout.minimumWidth: 30
                                implicitHeight: 34
                                // Normalised range keeps negative pan/tilt and large driver
                                // values valid while the camera's limits are being read.
                                readonly property real low: setting.limits?.minimum ?? 0
                                readonly property real span: (setting.limits?.maximum ?? 1) - low
                                readonly property real step: setting.limits?.step ?? 1
                                readonly property int deviceValue: Math.round(low + Math.round(value * span / step) * step)
                                stepSize: step / span
                                value: ((setting.limits?.value ?? 0) - low) / span
                                snapMode: Slider.SnapAlways
                                Accessible.name: setting.modelData[1]
                                function applyValue() {
                                    if (setting.limits && deviceValue !== setting.limits.value)
                                        backend.setControl(setting.key, deviceValue)
                                }
                                onPressedChanged: if (!pressed) applyValue()
                                onMoved: if (!pressed) applyValue()
                                ToolTip.visible: pressed
                                ToolTip.text: deviceValue.toString()
                            }
                            ActionButton {
                                text: qsTr("Reset")
                                quiet: true
                                horizontalPadding: 6
                                enabled: !!setting.limits && setting.limits.value !== setting.limits.initial
                                onClicked: backend.setControl(setting.key, setting.limits.initial)
                            }
                        }
                    }
                    Label {
                        visible: !Object.keys(backend.controls).length && backend.resolutions.length > 0
                        Layout.fillWidth: true
                        text: qsTr("No adjustable hardware controls available.")
                        wrapMode: Text.Wrap
                        color: win.subtle
                    }
                    Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: win.line }
                    Heading { text: qsTr("Framing and preview") }
                    CheckBox {
                        objectName: "autoFrame"
                        text: qsTr("Follow me in Fondo")
                        checked: backend.autoFrame
                        onClicked: backend.setAutoFrame(checked)
                        leftPadding: 0
                        implicitHeight: 36
                    }
                    CheckBox {
                        objectName: "previewMask"
                        text: qsTr("Show mask in preview only")
                        checked: backend.previewMask
                        onClicked: backend.setPreviewMask(checked)
                        leftPadding: 0
                        implicitHeight: 36
                    }
                }
            }
            Label {
                visible: !!backend.controlsError
                text: backend.controlsError
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: win.ink
                font.pixelSize: 13
            }
        }
    }

    Sheet {
        id: prompt
        objectName: "prompt"
        onOpened: description.forceActiveFocus()
        ColumnLayout {
            spacing: 16
            Label { text: qsTr("Generate from text"); font.bold: true; font.pixelSize: 20 }
            Label {
                Layout.preferredWidth: 430
                wrapMode: Text.Wrap
                text: qsTr("Requires a running Fantasi image model. Only your description is passed to Fantasi. It saves the background in Pictures/Generated.")
                color: win.subtle
                lineHeight: 1.17
            }
            TextField {
                id: description
                Layout.fillWidth: true
                placeholderText: qsTr("A quiet library with warm afternoon light")
                maximumLength: 680
                onAccepted: if (createButton.enabled) createButton.clicked()
            }
            RowLayout {
                Item { Layout.fillWidth: true }
                ActionButton { text: qsTr("Cancel"); onClicked: prompt.close() }
                ActionButton {
                    id: createButton
                    text: qsTr("Generate")
                    primary: true
                    enabled: description.text.trim().length > 0 && !backend.generating && backend.gallery > 0
                    onClicked: { backend.generate(description.text); prompt.close() }
                }
            }
        }
    }

    Sheet {
        id: help
        objectName: "help"
        ColumnLayout {
            spacing: 12
            Label { text: qsTr("Keyboard shortcuts"); font.bold: true; font.pixelSize: 20; Layout.bottomMargin: 6 }
            Repeater {
                model: [
                    ["Space", qsTr("Start or stop the camera")],
                    ["1 – 4", qsTr("Select a built-in scene")],
                    ["R", qsTr("Generate a new variation")],
                    ["T", qsTr("Generate from text")],
                    ["C", qsTr("Camera controls")],
                    ["M", qsTr("Mirror the camera")],
                    ["V", qsTr("Toggle the virtual camera")],
                    ["F", qsTr("Toggle Clean view")],
                    ["Esc", qsTr("Leave Clean view or close a dialog")],
                    ["?", qsTr("Show or hide shortcuts")],
                    ["Q", qsTr("Quit")]
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 20
                    Heading { Layout.preferredWidth: 64; text: modelData[0] }
                    Label { text: modelData[1]; color: win.subtle }
                }
            }
            ActionButton { Layout.alignment: Qt.AlignRight; text: qsTr("Close"); onClicked: help.close() }
        }
    }
}
