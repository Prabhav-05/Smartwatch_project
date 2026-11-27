import Foundation

@main
enum RegressionTests {
    static func main() {
        testSingleCommand()
        testPlayerSelection()
        testWatchIdentity()
        testMediaMessages()
        testReadiness()
        testCoalescing()
        print("All Mac media regression tests passed.")
    }

    static func testReadiness() {
        let info = WatchInfo.parse("INFO|2|ab12cd34|15")!
        precondition(WatchInfo.parse("INFO|1|ab12cd34|15") == nil)
        precondition(WatchInfo.parse("INFO|2|notahash|15") == nil)
        precondition(WatchInfo.parse("INFO|2|ab12cd34|-1") == nil)
        var state = WatchReadiness()
        state.reset()
        let oldGeneration = state.generation
        state.receivedInfo(info, generation: oldGeneration)
        precondition(!state.ready) // firmware INFO can race the write callback
        state.wroteHello(generation: oldGeneration)
        precondition(state.ready)
        state.reset()
        state.wroteHello(generation: oldGeneration)
        state.receivedInfo(info, generation: oldGeneration)
        precondition(!state.ready && state.info == nil) // late callbacks cannot revive an old session
        state.wroteHello(generation: state.generation)
        precondition(!state.ready) // successful ATT alone does not identify a peer
        state.receivedInfo(info, generation: state.generation)
        precondition(state.ready)
    }

    static func testCoalescing() {
        let gate = RefreshGate()
        precondition(gate.request())
        for _ in 0..<100 { precondition(!gate.request()) }
        precondition(gate.running && gate.pending)
        precondition(gate.finish()) // exactly one follow-up, even after a notification burst
        precondition(gate.running && !gate.pending)
        precondition(!gate.finish() && !gate.running)
        precondition(gate.request())
        let completion = SingleCompletion()
        precondition(completion.take())
        precondition(!completion.take()) // callback after deadline never publishes twice
    }

    static func testSingleCommand() {
        for accepted in [true, false] {
            var remoteCalls = 0
            var fallbackCalls = 0
            MediaControl.send(remote: {
                remoteCalls += 1
                return accepted
            }, fallback: { fallbackCalls += 1 })
            precondition(remoteCalls == 1)
            precondition(fallbackCalls == (accepted ? 0 : 1))
        }
    }

    static func testPlayerSelection() {
        let music = NowPlayingInfo(title: "Music song", artist: "A", player: .music)
        let spotify = NowPlayingInfo(title: "Spotify song", artist: "B", isPlaying: true, player: .spotify)
        precondition(NowPlayingInfo.preferred([music, spotify], previous: .music) == spotify)
        precondition(NowPlayingInfo.preferred([spotify, music], previous: .music) == spotify)
        precondition(NowPlayingInfo.preferred([NowPlayingInfo()], previous: nil) == nil)

        var pausedSpotify = spotify
        pausedSpotify.isPlaying = false
        precondition(NowPlayingInfo.preferred([music, pausedSpotify], previous: .spotify) == pausedSpotify)
        var playingMusic = music
        playingMusic.isPlaying = true
        let remote = NowPlayingInfo(title: spotify.title, artist: spotify.artist, isPlaying: true)
        // Follow the system's active player even with two apps playing.
        precondition(NowPlayingInfo.resolved([playingMusic, spotify], remote: remote, previous: .music).player == .spotify)
        let browser = NowPlayingInfo(title: "Browser video", isPlaying: true)
        precondition(NowPlayingInfo.resolved([music, pausedSpotify], remote: browser, previous: .music) == browser)
        precondition(NowPlayingInfo.resolved([music, spotify], remote: NowPlayingInfo(), previous: .music) == spotify)
        precondition(NowPlayingInfo.resolved([], remote: NowPlayingInfo(), previous: .music) == NowPlayingInfo())
    }

    static func testWatchIdentity() {
        let watch = UUID()
        let keyboard = UUID()
        precondition(!WatchProtocol.isWatch(identifier: keyboard, name: "Keyboard", hasWatchService: false, savedIdentifier: watch))
        precondition(!WatchProtocol.isWatch(identifier: keyboard, name: nil, hasWatchService: false, savedIdentifier: nil))
        precondition(WatchProtocol.isWatch(identifier: watch, name: nil, hasWatchService: false, savedIdentifier: watch))
        precondition(WatchProtocol.isWatch(identifier: watch, name: nil, hasWatchService: true, savedIdentifier: nil))
        precondition(WatchProtocol.isWatch(identifier: watch, name: "Prabhav's Smartwatch", hasWatchService: false, savedIdentifier: nil))
    }

    static func testMediaMessages() {
        precondition(WatchProtocol.mediaMessage(artist: "Artist", title: "Title", playing: true, maxBytes: 240) == "MEDIA|Artist|Title|1")
        precondition(WatchProtocol.mediaMessage(artist: "", title: "", playing: false, maxBytes: 9) == "MEDIA|||0")
        precondition(WatchProtocol.mediaMessage(artist: "", title: "", playing: false, maxBytes: 8) == nil)
        let inputs = [
            (String(repeating: "a", count: 80), String(repeating: "t", count: 200)),
            (String(repeating: "🎵界é|", count: 100), String(repeating: "👨‍👩‍👧‍👦é|", count: 100)),
            ("", String(repeating: "T", count: 1000)),
            ("Artist|Guest", "Title|Remix")
        ]
        for limit in 9...512 {
            for (artist, title) in inputs {
                for playing in [true, false] {
                    let message = WatchProtocol.mediaMessage(artist: artist, title: title, playing: playing, maxBytes: limit)!
                    let data = Data(message.utf8)
                    precondition(data.count <= min(limit, 240))
                    precondition(String(data: data, encoding: .utf8) == message)
                    let fields = message.split(separator: "|", omittingEmptySubsequences: false)
                    precondition(fields.count == 4 && fields[0] == "MEDIA")
                    precondition(fields[3] == (playing ? "1" : "0"))
                }
            }
        }
    }
}
