import XCTest

/// Puts the widget onto the Home Screen of the simulator and uses it with a real finger. Needs the app connected to a server that answers.
final class Tour: XCTestCase {
    let home = XCUIApplication(bundleIdentifier: "com.apple.springboard")

    override func setUp() { continueAfterFailure = true }

    func shot(_ name: String) {
        let a = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        a.name = name
        a.lifetime = .keepAlways
        add(a)
    }

    func first(_ q: XCUIElementQuery, _ names: [String]) -> XCUIElement {
        q.matching(NSPredicate(format: "label IN %@", names)).firstMatch
    }

    func testAddWidgets() {
        XCUIDevice.shared.press(.home)
        XCUIDevice.shared.press(.home)
        home.swipeLeft()
        add(2) // small, medium, large
        sleep(1)
        shot("widgets")
    }

    private func add(_ swipes: Int) {
        home.coordinate(withNormalizedOffset: .init(dx: 0.5, dy: 0.72)).press(forDuration: 2)
        let edit = first(home.buttons, ["Edit", "Bearbeiten"])
        XCTAssertTrue(edit.waitForExistence(timeout: 5)); edit.tap()
        let new = first(home.buttons, ["Add Widget", "Widget hinzufügen"])
        XCTAssertTrue(new.waitForExistence(timeout: 5)); new.tap()
        let search = home.searchFields.firstMatch
        XCTAssertTrue(search.waitForExistence(timeout: 8)); search.tap(); search.typeText("Kiste")
        sleep(2)
        shot("gallery")
        let row = home.descendants(matching: .any).matching(NSPredicate(format: "label BEGINSWITH 'Kiste' AND NOT (elementType == 45)")).allElementsBoundByIndex.last { $0.isHittable }
        row?.tap()
        sleep(2)
        for _ in 0..<swipes { home.swipeLeft(); sleep(1) }
        shot("choice \(swipes)")
        home.buttons.matching(NSPredicate(format: "label CONTAINS 'Add Widget' OR label CONTAINS 'Widget hinzufügen'")).firstMatch.tap()
        sleep(1)
        first(home.buttons, ["Done", "Fertig"]).tap()
        sleep(1)
    }

    /// Only the finger and the widget: the app must not come to the front.
    func testAsk() {
        let app = XCUIApplication(bundleIdentifier: "io.github.manusoftai.kiste")
        app.launch() // after an update the widget looks the same until the app has run once
        sleep(3)
        shot("0 app")
        XCUIDevice.shared.press(.home)
        sleep(1)
        app.terminate()
        XCUIDevice.shared.press(.home)
        home.swipeLeft()
        sleep(1)
        shot("1 ready")
        tap(["Sprechen", "Talk"])
        sleep(3)
        shot("2 listening")
        print("STATE", app.state.rawValue)
        XCTAssertNotEqual(app.state, .runningForeground)
        tap(["Tippen zum Senden", "Tap to send"])
        sleep(1)
        shot("3 thinking")
        sleep(5)
        shot("4 speaking")
        tap(["Pause"])
        sleep(1)
        shot("5 paused")
        tap(["Pause"])
        sleep(16)
        shot("6 done")
        XCTAssertNotEqual(app.state, .runningForeground)
    }

    private func tap(_ names: [String]) {
        let all = home.buttons.matching(NSPredicate(format: "label IN %@", names)).allElementsBoundByIndex
        let one = all.first { $0.isHittable }
        XCTAssertNotNil(one, "\(names)")
        one?.tap()
    }
}
