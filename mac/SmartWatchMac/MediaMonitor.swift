import Foundation
import AppKit

// ============================================================================
// MediaMonitor.swift — reads macOS "Now Playing" state
// ============================================================================
// Multi-source media monitor:
//   1. Listens to distributed notifications from Apple Music & Spotify
//   2. Queries Apple Music and Spotify via lightweight NSAppleScript
//   3. Falls back to MRMediaRemote (Control Center) if available
//   4. Periodic polling (every 3 s) ensures sync even if an event was missed

// MARK: - NowPlayingInfo

enum ScriptPlayer: String, CaseIterable {
    case music = "Music", spotify = "Spotify"
    var bundleIdentifier: String { self == .music ? "com.apple.Music" : "com.spotify.client" }
}

struct NowPlayingInfo: Equatable {
    var title: String?
    var artist: String?
    var album: String?
    var isPlaying: Bool = false
    var player: ScriptPlayer?

    static func preferred(_ candidates: [NowPlayingInfo], previous: ScriptPlayer?) -> NowPlayingInfo? {
        let available = candidates.filter { !($0.title ?? "").isEmpty }
        let playing = available.filter { $0.isPlaying }
        let pool = playing.isEmpty ? available : playing
        return pool.first(where: { previous != nil && $0.player == previous }) ?? pool.first
    }

    static func resolved(_ candidates: [NowPlayingInfo], remote: NowPlayingInfo,
                         previous: ScriptPlayer?) -> NowPlayingInfo {
        // Match the system command destination when several apps are playing.
        if remote.isPlaying, !(remote.title ?? "").isEmpty {
            var result = remote
            result.player = candidates.first(where: {
                $0.title == remote.title && $0.artist == remote.artist
            })?.player
            return result
        }
        return preferred(candidates, previous: previous) ?? remote
    }
}

// A successful system command must never be followed by a second toggle/skip.
enum MediaControl {
    static func send(remote: () -> Bool, fallback: () -> Void) {
        if !remote() { fallback() }
    }
}

// At most one refresh is running and one follow-up is requested. Slow providers
// cannot grow a queue or continually invalidate otherwise useful results.
final class RefreshGate {
    private(set) var running = false
    private(set) var pending = false
    func request() -> Bool {
        if running { pending = true; return false }
        running = true
        return true
    }
    func finish() -> Bool {
        if pending { pending = false; return true }
        running = false
        return false
    }
}

// MARK: - MediaMonitor

final class MediaMonitor {

    static let shared = MediaMonitor()

    private(set) var currentInfo = NowPlayingInfo()
    var onMediaChanged: (() -> Void)?

    private var pollTimer: Timer?
    private let refreshGate = RefreshGate()
    private var debounceWork: DispatchWorkItem?
    private let queryQueue = DispatchQueue(label: "com.smartwatch.mediamonitor", qos: .utility)
    private let controlQueue = DispatchQueue(label: "com.smartwatch.mediacontrol", qos: .userInitiated)

    // AppleScript lists preserve track names containing delimiter characters.
    private func query(_ player: ScriptPlayer) -> NowPlayingInfo? {
        guard !NSRunningApplication.runningApplications(withBundleIdentifier: player.bundleIdentifier).isEmpty else {
            return nil
        }
        let source = """
        with timeout of 2 seconds
            if application "\(player.rawValue)" is running then
                tell application "\(player.rawValue)"
                    return {artist of current track, name of current track, album of current track, player state as string}
                end tell
            end if
        end timeout
        """
        var error: NSDictionary?
        guard let result = NSAppleScript(source: source)?.executeAndReturnError(&error),
              error == nil, result.numberOfItems == 4 else { return nil }
        let state = result.atIndex(4)?.stringValue?.lowercased() ?? ""
        return NowPlayingInfo(title: result.atIndex(2)?.stringValue,
                              artist: result.atIndex(1)?.stringValue,
                              album: result.atIndex(3)?.stringValue,
                              isPlaying: state == "playing" || state == "kpsp", player: player)
    }

