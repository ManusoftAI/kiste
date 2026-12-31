package io.github.manusoftai.kiste

import android.appwidget.AppWidgetHostView
import android.graphics.Color
import android.view.View
import android.widget.ImageView
import android.widget.ListView
import android.widget.TextView
import androidx.test.ext.junit.runners.AndroidJUnit4
import io.github.manusoftai.kiste.Phone.buttons
import io.github.manusoftai.kiste.Phone.context
import io.github.manusoftai.kiste.Phone.note
import io.github.manusoftai.kiste.Phone.told
import io.github.manusoftai.kiste.Phone.text
import io.github.manusoftai.kiste.Phone.title
import io.github.manusoftai.kiste.Phone.until
import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

/** What is shown for everything the Kiste can say: the widget in its sizes, the notification, the designs. */
@RunWith(AndroidJUnit4::class)
class PartsTest {
    private fun glance(vararg all: Pair<String, Any>) = Glance(JSONObject(all.toMap()))
    private val meeting = JSONObject().put("phase", "recording")
    private val answer = JSONArray(listOf("One.", "Two.", "Three."))

    @Test fun what_it_says() {
        val says = mapOf(
            glance() to R.string.ask, glance("state" to "listening") to R.string.tap_to_send, glance("state" to "sending") to R.string.sending,
            glance("state" to "thinking") to R.string.thinking, glance("state" to "writing") to R.string.writing, glance("state" to "speaking") to R.string.speaking,
            glance("state" to "speaking", "paused" to true) to R.string.paused, glance("fresh" to true) to R.string.new_one, glance("mode" to "kids") to R.string.kids,
            glance("mode" to "dictation") to R.string.dictate, glance("mode" to "dictation", "state" to "done") to R.string.copied,
            glance("mode" to "meeting") to R.string.record, glance("meeting" to meeting) to R.string.recording,
        )
        for ((glance, id) in says) assertEquals(glance.json.toString(), text(id), text(glance.says))
        val errors = mapOf("microphone" to R.string.no_microphone, "silent" to R.string.heard_nothing, "speaker" to R.string.no_sound, "unreachable" to R.string.unreachable,
            "setup" to R.string.no_server, "token" to R.string.token, "disk" to R.string.disk, "something new" to R.string.trouble)
        for ((error, id) in errors) assertEquals(error, id, glance("error" to error).says)
        assertNull(glance().trouble)
    }

    @Test fun errors_of_a_meeting_belong_to_it() {
        val failed = JSONObject().put("phase", "idle").put("error", "disk")
        assertEquals("disk", glance("mode" to "meeting", "meeting" to failed).error)
        assertEquals("", glance("mode" to "ask", "meeting" to failed).error)
        assertEquals("token", glance("mode" to "meeting", "meeting" to JSONObject().put("phase", "idle"), "error" to "token").error)
        assertEquals("", glance("mode" to "meeting", "meeting" to failed.put("phase", "recording")).error)
    }

    @Test fun what_it_is_at() {
        assertTrue(glance("state" to "listening").run { live && busy } && glance("meeting" to meeting).run { live && busy })
        assertTrue(glance("state" to "thinking").run { waits && busy && !live } && glance("state" to "speaking").run { speaks && busy && !live })
        assertFalse(glance("state" to "done").busy)
        assertTrue(glance().empty && !glance("question" to "?").empty && glance("answer" to answer).text == "One. Two. Three.")
        assertNull(glance("quota" to JSONObject.NULL).quota)
        assertNull(glance("quota" to JSONObject().put("label", "5 h")).quota)
        assertTrue(Glance.example(context).run { connected && !empty && place == "home" && !many })
    }

    @Test fun the_designs() {
        val file = context.assets.open("designs.js").bufferedReader().readText()
        val all = JSONArray(file.substring(file.indexOf('['), file.lastIndexOf(']') + 1)).let { list -> (0 until list.length()).mapNotNull { list.optJSONObject(it) }.map(::Look) }
        assertTrue(all.size > 3)
        for (look in all) {
            assertEquals(look.id, Look.named(context, look.id).id)
            for (color in listOf("bg", "fg", "dim", "card", "accent", "bad")) assertTrue("${look.id} $color", Color.alpha(look[color]) == 255)
            assertEquals(4, look.glow("ask").size)
            assertTrue(look.glow("no such mode").contentEquals(look.glow("ask")))
        }
        assertEquals(all[0].id, Look.named(context, "no such design").id)
        assertEquals(Color.TRANSPARENT, all[0]["no such color"])
        assertTrue(all.any { it.square } && all.any { it.mono })
    }

