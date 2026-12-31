import AVFAudio
import MediaPlayer

/// The button of the AirPods, or of any other headset. The system gives it to whoever has played sound last, so it is ours after an answer
/// until some music plays. While somebody talks it means "mute" to the system, and to us: that was all, send it.
@MainActor
enum Headset {
    static func watch() {
        let center = MPRemoteCommandCenter.shared()
        for press in [center.togglePlayPauseCommand, center.playCommand, center.pauseCommand] {
            press.addTarget { _ in once(); return .success }
        }
        center.nextTrackCommand.addTarget { _ in twice(); return .success } // pressed twice
        NotificationCenter.default.addObserver(forName: AVAudioApplication.inputMuteStateChangeNotification, object: nil, queue: .main) { news in
            guard news.userInfo?[AVAudioApplication.muteStateKey] as? Bool == true else { return }
            MainActor.assumeIsolated {
                try? AVAudioApplication.shared.setInputMuted(false) // or the next recording would be silent
                if Live.shared.now.listening { Task { _ = await Live.shared.talk(nil) } }
            }
        }
    }

    /// Speaks: pause and go on. Otherwise: talk, and send.
    private static func once() {
        Task {
            if Live.shared.now.speaks { await Live.shared.act("pause") } else { _ = await Live.shared.talk(nil) }
        }
    }

    /// The next question, also in the middle of an answer.
    private static func twice() {
        Task { _ = await Live.shared.talk(nil) }
    }

    /// Without this the system does not know that we are the one who plays.
    static func shows(_ g: Glance) {
        guard g.speaks || g.state == "done" else { return }
        let center = MPNowPlayingInfoCenter.default()
        center.nowPlayingInfo = [MPMediaItemPropertyTitle: g.question.isEmpty ? "Kiste" : g.question, MPMediaItemPropertyArtist: "Kiste",
                                 MPNowPlayingInfoPropertyPlaybackRate: g.speaks && !g.paused ? 1.0 : 0.0]
        center.playbackState = g.speaks && !g.paused ? .playing : .paused
    }
}
