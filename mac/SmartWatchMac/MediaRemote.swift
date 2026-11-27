import Foundation

// ============================================================================
// MediaRemote.swift — MRMediaRemote dynamic bridge
// ============================================================================
// MRMediaRemote is a private framework on macOS used by Control Center.
// We dlopen() it at runtime and look up the functions we need.
// This avoids a hard link dependency and works with Hardened Runtime.
//
// Functions used:
//   MRMediaRemoteGetNowPlayingInfo(queue, handler)
//     → calls handler with [String: Any] of Now Playing metadata
//   MRMediaRemoteSendCommand(command, userInfo)
//     → sends a media key command to the current player
//   MRMediaRemoteRegisterForNowPlayingNotifications(queue)
//     → starts posting kMRMediaRemoteNowPlayingInfoDidChangeNotification
//
// Command codes (MRMediaRemoteCommand):
//   play = 0, pause = 1, togglePlayPause = 2, nextTrack = 4, previousTrack = 5

private let framework: UnsafeMutableRawPointer? = {
    let path = "/System/Library/PrivateFrameworks/MediaRemote.framework/MediaRemote"
    let ptr = dlopen(path, RTLD_NOW)
    NSLog("[MediaRemote] dlopen ptr: \(String(describing: ptr))")
    return ptr
}()

private typealias MRGetNowPlayingInfo = @convention(c) (DispatchQueue, @escaping ([String: Any]?) -> Void) -> Void
private typealias MRSendCommand       = @convention(c) (UInt32, AnyObject?) -> Bool
private typealias MRRegisterForNotif  = @convention(c) (DispatchQueue) -> Void

private let _getNowPlayingInfo: MRGetNowPlayingInfo? = {
    guard let framework = framework, let sym = dlsym(framework, "MRMediaRemoteGetNowPlayingInfo") else { return nil }
    return unsafeBitCast(sym, to: MRGetNowPlayingInfo.self)
}()

private let _sendCommand: MRSendCommand? = {
    guard let framework = framework, let sym = dlsym(framework, "MRMediaRemoteSendCommand") else { return nil }
    return unsafeBitCast(sym, to: MRSendCommand.self)
}()

private let _registerForNotif: MRRegisterForNotif? = {
    guard let framework = framework, let sym = dlsym(framework, "MRMediaRemoteRegisterForNowPlayingNotifications") else { return nil }
    return unsafeBitCast(sym, to: MRRegisterForNotif.self)
}()

// MARK: - Public MediaRemote wrapper

enum MRCommand: UInt32 {
    case play              = 0
    case pause             = 1
    case togglePlayPause   = 2
    case nextTrack         = 4
    case previousTrack     = 5
}

// Main-queue callbacks and their deadline share this one-shot gate.
final class SingleCompletion {
    private var completed = false
    func take() -> Bool {
        guard !completed else { return false }
        completed = true
        return true
    }
}

enum MediaRemote {
    static func getNowPlayingInfo(handler: @escaping ([String: Any]?) -> Void) {
        guard let fn = _getNowPlayingInfo else { handler(nil); return }
        let completion = SingleCompletion()
        let timeout = DispatchWorkItem {
            if completion.take() { handler(nil) }
        }
        DispatchQueue.main.asyncAfter(deadline: .now() + 1, execute: timeout)
        fn(DispatchQueue.main) { info in
            guard completion.take() else { return }
            timeout.cancel()
            handler(info)
        }
    }

    @discardableResult
    static func sendCommand(_ cmd: MRCommand) -> Bool {
        return _sendCommand?(cmd.rawValue, nil) ?? false
    }

    static func startReceivingRemoteCommands() {
        _registerForNotif?(DispatchQueue.main)
    }
}
