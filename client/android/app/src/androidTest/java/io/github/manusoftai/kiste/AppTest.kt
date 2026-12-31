package io.github.manusoftai.kiste

import android.app.KeyguardManager
import android.content.ClipboardManager
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.uiautomator.By
import androidx.test.uiautomator.Until
import io.github.manusoftai.kiste.Phone.buttons
import io.github.manusoftai.kiste.Phone.context
import io.github.manusoftai.kiste.Phone.find
import io.github.manusoftai.kiste.Phone.note
import io.github.manusoftai.kiste.Phone.sees
import io.github.manusoftai.kiste.Phone.shell
import io.github.manusoftai.kiste.Phone.tap
import io.github.manusoftai.kiste.Phone.text
import io.github.manusoftai.kiste.Phone.title
import io.github.manusoftai.kiste.Phone.until
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith

/** The whole app against a server, by its widget, its notification, its tiles and a headset. [BeginTest] has connected it. */
@RunWith(AndroidJUnit4::class)
class AppTest {
    private lateinit var server: Server
    private val answer = Server.ANSWER.joinToString(" ")
    private val us = "io.github.manusoftai.kiste"

    @Before fun begin() {
        server = Server()
        until("connected and allowed: run BeginTest first") { Live.ready() }
        Core.act("mode:ask")
        until("ready") { !Live.now.busy && Live.now.mode == "ask" && Live.now.empty }
        if (Live.window != null) Phone.home() else Phone.screen.pressHome()
    }

    @After fun end() {
        server.away = false
        if (Live.now.busy) tap("stop")
        until("ready") { !Live.now.busy }
        server.close()
    }

    private fun speaks(part: Int = 0) = until("it speaks") { Live.now.speaks && Live.now.part >= part }

    /** From the first tap until the answer is heard. */
    private fun ask() {
        say()
        speaks()
    }

    /** The microphone of an emulator now and then gives nothing but silence. The app says so, as it should, and then we say it again. */
    private fun say() {
        for (attempt in 1..3) {
            tap("talk")
            until("it listens") { Live.now.listening }
            Thread.sleep(1500)
            tap("talk")
            until("it is not listening any more") { !Live.now.listening }
            Thread.sleep(300)
            if (Live.now.error != "silent") return
        }
        throw AssertionError("the microphone gives only silence")
    }

    @Test fun without_a_window() {
        tap("talk")
        until("it listens") { Live.now.listening }
        until("the notification is there") { note?.buttons == listOf(text(R.string.send), text(R.string.discard)) }
        assertNull(Live.window)
        Thread.sleep(2500)
        note!!.actions[0].actionIntent.send()
        until("it thinks") { Live.now.waits }
        speaks()
        until("pause is offered") { note?.buttons == listOf(text(R.string.pause), text(R.string.stop)) }
        note!!.actions[0].actionIntent.send()
        until("it waits") { Live.now.paused }
        until("it can go on") { note?.buttons?.first() == text(R.string.go_on) }
        tap("pause")
        until("it goes on") { !Live.now.paused }
        until("it is done") { Live.now.state == "done" }
        assertEquals(answer, Live.now.text)
        until("the answer can be read") { note?.title == text(R.string.answer) }

        // Once more, and stopped in the middle
        tap("read")
        speaks()
        tap("stop")
        until("silent") { !Live.now.busy }
        tap("new")
        until("a new one") { Live.now.fresh && Live.now.empty }
        assertEquals(1, server.count("POST /api/ask"))
    }

    @Test fun thrown_away() {
        tap("talk")
        until("it listens") { Live.now.listening }
        tap("stop")
        until("silent") { !Live.now.busy }
        assertEquals(0, server.count("POST /api/ask"))
    }

    @Test fun the_button_of_a_headset() {
        server.reads = 6.0
        ask()
        Thread.sleep(500)
        shell("input keyevent KEYCODE_HEADSETHOOK")
        until("it waits") { Live.now.paused }
        shell("input keyevent KEYCODE_MEDIA_PLAY")
        until("it goes on") { Live.now.speaks && !Live.now.paused }
        shell("input keyevent KEYCODE_MEDIA_NEXT")
        until("the next question") { Live.now.listening }
        Thread.sleep(2500)
        shell("input keyevent KEYCODE_HEADSETHOOK")
        until("it is sent") { !Live.now.listening }
        speaks()
        shell("input keyevent KEYCODE_MEDIA_STOP")
        until("silent") { !Live.now.busy }
        assertEquals(2, server.count("POST /api/ask"))
    }

