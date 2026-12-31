import ActivityKit
import AVFAudio
import MediaPlayer
import UIKit
import XCTest
@testable import Kiste

/// The app itself, connected to server.py: what its buttons do, as the widget, Siri and a headset use them. test.sh connects it and allows the microphone.
@MainActor final class LiveTest: XCTestCase {
    private let live = Kiste.Live.shared
    private let answer = "At the beginning of May. They stay until August. Then they fly to Africa."

    override func setUp() async throws {
        continueAfterFailure = false
        try await until("connected") { $0.server != nil }
        await live.act("mode:ask")
        await live.act("stop")
        try await until("ready") { !$0.busy && $0.mode == "ask" }
    }

    override func tearDown() async throws {
        if live.now.busy { await live.act("stop") }
        try await until("ready") { !$0.busy }
    }

    private func until(_ what: String, _ seconds: Double = 20, _ yes: (Kiste.Glance) -> Bool) async throws {
        let end = Date.now + seconds
        while !yes(live.now) {
            if Date.now > end { XCTFail("\(what): still not. \(live.now)"); throw CancellationError() }
            try await Task.sleep(for: .milliseconds(50))
        }
    }

    func testAskPauseAndGoOn() async throws {
        _ = try await Kiste.TalkIntent(.ask).perform()
        XCTAssertTrue(live.now.listening)
        XCTAssertNotNil(live.now.since)
        try await Task.sleep(for: .seconds(1.2))
        _ = try await Kiste.TalkIntent().perform() // the second time it sends
        XCTAssertFalse(live.now.listening)
        try await until("it speaks") { $0.speaks }
        XCTAssertEqual(live.now.question, "When do the swifts come back?")
        _ = try await Kiste.ActIntent("pause").perform()
        try await until("it waits") { $0.paused }
        _ = try await Kiste.ActIntent("pause").perform()
        try await until("it goes on") { !$0.paused }
        try await until("it is done", 40) { $0.state == "done" }
        XCTAssertEqual(live.now.text, answer)
        XCTAssertEqual(Kiste.Glance.read().text, answer) // the widget can see it
        XCTAssertEqual(MPNowPlayingInfoCenter.default().playbackState, .paused)

        _ = try await Kiste.ReadIntent().perform()
        try await until("once more") { $0.speaks }
        _ = try await Kiste.ActIntent("stop").perform()
        try await until("silent") { !$0.busy }
        _ = try await Kiste.ActIntent("new").perform()
        try await until("a new one") { $0.fresh && $0.text.isEmpty }
    }

    func testAQuestionAsText() async throws {
        let ask = Kiste.AskIntent()
        ask.question = "When?"
        _ = try await ask.perform()
        try await until("the answer") { $0.speaks }
    }

    func testDictatedIntoTheClipboard() async throws {
        _ = try await Kiste.TalkIntent(.dictation).perform()
        XCTAssertTrue(live.now.listening && live.now.mode == "dictation")
        try await Task.sleep(for: .seconds(1.2))
        _ = try await Kiste.ActIntent("talk").perform()
        try await until("written down") { $0.state == "done" }
        XCTAssertEqual(live.now.text, "Please bring some milk.")
        XCTAssertTrue(UIPasteboard.general.hasStrings)
    }

    func testAMeeting() async throws {
        let begun = await live.talk(.meeting)
        XCTAssertTrue(begun && live.now.recording)
        try await Task.sleep(for: .seconds(2))
        _ = await live.talk(nil)
        XCTAssertFalse(live.now.recording)
    }

    /// The button of AirPods means "mute" to the system while somebody talks. To us: that was all.
    func testMutedMeansSend() async throws {
        await live.talkInFront(.ask)
        XCTAssertTrue(live.now.listening)
        try await Task.sleep(for: .seconds(1.2))
        for yes in [false, true] {
            XCTAssertTrue(live.now.listening)
            NotificationCenter.default.post(name: AVAudioApplication.inputMuteStateChangeNotification, object: nil, userInfo: [AVAudioApplication.muteStateKey: yes])
        }
        try await until("it is sent") { !$0.listening }
        try await until("it speaks") { $0.speaks }
    }

    func testTheButtonOfAHeadset() async throws {
        Kiste.Headset.once()
        try await until("it listens") { $0.listening }
        try await Task.sleep(for: .seconds(1.2))
        Kiste.Headset.once()
        try await until("it speaks") { $0.speaks }
        Kiste.Headset.once()
        try await until("it waits") { $0.paused }
        Kiste.Headset.twice()
        try await until("the next question") { $0.listening }
    }

    func testPagesOfALongAnswer() async throws {
        _ = try await Kiste.PageIntent(2).perform()
        XCTAssertEqual(Kiste.Glance.page, 2)
        // Another question begins at the front again
        var news = live.now
        news.question = "Another one"
        news.answer = ["Yes."]
        live.changed(news)
        XCTAssertEqual(Kiste.Glance.page, 0)
        XCTAssertEqual(Kiste.Glance.read().question, "Another one")
        await live.act("home")
    }

    /// Without a server only the window can go on.
    func testNoServer() async throws {
        let before = live.now
        var none = before
        none.server = nil
        live.changed(none)
        let begun = await live.talk(.ask)
        XCTAssertFalse(begun)
        await live.talkInFront(nil)
        XCTAssertFalse(live.now.busy)
        live.changed(before)
    }

    /// What is on the Lock Screen goes away again if nothing came of it.
    func testNothingIsLeftOnTheLockScreen() async throws {
        _ = await live.talk(.ask)
        XCTAssertTrue(live.now.listening)
        await live.act("stop")
        try await until("thrown away") { !$0.busy }
        try await Task.sleep(for: .seconds(5))
        XCTAssertTrue(Activity<Kiste.KisteAttributes>.activities.allSatisfy { $0.activityState != .active })
    }

    func testWhatSiriKnows() {
        XCTAssertEqual(Kiste.KisteShortcuts.appShortcuts.count, 2)
    }
}
