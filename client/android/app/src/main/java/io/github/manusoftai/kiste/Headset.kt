package io.github.manusoftai.kiste

import android.content.Intent
import android.media.MediaMetadata
import android.media.session.MediaSession
import android.media.session.PlaybackState
import android.view.KeyEvent

/** The button of a headset. The system gives it to whatever played last. Once: pause, or send. Twice: the next question. */
object Headset {
    private var session: MediaSession? = null

    fun shows(now: Glance) {
        if (!now.busy && session == null) return
        val session = session ?: MediaSession(Live.app, "Kiste").also {
            it.setCallback(object : MediaSession.Callback() {
                override fun onPlay() = press()
                override fun onPause() = press()
                override fun onStop() = Live.act("stop")
                override fun onSkipToNext() = next()
                override fun onMediaButtonEvent(intent: Intent): Boolean {
                    @Suppress("DEPRECATION") val key = intent.getParcelableExtra<KeyEvent>(Intent.EXTRA_KEY_EVENT)
                    // While we listen a second press must not wait for a third one: it means "send"
                    if (Live.now.live && key?.action == KeyEvent.ACTION_DOWN && key.keyCode in setOf(KeyEvent.KEYCODE_HEADSETHOOK, KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE)) {
                        press()
                        return true
                    }
                    return super.onMediaButtonEvent(intent)
                }
            }, Live.main)
            // Not the question: everybody can read this on the Lock Screen
            it.setMetadata(MediaMetadata.Builder().putString(MediaMetadata.METADATA_KEY_TITLE, "Kiste").build())
            session = it
        }
        val state = if (now.speaks && !now.paused || now.live) PlaybackState.STATE_PLAYING else PlaybackState.STATE_PAUSED
        val can = PlaybackState.ACTION_PLAY or PlaybackState.ACTION_PAUSE or PlaybackState.ACTION_PLAY_PAUSE or PlaybackState.ACTION_SKIP_TO_NEXT or PlaybackState.ACTION_STOP
        session.setPlaybackState(PlaybackState.Builder().setActions(can).setState(state, PlaybackState.PLAYBACK_POSITION_UNKNOWN, 1f).build())
        session.isActive = true
    }

    fun ends() {
        session?.release()
        session = null
    }

    private fun press() {
        if (Live.now.speaks) Live.act("pause") else if (Live.now.waits) Unit else next()
    }

    private fun next() {
        if (Live.ready()) Work.start(Live.app, "talk")
    }
}