    @Test fun somebody_calls_meanwhile() {
        server.reads = 6.0
        ask()
        val audio = context.getSystemService(AudioManager::class.java)
        val call = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT)
            .setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_VOICE_COMMUNICATION).build()).setOnAudioFocusChangeListener {}.build()
        audio.requestAudioFocus(call)
        until("the answer waits") { Live.now.paused }
        audio.abandonAudioFocusRequest(call)
        until("it goes on") { Live.now.speaks && !Live.now.paused }
    }

    @Test fun dictated_into_the_clipboard() {
        Phone.window()
        tap("mode:dictation")
        until("dictation") { Live.now.mode == "dictation" }
        say()
        until("written down") { Live.now.state == "done" }
        var copied = ""
        until("it is copied") {
            Phone.main { copied = context.getSystemService(ClipboardManager::class.java).primaryClip?.getItemAt(0)?.text?.toString() ?: "" }
            copied == Server.TEXT
        }
        assertEquals(R.string.copied, Live.now.says)
    }

    @Test fun a_meeting() {
        tap("mode:meeting")
        until("meeting") { Live.now.mode == "meeting" }
        tap("talk")
        until("it records") { Live.now.recording }
        until("it can be stopped") { note?.buttons == listOf(text(R.string.stop)) }
        Thread.sleep(2500)
        tap("stop")
        until("it is over") { !Live.now.recording }
        until("it is sent", 40) { server.asked.any { it.startsWith("POST /api/box/meetings/") && it.endsWith("end.json") } }
    }

    @Test fun nobody_there_then_sent_again() {
        server.away = true
        say()
        until("it says so", 60) { Live.now.trouble == R.string.unreachable && !Live.now.busy }
        assertTrue(Live.now.unsent)
        until("it can be sent again") { note?.buttons?.contains(text(R.string.again)) == true }
        server.away = false
        tap("again")
        speaks()
        assertEquals(1, server.count("POST /api/ask"))
    }

    /** A tile that has just been added, or a screen that has just come on, swallows a click. */
    private fun click(tile: String) = until("the tile $tile starts it") {
        shell("cmd statusbar click-tile $us/.$tile")
        Thread.sleep(3000)
        Live.now.listening
    }

    @Test fun the_widget_on_the_home_screen() {
        Phone.window()
        assertTrue("it can be put there from the settings", Core.pin())
        assertTrue(sees(text(R.string.dictate))) // the system asks, with a picture of it
        Phone.screen.pressBack()
        Phone.home()
        shell("appwidget grantbind --package $us.test --user 0")
        shell("am start -W -n $us.test/$us.HomeScreen")
        until("dictation") { // a window that has just come swallows a tap
            find(text(R.string.dictate)).click()
            Thread.sleep(1500)
            Live.now.mode == "dictation"
        }
        find(text(R.string.ask)).click()
        until("ask") { Live.now.mode == "ask" }
        find(text(R.string.sound)).click()
        until("muted") { Live.now.muted }
        find(text(R.string.sound)).click()
        until("not any more") { !Live.now.muted }

        find(text(R.string.talk)).click()
        until("it listens") { Live.now.listening }
        assertNull("no window", Live.window)
        Thread.sleep(2500)
        Phone.screen.wait(Until.findObject(By.desc(text(R.string.tap_to_send))), 5000).click() // the button, not the words below it
        speaks()
        assertTrue(sees(Server.QUESTION) && sees(Server.ANSWER[0]))
        find(text(R.string.pause)).click()
        until("it waits") { Live.now.paused }
        find(text(R.string.stop)).click()
        until("silent") { !Live.now.busy }
        find(Server.ANSWER[0]).click() // the answer opens the window
        until("the window is there") { Live.window != null }
    }

    @Test fun the_tiles() {
        for (tile in listOf("AskTile", "DictateTile")) shell("cmd statusbar add-tile $us/.$tile")
        Phone.screen.openQuickSettings()
        Phone.screen.wait(Until.hasObject(By.textContains(text(R.string.tile_ask))), 5000)
        click("AskTile")
        assertNull(Live.window)
        Phone.screen.openQuickSettings()
        shell("cmd statusbar click-tile $us/.AskTile")
        speaks()
        tap("stop")
        until("silent") { !Live.now.busy }
        click("DictateTile")
        assertEquals("dictation", Live.now.mode)
        tap("stop")
        shell("cmd statusbar collapse")
    }

    @Test fun on_the_lock_screen() {
        val guard = context.getSystemService(KeyguardManager::class.java)
        shell("locksettings set-disabled false")
        shell("locksettings set-pin 1234") // as on every real phone: without one the system just unlocks
        try {
            Phone.screen.sleep()
            Thread.sleep(1000)
            Phone.screen.wakeUp()
            until("locked") { guard.isKeyguardLocked }
            shell("cmd statusbar add-tile $us/.AskTile")
            Phone.screen.openQuickSettings()
            Thread.sleep(1500)
            Phone.screen.wait(Until.findObject(By.descContains(text(R.string.tile_ask))), 5000).click() // here the system wants a real finger
            until("it listens") { Live.now.listening }
            assertTrue(sees(text(R.string.tap_to_send)))
            assertTrue("still locked", guard.isKeyguardLocked)
            Thread.sleep(1000)
            tap("talk")
            speaks()
            assertTrue(sees(Server.ANSWER[0])) // the answer can be read without unlocking
            find(text(R.string.stop)).click()
            until("silent") { !Live.now.busy }
        } finally {
            until("unlocked again, or every other test fails") {
                shell("wm dismiss-keyguard")
                Thread.sleep(1500)
                shell("input text 1234")
                shell("input keyevent KEYCODE_ENTER")
                Thread.sleep(1500)
                !guard.isKeyguardLocked
            }
            shell("locksettings clear --old 1234")
            shell("locksettings set-disabled true")
        }
    }

    @Test fun listens_as_soon_as_the_window_is_there() {
        context.startActivity(MainActivity.talk(context, "dictation"))
        until("it listens") { Live.now.listening && Live.now.mode == "dictation" }
        assertTrue(Live.window != null)
    }
}
