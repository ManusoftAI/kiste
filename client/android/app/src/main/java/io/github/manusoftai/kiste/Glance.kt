package io.github.manusoftai.kiste

import android.content.Context
import android.graphics.Color
import androidx.annotation.StringRes
import org.json.JSONArray
import org.json.JSONObject

/** What the widget shows, see `write` in client/desktop/src/phone.rs. */
class Glance(val json: JSONObject = JSONObject()) {
    private fun text(name: String) = json.optString(name)
    private fun yes(name: String) = json.optBoolean(name)
    private val meeting = json.optJSONObject("meeting") ?: JSONObject()
    private val server = json.optJSONObject("server")

    val state = json.optString("state", "ready")
    val question = text("question")
    val answer = json.optJSONArray("answer").strings()
    val part = json.optInt("part")
    val paused = yes("paused")
    val muted = yes("muted")
    val fresh = yes("fresh")
    val unsent = yes("unsent")
    val mode = json.optString("mode", "ask")
    val design = text("design")
    val connected = server != null
    val place = server?.optString("place") ?: ""
    val many = server?.optBoolean("many") == true
    val quota = json.optJSONObject("quota")?.takeIf { !it.isNull("used") }
    val error = if (meeting.optString("phase", "idle") == "idle" && mode == "meeting") meeting.optString("error").ifEmpty { text("error") } else text("error")

    val listening = state == "listening"
    val recording = meeting.optString("phase") == "recording"
    val waits = state in setOf("sending", "thinking", "writing")
    val speaks = state == "speaking"
    val busy = listening || waits || speaks || recording
    val live = listening || recording
    val text = answer.joinToString(" ")
    val empty = text.isEmpty() && question.isEmpty()

    /** The sentences for the names of errors, in short: texts.js has the long ones. */
    @get:StringRes val trouble: Int? get() = when (error) {
        "" -> null
        "microphone" -> R.string.no_microphone
        "silent" -> R.string.heard_nothing
        "speaker" -> R.string.no_sound
        "unreachable" -> R.string.unreachable
        "setup" -> R.string.no_server
        "token" -> R.string.token
        "disk" -> R.string.disk
        else -> R.string.trouble
    }

    /** What it does right now, or what a tap would do. */
    @get:StringRes val says: Int get() = trouble ?: when {
        recording -> R.string.recording
        listening -> R.string.tap_to_send
        state == "sending" -> R.string.sending
        state == "thinking" -> R.string.thinking
        state == "writing" -> R.string.writing
        speaks -> if (paused) R.string.paused else R.string.speaking
        fresh -> R.string.new_one
        mode == "dictation" -> if (state == "done") R.string.copied else R.string.dictate
        mode == "meeting" -> R.string.record
        mode == "kids" -> R.string.kids
        else -> R.string.ask
    }

    companion object {
        fun example(context: Context) = Glance(JSONObject().put("state", "done").put("question", context.getString(R.string.example_question))
            .put("answer", JSONArray().put(context.getString(R.string.example_answer))).put("server", JSONObject().put("place", "home")))
    }
}

fun JSONArray?.strings(): List<String> = (0 until (this?.length() ?: 0)).map { this!!.optString(it) }

/** The designs of the window, from the same file: client/desktop/ui/designs.js. */
class Look(one: JSONObject) {
    private val colors = one.optJSONObject("colors") ?: JSONObject()
    private val looks = one.optJSONObject("looks") ?: JSONObject()
    private val shape = one.optJSONArray("shape").strings()
    val id: String = one.optString("id")
    val square = "square" in shape
    val mono = "mono" in shape

    operator fun get(name: String): Int = color(colors.optString(name))
    /** The colours the big button changes through. */
    fun glow(mode: String): IntArray = (looks.optJSONArray(mode) ?: looks.optJSONArray("ask")).strings().map(::color).toIntArray()

    companion object {
        private var all = emptyList<Look>()

        fun named(context: Context, id: String): Look {
            if (all.isEmpty()) {
                val file = context.assets.open("designs.js").bufferedReader().readText()
                val list = JSONArray(file.substring(file.indexOf('['), file.lastIndexOf(']') + 1))
                all = (0 until list.length()).mapNotNull { list.optJSONObject(it) }.map(::Look)
            }
            return all.find { it.id == id } ?: all.first() // the window starts with the first one as well
        }

        private fun color(hex: String) = if (hex.startsWith("#")) Color.parseColor(hex) else Color.TRANSPARENT
    }
}
