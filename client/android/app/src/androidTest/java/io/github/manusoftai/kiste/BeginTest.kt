package io.github.manusoftai.kiste

import android.view.KeyEvent
import androidx.test.ext.junit.runners.AndroidJUnit4
import io.github.manusoftai.kiste.Phone.find
import io.github.manusoftai.kiste.Phone.sees
import io.github.manusoftai.kiste.Phone.tap
import io.github.manusoftai.kiste.Phone.until
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

/** A phone that has never seen the Kiste: tests/android/run.sh clears it before. What it leaves behind, [AppTest] goes on with. */
@RunWith(AndroidJUnit4::class)
class BeginTest {
    @Test fun from_the_link_to_the_first_answer() = Server().use { server ->
        assertFalse(Live.now.connected || Live.mayListen() || Live.ready())
        assertEquals(R.string.ask, Live.now.says)

        // Whoever opens a link sees first where it leads
        Phone.window(Server.LINK)
        assertTrue(sees("http://127.0.0.1:${Server.PORT}", "127.0.0.1:${Server.PORT}", seconds = 40))
        assertFalse(Live.now.connected)
        find("Connect", "Verbinden").click()
        until("connected") { Live.now.connected }
        until("the quota is there") { Live.now.quota != null }
        Phone.home()

        // The widget cannot ask for the microphone, so it opens the window, which does
        tap("talk")
        until("the window is there") { Live.window != null }
        assertTrue(sees("While using the app", "Bei Nutzung der App"))
        assertFalse(Live.now.live)
        until("allowed") { // taps that come while the question still slides in are swallowed
            runCatching { find("While using the app", "Bei Nutzung der App", seconds = 1).click() }
            Thread.sleep(500)
            Live.mayListen()
        }
        runCatching { find("Allow", "Zulassen", seconds = 4).click() } // and the notifications
        until("it listens") { Live.now.listening }
        assertTrue(Live.ready())
        Thread.sleep(1500)
        tap("talk")
        until("the answer is there") { Live.now.answer == Server.ANSWER }
        assertEquals(Server.QUESTION, Live.now.question)
        assertEquals(1, server.count("POST /api/ask"))
        Phone.screen.pressKeyCode(KeyEvent.KEYCODE_HOME)
        tap("stop")
        until("silent") { !Live.now.busy }
    }
}