    func sendCommand(_ command: MRCommand) {
        let player = currentInfo.player
        controlQueue.async {
            MediaControl.send(remote: { MediaRemote.sendCommand(command) }, fallback: {
                guard let player = player else { return }
                let action: String
                switch command {
                case .play: action = "play"
                case .pause: action = "pause"
                case .togglePlayPause: action = "playpause"
                case .nextTrack: action = "next track"
                case .previousTrack: action = "previous track"
                }
                let source = """
                with timeout of 2 seconds
                    if application "\(player.rawValue)" is running then
                        tell application "\(player.rawValue)" to \(action)
                    end if
                end timeout
                """
                var error: NSDictionary?
                NSAppleScript(source: source)?.executeAndReturnError(&error)
                if error != nil { NSLog("[MediaMonitor] Control unavailable; check Automation permission") }
            })
        }
    }

    func start() {
        // Register for system distributed notifications from Apple Music & Spotify
        DistributedNotificationCenter.default().addObserver(
            self,
            selector: #selector(handlePlayerNotification),
            name: NSNotification.Name("com.apple.Music.playerInfo"),
            object: nil
        )
        DistributedNotificationCenter.default().addObserver(
            self,
            selector: #selector(handlePlayerNotification),
            name: NSNotification.Name("com.spotify.client.PlaybackStateChanged"),
            object: nil
        )

        // Also register with MediaRemote
        MediaRemote.startReceivingRemoteCommands()
        NotificationCenter.default.addObserver(
            self,
            selector: #selector(handlePlayerNotification),
            name: NSNotification.Name("kMRMediaRemoteNowPlayingInfoDidChangeNotification"),
            object: nil
        )

        // Poll every 3 seconds
        pollTimer = Timer.scheduledTimer(withTimeInterval: 3.0, repeats: true) { [weak self] _ in
            self?.refresh()
        }

        refresh()
    }

    @objc private func handlePlayerNotification(_ notif: Notification) {
        debounceWork?.cancel()
        let work = DispatchWorkItem { [weak self] in self?.refresh() }
        debounceWork = work
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.1, execute: work)
    }

    func refresh() {
        guard refreshGate.request() else { return }
        performRefresh()
    }

    private func performRefresh() {
        queryQueue.async { [weak self] in
            guard let self = self else { return }
            let candidates = ScriptPlayer.allCases.compactMap { self.query($0) }
            DispatchQueue.main.async { [self] in
                // MediaRemote returns nil on timeout: Music/Spotify results remain
                // useful independently of the private framework's callback behavior.
                MediaRemote.getNowPlayingInfo { [weak self] info in
                    guard let self = self else { return }
                    var remote = NowPlayingInfo()
                    if let info = info {
                        remote.title = info["kMRMediaRemoteNowPlayingInfoTitle"] as? String
                        remote.artist = info["kMRMediaRemoteNowPlayingInfoArtist"] as? String
                        remote.album = info["kMRMediaRemoteNowPlayingInfoAlbum"] as? String
                        remote.isPlaying = (info["kMRMediaRemoteNowPlayingInfoPlaybackRate"] as? Double ?? 0) > 0
                    }
                    self.updateIfChanged(NowPlayingInfo.resolved(candidates, remote: remote,
                                                                previous: self.currentInfo.player))
                    if self.refreshGate.finish() { self.performRefresh() }
                }
            }
        }
    }

    private func updateIfChanged(_ newInfo: NowPlayingInfo) {
        // Refresh results and MediaRemote callbacks arrive on the main queue.
        guard newInfo != currentInfo else { return }
        currentInfo = newInfo
        NSLog("[MediaMonitor] Media state changed (playing: \(newInfo.isPlaying))")
        onMediaChanged?()
    }
}
