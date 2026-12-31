import SwiftUI
import WidgetKit
import XCTest

/// What is shown for everything the Kiste can say: sentences, pages, designs, and every widget in every state. The widget is a program of its own,
/// so its files are part of these tests.
final class PartsTest: XCTestCase {
    private let answer = ["One.", "Two.", "Three."]

    private func text(_ r: LocalizedStringResource?) -> String? { r.map { String(localized: $0) } }

    private func glance(_ change: (inout Glance) -> Void) -> Glance {
        var g = Glance()
        change(&g)
        return g
    }

    func testWhatItSays() {
        func says(_ want: LocalizedStringResource, _ change: (inout Glance) -> Void, line: UInt = #line) {
            XCTAssertEqual(text(glance(change).says), text(want), line: line)
        }
        says("Ask") { _ in }
        for (state, want) in [("listening", "Tap to send"), ("sending", "Sending"), ("thinking", "Thinking"), ("writing", "Writing it down"), ("speaking", "Speaking")] as [(String, LocalizedStringResource)] {
            says(want) { $0.state = state }
        }
        says("Paused") { $0.state = "speaking"; $0.paused = true }
        says("New conversation") { $0.fresh = true }
        says("Kids") { $0.mode = "kids" }
        says("Dictate") { $0.mode = "dictation" }
        says("Copied") { $0.mode = "dictation"; $0.state = "done" }
        says("Record a meeting") { $0.mode = "meeting" }
        says("Meeting is being recorded") { $0.meeting.phase = "recording" }
        for (error, want) in [("microphone", "No microphone"), ("silent", "Heard nothing"), ("speaker", "No sound"), ("unreachable", "Server not reachable"), ("setup", "No server yet"),
                              ("token", "Connection no longer valid"), ("disk", "No space left"), ("something new", "That did not work")] as [(String, LocalizedStringResource)] {
            says(want) { $0.error = error; $0.state = "done" }
        }
        XCTAssertNil(Glance().trouble)
        // What went wrong with a meeting belongs to it
        XCTAssertEqual(text(glance { $0.mode = "meeting"; $0.meeting.error = "disk" }.trouble), text("No space left"))
        XCTAssertNil(glance { $0.meeting.error = "disk" }.trouble)
        for (place, want) in [("home", "At home"), ("work", "At work"), ("cloud", "Internet"), ("other", "Elsewhere")] as [(String, LocalizedStringResource)] {
            XCTAssertEqual(text(glance { $0.server = .init(place: place) }.place), text(want))
        }
    }

    func testOnlyWhatIsStillToCome() {
        var g = glance { $0.answer = answer; $0.part = 1 }
        XCTAssertEqual(g.ahead, "One. Two. Three.")
        g.state = "speaking"
        XCTAssertEqual(g.ahead, "Two. Three.")
        g.part = 9
        XCTAssertEqual(g.ahead, "Three.")
        g.answer = []
        XCTAssertEqual(g.ahead, "")
    }

    func testPages() {
        XCTAssertEqual(Glance.pages("", of: 10), [""])
        XCTAssertEqual(Glance.pages("short", of: 10), ["short"])
        XCTAssertEqual(Glance.pages("One sentence. Another one.", of: 20), ["One sentence.", "Another one."])
        XCTAssertEqual(Glance.pages("no sentence ends here", of: 14), ["no sentence", "ends here"])
        XCTAssertEqual(Glance.pages("Donaudampfschifffahrt", of: 10), ["Donaudampf", "schifffahr", "t"])
        let long = String(repeating: "This is one of many sentences. ", count: 40).trimmingCharacters(in: .whitespaces)
        let pages = Glance.pages(long, of: 115)
        XCTAssertTrue(pages.allSatisfy { !$0.isEmpty && $0.count <= 115 && $0.hasSuffix(".") })
        XCTAssertEqual(pages.joined(separator: " "), long)
    }

