package io.github.manusoftai.kiste

import android.Manifest.permission.RECORD_AUDIO
import android.annotation.SuppressLint
import android.app.Application
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Intent
import android.content.pm.PackageManager.PERMISSION_GRANTED
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import org.json.JSONObject

/** Between the Kiste, which is written in Rust, and what the system shows of it: the widget, the notification, the tiles. */
@SuppressLint("StaticFieldLeak") // the program itself, not a window
object Live {
    lateinit var app: Application
        private set
    /** Only changed on the main thread. */
    var now = Glance()
        private set
    /** When this state began, in the time of [SystemClock.elapsedRealtime]. */
    var since = 0L
        private set
    /** The window, while it is seen. */
    var window: MainActivity? = null
    var work: Work? = null
    val main = Handler(Looper.getMainLooper())

    private val audio get() = app.getSystemService(AudioManager::class.java)
    private var focus: AudioFocusRequest? = null
    private var held = false

    fun begin(app: Application) {
        this.app = app
    }

    fun mayListen() = app.checkSelfPermission(RECORD_AUDIO) == PERMISSION_GRANTED

    /** Whether a tap on the big button can do without the window. */
    fun ready() = now.connected && mayListen()

    fun act(what: String) {
        Log.i("kiste", "tap $what")
        Core.act(what)
    }

    /** The big button: listens, or sends. Without the permission Rust asks for it, which works only while the window is there. */
    fun talk(mode: String) {
        if (mode.isNotEmpty() && mode != now.mode && !now.live) act("mode:$mode")
        act("talk")
    }

    // ------------------------------------------------------------ called by Rust, on any thread

    fun told(news: String) {
        main.post {
            val next = Glance(JSONObject(news))
            val before = now
            if (next.state != before.state || next.recording != before.recording || since == 0L) since = SystemClock.elapsedRealtime()
            now = next
            Log.i("kiste", "now ${next.state} part ${next.part} of ${next.answer.size} paused ${next.paused} error ${next.error}")
            HomeWidget.draw(app)
            Doorway.changed()
            Headset.shows(next)
            if (next.design != before.design) window?.paint()
            // For whoever leaves the window in the middle of an answer. Only as long as it is seen the system allows us to begin this
            if (next.busy && work == null && window != null) Work.start(app, "")
            work?.changed(before, next)
        }
    }

    /** 0 nothing, 1 the loudspeaker, 2 the microphone. Whatever else is playing stops meanwhile and goes on afterwards. */
    @Synchronized fun need(what: Int): Boolean {
        if (what == 2 && !mayListen() && window?.ask() != true) return false
        if (what == 0) {
            focus?.let(audio::abandonAudioFocusRequest)
            focus = null
            return true
        }
        if (focus != null) return true
        val how = AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_ASSISTANT).setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build()
        val wish = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT).setAudioAttributes(how).setOnAudioFocusChangeListener(::others, main).build()
        focus = wish
        audio.requestAudioFocus(wish)
        return true
    }

    fun copy(text: String): Boolean {
        main.post { app.getSystemService(ClipboardManager::class.java).setPrimaryClip(ClipData.newPlainText("Kiste", text)) }
        return true
    }

    /** Somebody calls: the answer waits. */
    private fun others(change: Int) {
        if (change < 0 && change != AudioManager.AUDIOFOCUS_LOSS_TRANSIENT_CAN_DUCK && now.speaks && !now.paused) {
            held = true
            act("pause")
        } else if (change == AudioManager.AUDIOFOCUS_GAIN && held) {
            held = false
            if (now.speaks && now.paused) act("pause")
        }
    }
}

/** The buttons that need neither microphone nor loudspeaker. */
class Tap : android.content.BroadcastReceiver() {
    override fun onReceive(context: android.content.Context, intent: Intent) {
        val what = intent.getStringExtra("what") ?: return
        val done = goAsync()
        Live.act(what)
        Live.main.postDelayed({ done.finish() }, if (what == "server:next" || what == "quota") 3000 else 300) // until the widget is drawn
    }
}
