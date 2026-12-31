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
        let app = start()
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
        sleep(3)
        shot("5 paused")
        tap(["Pause"])
        sleep(16)
        shot("6 done")
        XCTAssertNotEqual(app.state, .runningForeground)
    }

    /// Everything else the widget can do.
    func testRest() {
        let app = start()
        tap(["Diktat", "Dictate"])
        sleep(4) // the app has to start first, until then the system swallows every tap
        tap(["Sprechen", "Talk"])
        sleep(2)
        shot("1 dictating")
        tap(["Tippen zum Senden", "Tap to send"])
        sleep(3)
        shot("2 copied")
        // The test may not read the clipboard: xcrun simctl pbpaste booted
        tap(["Meeting"])
        sleep(1)
        tap(["Sprechen", "Talk"])
        sleep(3)
        shot("3 meeting")
        tap(["Meeting läuft", "Meeting is being recorded"])
        sleep(2)
        tap(["Fragen", "Ask"])
        sleep(1)
        tap(["Nächster Server", "Next server"])
        sleep(1)
        tap(["Letzte Antwort nochmal vorlesen", "Read the last answer again"])
        sleep(3)
        shot("4 again")
        XCTAssertNotEqual(app.state, .runningForeground)
        XCUIDevice.shared.perform(NSSelectorFromString("pressLockButton"))
        sleep(1)
        XCUIDevice.shared.press(.home)
        sleep(2)
        shot("5 locked")
        home.swipeUp()
        XCUIDevice.shared.press(.home)
    }

    /// The first time the system has to ask, and only the app can. Before: xcrun simctl privacy booted reset microphone io.github.manusoftai.kiste
    func testFirst() {
        let app = start()
        tap(["Sprechen", "Talk"])
        XCTAssertTrue(app.wait(for: .runningForeground, timeout: 8))
        let yes = first(home.buttons, ["Erlauben", "Allow", "OK"])
        XCTAssertTrue(yes.waitForExistence(timeout: 5))
        shot("1 asks")
        yes.tap()
        sleep(3)
        shot("2 listening")
        XCUIDevice.shared.press(.home)
        sleep(2)
        shot("3 goes on")
        tap(["Tippen zum Senden", "Tap to send"])
        sleep(1)
    }

    /// The page of `kiste phone` hands over the connection, whether the app runs already or not. Nothing is connected here.
    func testLink() {
        let app = start()
        for (i, address) in ["http://10.0.0.9:10041", "http://10.0.0.8:10041"].enumerated() {
            XCUIDevice.shared.system.open(URL(string: "kiste://connect?link=" + (address + "#tok").addingPercentEncoding(withAllowedCharacters: .alphanumerics)!)!)
            let yes = first(home.buttons, ["Öffnen", "Open"])
            if yes.waitForExistence(timeout: 4) { yes.tap() }
            XCTAssertTrue(app.staticTexts[address].waitForExistence(timeout: 8), address)
            shot("\(i + 1) link")
        }
        app.terminate()
    }

    /// The widget wears what the window wears.
    func testDesigns() {
        let app = start()
        for (i, names) in [["Petrol", "Teal"], ["Papier", "Paper"], ["Terminal"], ["Neuronales Netz", "Neural net"], ["Sonnenuntergang", "Sunset"]].enumerated() {
            app.activate()
            sleep(2)
            for wanted in [["Einstellungen", "Settings"], ["Design"], names] {
                let one = app.webViews.descendants(matching: .any).matching(NSPredicate(format: "label IN %@", wanted)).firstMatch
                XCTAssertTrue(one.waitForExistence(timeout: 4), "\(wanted)")
                one.tap()
            }
            sleep(1)
            app.terminate() // back on the page with the widgets
            sleep(2)
            shot("\(i + 1) \(names[0])")
        }
    }

    private func start() -> XCUIApplication {
        let app = XCUIApplication(bundleIdentifier: "io.github.manusoftai.kiste")
        app.launch() // after an update the widget looks the same until the app has run once
        sleep(2)
        XCUIDevice.shared.press(.home)
        sleep(1)
        app.terminate()
        XCUIDevice.shared.press(.home)
        home.swipeLeft()
        sleep(1)
        return app
    }

    private func tap(_ names: [String]) {
        let all = home.buttons.matching(NSPredicate(format: "label IN %@", names)).allElementsBoundByIndex
        let one = all.first { $0.isHittable }
        XCTAssertNotNil(one, "\(names)")
        one?.tap()
    }
}
