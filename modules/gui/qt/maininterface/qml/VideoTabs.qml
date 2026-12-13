/*****************************************************************************
 * Copyright (C) 2026 VLC authors and VideoLAN
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * ( at your option ) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

import QtQuick
import QtQuick.Controls.Basic as Controls
import QtQuick.Layouts

Rectangle {
    id: root

    required property var playlist
    required property var player
    signal openRequested()

    property var tabs: []
    property string pendingId: ""
    property string notice: ""
    readonly property string currentId: playlist.currentItem.id
    readonly property string activeId: pendingId || currentId

    implicitHeight: row.implicitHeight + 8
    color: palette.window

    function tabIndex(id) {
        return tabs.findIndex(tab => tab.item.id === id)
    }

    function makeTab(item) {
        return { item: item, label: item.title || item.url.toString(),
                 position: 0, paused: false }
    }

    function addFiles(files) {
        if (files.length === 0)
            return

        const items = files.map(file => playlist.appendVideoTabItem(file))
                           .filter(item => item.id !== "")
        if (items.length === 0)
            return

        const nextTabs = tabs.slice()
        const current = playlist.currentItem
        if (current.id !== "" && player.hasVideoOutput && tabIndex(current.id) < 0)
            nextTabs.push(makeTab(current))
        nextTabs.push(...items.map(item => makeTab(item)))
        tabs = nextTabs
        activate(items[0].id)
    }

    function activate(id) {
        const index = tabIndex(id)
        if (index < 0 || pendingId === id)
            return
        if (!pendingId && currentId === id && player.isStarted)
            return

        const outgoing = tabIndex(currentId)
        if (!pendingId && outgoing >= 0) {
            const tab = tabs[outgoing]
            const state = playlist.videoTabPlayback(tab.item)
            if (state.position !== undefined) {
                tab.position = state.position
                tab.paused = state.paused
            }
        }

        notice = ""
        if (!playlist.playVideoTabItem(tabs[index].item)) {
            notice = qsTr("This video is no longer in the playlist.")
            return
        }
        pendingId = id
        timeout.restart()
        restore()
    }

    function restore() {
        const index = tabIndex(pendingId)
        if (index < 0 || currentId !== pendingId)
            return

        const tab = tabs[index]
        if (playlist.restoreVideoTabPlayback(tab.item, tab.position, tab.paused)) {
            pendingId = ""
            timeout.stop()
        }
    }

    function closeActive() {
        const index = tabIndex(activeId)
        if (index < 0)
            return

        const nextTabs = tabs.slice()
        const removed = nextTabs.splice(index, 1)[0].item.id
        timeout.stop()
        pendingId = ""
        notice = ""
        tabs = nextTabs
        if (nextTabs.length > 0) {
            // Do not save an outgoing state for a tab that has just been closed.
            activate(nextTabs[Math.min(index, nextTabs.length - 1)].item.id)
        } else if (currentId === removed || player.isStarted) {
            playlist.stop()
        }
    }

    function cycle(direction) {
        const index = tabIndex(activeId)
        const next = index < 0 ? (direction > 0 ? 0 : tabs.length - 1)
                              : (index + direction + tabs.length) % tabs.length
        activate(tabs[next].item.id)
    }

    Shortcut {
        sequence: "Ctrl+Tab"
        enabled: root.visible && root.tabs.length > 1
        onActivated: root.cycle(1)
    }

    Shortcut {
        sequence: "Ctrl+Shift+Tab"
        enabled: root.visible && root.tabs.length > 1
        onActivated: root.cycle(-1)
    }

    onActiveIdChanged: {
        const index = tabIndex(activeId)
        if (index >= 0)
            tabList.positionViewAtIndex(index, ListView.Contain)
    }

    Timer {
        id: timeout
        interval: 5000
        onTriggered: {
            root.pendingId = ""
            root.notice = qsTr("Could not resume this video at its saved position.")
        }
    }

    Connections {
        target: root.player
        function onInputChanged() { root.restore() }
        function onPlayingStateChanged() { root.restore() }
        function onSeekableChanged() { root.restore() }
    }

    Connections {
        target: root.playlist
        function onCurrentItemChanged() { root.restore() }
    }

    RowLayout {
        id: row
        anchors.fill: parent
        anchors.margins: 4
        spacing: 4

        Controls.ToolButton {
            text: root.tabs.length > 0 ? "+" : qsTr("Open Videos in Tabs…")
            Accessible.name: qsTr("Open Videos in Tabs")
            Controls.ToolTip.visible: hovered
            Controls.ToolTip.text: Accessible.name
            onClicked: root.openRequested()
        }

        ListView {
            id: tabList
            Layout.fillWidth: true
            Layout.fillHeight: true
            orientation: ListView.Horizontal
            clip: true
            spacing: 2
            model: root.tabs

            delegate: Controls.TabButton {
                id: tabButton
                required property var modelData
                width: Math.min(180, tabList.width)
                height: tabList.height
                checked: root.activeId === modelData.item.id
                text: modelData.label
                background: Rectangle {
                    radius: 4
                    color: tabButton.checked ? tabButton.palette.highlight : tabButton.palette.button
                    border.width: tabButton.visualFocus || tabButton.hovered ? 1 : 0
                    border.color: tabButton.checked ? tabButton.palette.highlightedText
                                                    : tabButton.palette.highlight
                }
                contentItem: Controls.Label {
                    text: tabButton.text
                    color: tabButton.checked ? tabButton.palette.highlightedText
                                             : tabButton.palette.buttonText
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                }
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: text
                onClicked: root.activate(modelData.item.id)
            }
        }

        Controls.Label {
            visible: root.notice !== ""
            Layout.maximumWidth: 240
            elide: Text.ElideRight
            text: root.notice
        }

        Controls.ToolButton {
            visible: root.tabIndex(root.activeId) >= 0
            text: "×"
            Accessible.name: qsTr("Close Current Video Tab")
            Controls.ToolTip.visible: hovered
            Controls.ToolTip.text: Accessible.name
            onClicked: root.closeActive()
        }
    }
}