    func testWhatRustWrites() throws {
        // As `glance` in phone.rs
        let json = #"{"state":"speaking","dictation":false,"question":"Q","answer":["A."],"part":0,"error":"","detail":"","paused":false,"muted":true,"fresh":false,"unsent":false,"mode":"ask","design":"teal","server":{"name":"","place":"home","many":true},"quota":{"label":"5 h","used":0.37,"status":"allowed"},"meeting":{"phase":"idle","error":"","waiting":2}}"#
        let g = try JSONDecoder().decode(Glance.self, from: Data(json.utf8))
        XCTAssertTrue(g.speaks && g.busy && !g.waits && g.muted && g.server?.many == true && g.quota?.used == 0.37 && g.meeting.waiting == 2 && g.since == nil)
        let none = json.replacingOccurrences(of: #"{"label":"5 h","used":0.37,"status":"allowed"}"#, with: "null").replacingOccurrences(of: #"{"name":"","place":"home","many":true}"#, with: "null")
        XCTAssertNil(try JSONDecoder().decode(Glance.self, from: Data(none.utf8)).server)
    }

    func testOnTheLockScreen() {
        var g = glance { $0.state = "speaking"; $0.answer = answer; $0.part = 1; $0.question = String(repeating: "q", count: 500); $0.design = "teal" }
        var s = KisteAttributes.ContentState(g)
        XCTAssertTrue(s.text == "Two. Three." && s.question.count == 160 && s.busy && !s.trouble && s.mode == "ask" && s.design == "teal")
        g = glance { $0.dictation = true; $0.answer = [String(repeating: "a", count: 9000)]; $0.error = "silent"; $0.since = .distantPast }
        s = .init(g)
        XCTAssertTrue(s.mode == "dictation" && s.text.count == 700 && s.trouble && s.since == .distantPast)
        XCTAssertEqual(KisteAttributes.ContentState(glance { $0.meeting.phase = "recording" }).mode, "meeting")
        XCTAssertLessThan(try JSONEncoder().encode(s).count, 4096) // what the system takes
    }

    func testDesigns() {
        let ids = ["teal", "paper", "terminal", "neural", "sunset"]
        for id in ids {
            let look = Look.named(id)
            for color in ["bg", "fg", "dim", "card", "accent", "bad", "ink", "p0", "ring0"] { XCTAssertNotNil(look.colors[color], "\(id) \(color)") }
            XCTAssertEqual(look.looks["ask"]?.count, 4, id)
        }
        XCTAssertFalse(Look.named("paper").dark)
        XCTAssertTrue(Look.named("neural").dark && Look.named("terminal").mono && Look.named("terminal").square)
        XCTAssertEqual(Look.named("no such design").colors, Look.named("").colors)
        XCTAssertEqual(Look()("no such color"), .orange)
    }

    // ------------------------------------------------------------ every widget in every state: none may be empty or fail

    @MainActor private func draw(_ view: some View, _ size: CGSize, _ name: String) {
        let r = ImageRenderer(content: view.frame(width: size.width, height: size.height))
        guard let image = r.cgImage else { return XCTFail("\(name): no picture") }
        XCTAssertEqual(image.width, Int(size.width), name)
    }

    private var states: [(String, Glance)] {
        var all: [(String, Glance)] = []
        for (i, state) in ["ready", "listening", "sending", "thinking", "writing", "speaking", "done"].enumerated() {
            for mode in ["ask", "kids", "dictation", "meeting"] {
                all.append(("\(state) \(mode)", glance {
                    $0.state = state; $0.mode = mode; $0.since = .now; $0.muted = i % 2 == 0; $0.fresh = i == 6; $0.unsent = i == 0; $0.paused = mode == "kids"
                    if i > 4 { $0.question = "How many?"; $0.answer = [String(repeating: "A long sentence. ", count: mode == "ask" ? 60 : 2)] }
                    $0.server = .init(place: ["home", "work", "cloud", "other"][i % 4], many: true)
                    $0.quota = .init(label: "5 h", used: Double(i) / 5, status: i == 2 ? "rejected" : nil)
                }))
            }
        }
        return all + [("recording", glance { $0.meeting.phase = "recording"; $0.since = .now }), ("trouble", glance { $0.error = "unreachable"; $0.unsent = true })]
    }

    @MainActor func testOnTheHomeScreen() {
        for design in ["", "paper", "terminal"] {
            for (name, g) in states {
                var g = g
                g.design = design
                let look = Look.named(design)
                draw(Small(glance: g, look: look), .init(width: 158, height: 158), "small \(name)")
                draw(Medium(glance: g, look: look, page: 0), .init(width: 338, height: 158), "medium \(name)")
                draw(Large(glance: g, look: look, page: 1), .init(width: 338, height: 354), "large \(name)")
            }
        }
        let now = Now(date: .now, glance: Source.example, page: 0)
        draw(Home(now: now), .init(width: 338, height: 354), "home")
    }

    @MainActor func testBesideTheClock() {
        for (name, g) in states {
            for family in [WidgetFamily.accessoryInline, .accessoryRectangular, .accessoryCircular] {
                draw(Clockside(family: family, glance: g), .init(width: 160, height: 72), "\(family) \(name)")
            }
            draw(Beside(glance: g), .init(width: 160, height: 72), "beside \(name)")
            draw(AtWork(s: .init(g)), .init(width: 360, height: 160), "at work \(name)")
        }
    }

    func testWhatIsWrittenDownForTheWidget() {
        let g = glance { $0.question = "Kept?"; $0.answer = answer }
        g.write()
        XCTAssertEqual(Glance.read(), g)
        Glance.page = 3
        XCTAssertEqual(Glance.page, 3)
        Glance.page = 0
        Glance().write()
    }
}
