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
import QtTest
import "../maininterface/qml" as UI

TestCase {
    id: test
    name: "VideoTabs"
    when: windowShown
    width: 720
    height: 100

    QtObject {
        id: fakePlayer
        property bool isStarted: false
        property bool hasVideoOutput: true
        signal inputChanged()
        signal playingStateChanged()
        signal seekableChanged()
    }

    QtObject {
        id: fakePlaylist
        property var currentItem: ({ id: "" })
        property var currentState: ({ position: 0, paused: false })
        property int appends: 0
        property string requestedId: ""
        property bool ready: false
        property var restores: []
        property int stops: 0

        function appendVideoTabItem(url) {
            appends++
            return { id: String(appends), title: url.split("/").pop(), url: url }
        }

        function playVideoTabItem(item) {
            requestedId = item.id
            return true
        }

        function videoTabPlayback(item) {
            return item.id === currentItem.id ? currentState : {}
        }

        function restoreVideoTabPlayback(item, position, paused) {
            if (!ready || item.id !== currentItem.id)
                return false
            restores.push({ id: item.id, position: position, paused: paused })
            return true
        }

        function stop() { stops++ }
    }

    Component {
        id: tabsComponent
        UI.VideoTabs {
            width: test.width
            height: implicitHeight
            playlist: fakePlaylist
            player: fakePlayer
        }
    }

    function init() {
        fakePlaylist.currentItem = { id: "" }
        fakePlaylist.appends = 0
        fakePlaylist.requestedId = ""
        fakePlaylist.ready = false
        fakePlaylist.restores = []
        fakePlaylist.stops = 0
        fakePlayer.isStarted = false
    }

    function test_switch_waits_for_selected_media_and_restores_state() {
        const tabs = createTemporaryObject(tabsComponent, test)
        verify(tabs !== null)
        tabs.addFiles(["file:///a.mp4", "file:///b.mp4"])
        compare(tabs.tabs.length, 2)
        compare(fakePlaylist.requestedId, "1")
        compare(tabs.pendingId, "1")

        fakePlaylist.currentItem = tabs.tabs[0].item
        compare(tabs.pendingId, "1")
        fakePlaylist.ready = true
        fakePlayer.isStarted = true
        fakePlayer.seekableChanged()
        compare(tabs.pendingId, "")

        fakePlaylist.currentState = { position: 0.42, paused: true }
        tabs.activate("2")
        compare(tabs.pendingId, "2")
        compare(fakePlaylist.restores.length, 1)
        fakePlaylist.currentItem = tabs.tabs[1].item
        compare(tabs.pendingId, "")

        fakePlaylist.currentState = { position: 0.25, paused: false }
        tabs.cycle(1)
        fakePlaylist.currentItem = tabs.tabs[0].item
        compare(fakePlaylist.restores[2].id, "1")
        compare(fakePlaylist.restores[2].position, 0.42)
        compare(fakePlaylist.restores[2].paused, true)

        tabs.activate("2")
        fakePlaylist.currentItem = tabs.tabs[1].item
        compare(fakePlaylist.restores[3].id, "2")
        compare(fakePlaylist.restores[3].position, 0.25)
        compare(fakePlaylist.restores[3].paused, false)
    }

    function test_closing_active_selects_neighbor_then_stops() {
        const tabs = createTemporaryObject(tabsComponent, test)
        tabs.addFiles(["file:///a.mp4", "file:///b.mp4"])
        fakePlaylist.ready = true
        fakePlaylist.currentItem = tabs.tabs[0].item
        fakePlayer.isStarted = true
        tabs.closeActive()
        compare(tabs.tabs.length, 1)
        compare(fakePlaylist.requestedId, "2")
        fakePlaylist.currentItem = tabs.tabs[0].item
        tabs.closeActive()
        compare(tabs.tabs.length, 0)
        compare(fakePlaylist.stops, 1)
    }
}