    // ------------------------------------------------------------ the widget

    private fun widget(wide: Int, high: Int, now: Glance, look: (View) -> Unit) = Phone.main {
        val dp = context.resources.displayMetrics.density
        val host = AppWidgetHostView(context)
        fun fit() {
            host.measure(View.MeasureSpec.makeMeasureSpec((wide * dp).toInt(), View.MeasureSpec.EXACTLY), View.MeasureSpec.makeMeasureSpec((high * dp).toInt(), View.MeasureSpec.EXACTLY))
            host.layout(0, 0, host.measuredWidth, host.measuredHeight)
        }
        fit()
        host.updateAppWidget(if (high >= 260) HomeWidget.large(context, now) else HomeWidget.views(context, now))
        fit()
        look(host)
    }

    private fun View.shows(id: Int) = findViewById<View>(id)?.isShown == true || findViewById<View>(id)?.let { v -> generateSequence(v) { it.parent as? View }.all { it.visibility == View.VISIBLE } } == true
    private fun View.says(id: Int) = findViewById<TextView>(id).text.toString()
    private fun View.sign(id: Int) = findViewById<ImageView>(id).contentDescription.toString()

    @Test fun large_and_empty() {
        widget(300, 400, glance()) {
            assertTrue(it.shows(R.id.empty) && !it.shows(R.id.full) && !it.shows(R.id.server) && !it.shows(R.id.quota) && !it.shows(R.id.time))
            assertEquals(text(R.string.ask), it.says(R.id.says))
            assertEquals(text(R.string.ask) + " ▾", it.says(R.id.ask))
            assertEquals(listOf(R.string.new_one, R.string.read, R.string.sound).map(::text), listOf(R.id.left, R.id.middle, R.id.mute).map { id -> it.sign(id) })
        }
        widget(300, 400, glance("mode" to "kids")) { assertEquals(text(R.string.kids) + " ▾", it.says(R.id.ask)) }
        widget(300, 400, glance("state" to "listening")) {
            assertTrue(it.shows(R.id.time))
            assertEquals(text(R.string.tap_to_send), it.sign(R.id.ball))
            assertEquals(text(R.string.stop), it.sign(R.id.left))
        }
    }

    @Test fun large_with_an_answer() {
        widget(300, 400, glance("state" to "speaking", "question" to "How many?", "answer" to answer, "part" to 1, "server" to JSONObject().put("place", "work").put("many", true),
            "quota" to JSONObject().put("used", 0.37).put("status", "allowed"))) {
            assertTrue(it.shows(R.id.full) && !it.shows(R.id.empty) && it.shows(R.id.server) && it.shows(R.id.quota))
            assertEquals("How many?", it.says(R.id.question))
            assertEquals(3, it.findViewById<ListView>(R.id.answer).adapter.count)
            assertEquals(text(R.string.pause), it.sign(R.id.middle))
            assertEquals(text(R.string.server), it.sign(R.id.server))
            assertTrue(it.sign(R.id.quota).endsWith("37 %"))
        }
        widget(300, 400, glance("state" to "speaking", "paused" to true, "answer" to answer)) {
            assertEquals(text(R.string.go_on), it.sign(R.id.middle))
            assertFalse(it.shows(R.id.question))
        }
        widget(300, 400, glance("unsent" to true, "error" to "unreachable", "question" to "?")) {
            assertEquals(text(R.string.again), it.sign(R.id.middle))
            assertEquals(text(R.string.unreachable), it.says(R.id.says2))
        }
    }

