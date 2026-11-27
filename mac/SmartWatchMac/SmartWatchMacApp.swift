import SwiftUI
import AppKit

// ============================================================================
// SmartWatchMacApp.swift — App entry point
// ============================================================================
// Menubar-only app (LSUIElement = YES in Info.plist).
// The menubar icon shows the connection state.

@main
struct SmartWatchMacApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) var appDelegate

    var body: some Scene {
        // No windows — pure menubar app.
        Settings { EmptyView() }
    }
}

// MARK: - AppDelegate

class AppDelegate: NSObject, NSApplicationDelegate {
    var statusItem: NSStatusItem?
    var popover: NSPopover?
    let bleManager = WatchBLEManager.shared
    let mediaMonitor = MediaMonitor.shared

    func applicationDidFinishLaunching(_ notification: Notification) {
        // Hide dock icon (also set LSUIElement=YES in Info.plist for clean behavior).
        NSApp.setActivationPolicy(.accessory)
        ProcessInfo.processInfo.disableAutomaticTermination("SmartWatch BLE Background Connection")
        ProcessInfo.processInfo.disableSuddenTermination()

        setupMenubar()
        bleManager.start()
        mediaMonitor.start()

        // Forward media state to the watch whenever it changes.
        mediaMonitor.onMediaChanged = { [weak self] in
            self?.bleManager.sendMediaState()
        }
        // Forward watch button commands to the system.
        bleManager.onWatchCommand = { [weak self] cmd in
            self?.handleWatchCommand(cmd)
        }
        // Update menubar icon on connection state changes.
        bleManager.onConnectionStateChanged = { [weak self] in
            DispatchQueue.main.async { self?.updateMenubarIcon() }
        }
    }

    // MARK: - Menubar

    private func setupMenubar() {
        statusItem = NSStatusBar.system.statusItem(withLength: NSStatusItem.variableLength)
        updateMenubarIcon()

        let menu = NSMenu()
        menu.addItem(NSMenuItem(title: WatchProtocol.deviceName, action: nil, keyEquivalent: ""))
        menu.addItem(NSMenuItem.separator())
        let statusItem2 = NSMenuItem(title: "Not connected", action: nil, keyEquivalent: "")
        statusItem2.tag = 1
        menu.addItem(statusItem2)
        menu.addItem(NSMenuItem.separator())
        menu.addItem(NSMenuItem(title: "Quit", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q"))
        statusItem?.menu = menu

        // Update the status item text periodically.
        Timer.scheduledTimer(withTimeInterval: 2.0, repeats: true) { [weak self] _ in
            DispatchQueue.main.async { self?.updateMenuText() }
        }
    }

    private func updateMenubarIcon() {
        let iconName = bleManager.isConnected ? "applewatch.radiowaves.left.and.right" : "applewatch.slash"
        if let button = statusItem?.button {
            button.image = NSImage(systemSymbolName: iconName, accessibilityDescription: WatchProtocol.deviceName)
            button.toolTip = WatchProtocol.deviceName
        }
    }

    private func updateMenuText() {
        guard let menu = statusItem?.menu,
              let item = menu.item(withTag: 1) else { return }
        if bleManager.isConnected {
            let info = mediaMonitor.currentInfo
            if let title = info.title, !title.isEmpty {
                let artist = info.artist ?? ""
                item.title = artist.isEmpty ? title : "\(artist) — \(title)"
            } else {
                item.title = bleManager.statusText
            }
        } else {
            item.title = bleManager.statusText
        }
    }

    // MARK: - Watch command handling

    private func handleWatchCommand(_ cmd: UInt8) {
        NSLog("[App] Watch command received: \(cmd)")
        switch cmd {
        case WatchProtocol.CMD_PLAY_PAUSE:
            mediaMonitor.sendCommand(.togglePlayPause)
        case WatchProtocol.CMD_NEXT_TRACK:
            mediaMonitor.sendCommand(.nextTrack)
        case WatchProtocol.CMD_PREV_TRACK:
            mediaMonitor.sendCommand(.previousTrack)
        default:
            break
        }
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.3) { [weak self] in
            self?.mediaMonitor.refresh()
        }
    }

}