    @Test fun small_and_medium() {
        widget(120, 120, glance("state" to "listening")) { assertEquals(text(R.string.send), it.says(R.id.says)) }
        widget(120, 120, glance("meeting" to meeting)) { assertEquals(text(R.string.meeting), it.says(R.id.says)); assertTrue(it.shows(R.id.time)) }
        widget(320, 130, glance()) { assertTrue(it.shows(R.id.modes) && !it.shows(R.id.answer)) }
        widget(320, 130, glance("state" to "done", "question" to "?", "answer" to answer)) { assertTrue(!it.shows(R.id.modes) && it.shows(R.id.question) && it.shows(R.id.answer)) }
    }

    /** Every design with everything it can be at: none of it may fail, the Home Screen would show an empty box. */
    @Test fun every_design_in_every_state() {
        val states = listOf("ready", "listening", "sending", "thinking", "writing", "speaking", "done")
        val places = listOf("home", "work", "cloud", "server")
        for (design in listOf("", "terminal") + Regex("\"?id\"?: *\"(\\w+)\"").findAll(context.assets.open("designs.js").bufferedReader().readText()).map { it.groupValues[1] }) {
            for ((i, state) in states.withIndex()) for (mode in listOf("ask", "kids", "dictation", "meeting")) {
                val now = glance("state" to state, "mode" to mode, "design" to design, "answer" to if (i % 2 == 0) JSONArray() else answer, "muted" to (i % 3 == 0), "fresh" to (i % 3 == 1),
                    "server" to JSONObject().put("place", places[i % 4]).put("many", true), "quota" to JSONObject().put("used", i / 5.0).put("status", if (i == 2) "rejected" else "allowed"))
                widget(300, 400, now) { assertTrue("$design $state $mode", it.findViewById<View>(R.id.ask) != null) }
            }
            widget(320, 130, glance("design" to design)) { assertNotNull(it.findViewById<View>(R.id.ball)) }
        }
    }

    // ------------------------------------------------------------ the notification

    @Test fun the_notification() {
        Phone.window() // only then the system lets us begin
        told("state" to "listening")
        until("the service runs") { Live.work != null && note != null }
        until("listening") { note?.buttons == listOf(text(R.string.send), text(R.string.discard)) }
        assertEquals(text(R.string.listening), note!!.title)
        told("state" to "thinking")
        until("thinking") { note?.title == text(R.string.thinking) && note?.buttons == listOf(text(R.string.stop)) }
        told("state" to "speaking", "question" to "How many?", "answer" to answer, "part" to 1)
        until("only what is still to come") { note?.extras?.getCharSequence("android.text").toString() == "Two. Three." }
        assertEquals("How many?", note!!.extras.getCharSequence("android.subText").toString())
        told("meeting" to meeting)
        until("a meeting") { note?.title == text(R.string.recording) && note?.buttons == listOf(text(R.string.stop)) }
        told("state" to "done", "question" to "How many?", "answer" to answer)
        until("done") { note?.buttons == listOf(text(R.string.talk), text(R.string.read_short)) }
        // On the Lock Screen everybody sees that there is an answer, but not which
        val open = note!!.publicVersion
        assertEquals(text(R.string.answer_there), open.extras.getCharSequence("android.title").toString())
        assertNull(open.extras.getCharSequence("android.text"))
        assertNull(open.extras.getCharSequence("android.subText"))
        // Not sent, and nobody looks: it stays there although the service ends
        Phone.home()
        told("error" to "unreachable", "unsent" to true, "question" to "How many?")
        until("the service ends") { Live.work == null }
        until("it can be sent again") { note?.buttons == listOf(text(R.string.talk), text(R.string.again)) }
    }

    @Test fun nothing_left_when_somebody_looks() {
        Phone.window()
        told("state" to "listening")
        until("the service runs") { Live.work != null }
        told("mode" to "dictation", "state" to "done", "answer" to JSONArray().put("Milk"))
        until("the service ends") { Live.work == null }
        until("the notification is gone") { note == null }
    }

    @Test fun the_bars_get_the_colour_of_the_design() {
        Phone.window()
        val designs = Regex("\"?id\"?: *\"(\\w+)\"").findAll(context.assets.open("designs.js").bufferedReader().readText()).map { it.groupValues[1] }.toList()
        for (design in designs) {
            told("design" to design)
            Phone.main { Live.window!!.paint() }
        }
        assertFalse("never waits on the thread of the window", run { var asked = true; Phone.main { asked = Live.window!!.ask() }; asked })
    }
}
