package io.github.manusoftai.kiste

import android.Manifest.permission.POST_NOTIFICATIONS
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager.PERMISSION_GRANTED
import android.content.pm.ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK
import android.content.pm.ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE
import android.graphics.drawable.Icon
import android.os.Build
import android.os.Bundle
import android.os.IBinder
import android.os.SystemClock
import android.util.Log

/**
 * As long as the Kiste listens, thinks or speaks. Without it the system would stop us as soon as nobody looks, and a microphone without a
 * window is only allowed because this was begun with a tap on a widget, a tile or a notification.
 */
class Work : Service() {
    private var worked = false
    private val idle = Runnable { finish() }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, id: Int): Int {
        val what = intent?.getStringExtra("what") ?: ""
        val now = Live.now
        val listens = now.live || what.startsWith("talk")
        try {
            startForeground(NOTE, note(Live.app, now), kind(listens))
        } catch (e: Exception) {
            Log.w("kiste", "not in the background", e) // then the window has to do it
            runCatching { startForeground(NOTE, note(Live.app, now), kind(false)) } // whoever does not is stopped by the system
            runCatching { startActivity(MainActivity.talk(this, what.substringAfter(':', ""))) }
            stopSelf()
            return START_NOT_STICKY
        }
        Live.work = this
        worked = now.busy
        Live.main.removeCallbacks(idle)
        Live.main.postDelayed(idle, 8000) // in case nothing comes of it
        when {
            what.startsWith("talk") -> {
                val mode = what.substringAfter(':', "")
                if (mode.isNotEmpty() && mode != now.mode && !now.live) Live.act("mode:$mode")
                Live.act("talk")
            }
            what.isNotEmpty() -> Live.act(what)
        }
        return START_NOT_STICKY
    }

    fun changed(before: Glance, now: Glance) {
        if (now.busy) {
            worked = true
            Live.main.removeCallbacks(idle)
            if (before.live != now.live) runCatching { startForeground(NOTE, note(Live.app, now), kind(now.live)) } else show(Live.app, now)
        } else if (worked) {
            show(Live.app, now)
            // The button of a headset may still ask the next question. After a dictation or an error there is nothing to wait for
            Live.main.removeCallbacks(idle)
            Live.main.postDelayed(idle, if (now.state == "done" && now.mode != "dictation") 20_000 else 500)
        }
    }

    private fun kind(listens: Boolean) = if (listens) FOREGROUND_SERVICE_TYPE_MICROPHONE or FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK else FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK

    private fun finish() {
        if (Live.now.busy) return
        Live.work = null
        val keep = !Live.now.empty || Live.now.trouble != null
        stopForeground(if (keep && Live.window == null) STOP_FOREGROUND_DETACH else STOP_FOREGROUND_REMOVE)
        if (keep && Live.window == null) show(Live.app, Live.now)
        Headset.ends()
        stopSelf()
    }

    override fun onDestroy() {
        if (Live.work === this) Live.work = null
        super.onDestroy()
    }

    companion object {
        private const val NOTE = 1
        private const val CHANNEL = "work"

        fun intent(context: Context, what: String): Intent = Intent(context, Work::class.java).setAction(what).putExtra("what", what)

        fun start(context: Context, what: String) {
            try {
                context.startForegroundService(intent(context, what))
            } catch (e: Exception) {
                Log.w("kiste", "no service", e)
            }
        }

        /** What a button does, without a window whenever that is possible. */
        fun tap(context: Context, what: String): PendingIntent {
            val flags = PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
            val sounds = what.startsWith("talk") || what in setOf("read", "again")
            return when {
                what.startsWith("talk") && !Live.ready() -> PendingIntent.getActivity(context, 0, MainActivity.talk(context, what.substringAfter(':', "")), flags)
                what == "open" -> PendingIntent.getActivity(context, 0, Intent(context, MainActivity::class.java).setAction(what), flags)
                sounds -> PendingIntent.getForegroundService(context, 0, intent(context, what), flags)
                else -> PendingIntent.getBroadcast(context, 0, Intent(context, Tap::class.java).setAction(what).putExtra("what", what), flags)
            }
        }

        private fun show(context: Context, now: Glance) {
            if (Build.VERSION.SDK_INT >= 33 && context.checkSelfPermission(POST_NOTIFICATIONS) != PERMISSION_GRANTED) return
            context.getSystemService(NotificationManager::class.java).notify(NOTE, note(context, now))
        }

        /** On the Lock Screen everybody can read the first line, the answer only its owner. */
        private fun note(context: Context, now: Glance): Notification {
            val all = context.getSystemService(NotificationManager::class.java)
            all.createNotificationChannel(NotificationChannel(CHANNEL, context.getString(R.string.channel), NotificationManager.IMPORTANCE_DEFAULT).apply { setSound(null, null); enableVibration(false) }) // a silent one would not be on the Lock Screen
            val look = Look.named(context, now.design)
            val title = context.getString(if (now.state == "done" && now.trouble == null && now.mode != "dictation") R.string.answer else if (now.listening) R.string.listening else now.says)

            fun build(secret: Boolean) = Notification.Builder(context, CHANNEL).apply {
                setSmallIcon(if (now.recording) R.drawable.people else R.drawable.mic)
                setColor(look["accent"])
                setContentTitle(if (secret && now.state == "done" && now.trouble == null) context.getString(R.string.answer_there) else title)
                setContentIntent(tap(context, "open"))
                setOngoing(now.busy)
                setOnlyAlertOnce(true)
                setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE)
                setCategory(Notification.CATEGORY_SERVICE)
                if (now.live || now.waits) {
                    setUsesChronometer(true)
                    setShowWhen(true)
                    setWhen(System.currentTimeMillis() - (SystemClock.elapsedRealtime() - Live.since))
                }
                if (!now.busy) setTimeoutAfter(15 * 60_000)
                if (!secret) {
                    if (now.question.isNotEmpty()) setSubText(now.question.take(60))
                    val text = if (now.speaks) now.answer.drop(now.part.coerceAtMost(maxOf(now.answer.size - 1, 0))).joinToString(" ") else now.text
                    if (text.isNotEmpty()) { setContentText(text); setStyle(Notification.BigTextStyle().bigText(text)) }
                }
                fun button(icon: Int, name: Int, what: String) = addAction(Notification.Action.Builder(Icon.createWithResource(context, icon), context.getString(name), tap(context, what)).build())
                when {
                    now.recording -> button(R.drawable.stop, R.string.stop, "talk")
                    now.listening -> { button(R.drawable.send, R.string.send, "talk"); button(R.drawable.close, R.string.discard, "stop") }
                    now.waits -> button(R.drawable.close, R.string.stop, "stop")
                    now.speaks -> { button(if (now.paused) R.drawable.play else R.drawable.pause, if (now.paused) R.string.go_on else R.string.pause, "pause"); button(R.drawable.close, R.string.stop, "stop") }
                    else -> {
                        button(R.drawable.mic, R.string.talk, "talk")
                        if (now.unsent) button(R.drawable.again, R.string.again, "again")
                        else if (now.text.isNotEmpty() && now.mode != "dictation") button(R.drawable.play, R.string.read_short, "read")
                    }
                }
                // From Android 16 on also beside the clock
                if (Build.VERSION.SDK_INT >= 36 && now.busy) {
                    setShortCriticalText(context.getString(if (now.listening) R.string.send else now.says))
                    addExtras(Bundle().apply { putBoolean("android.requestPromotedOngoing", true) })
                }
            }
            return build(false).setVisibility(Notification.VISIBILITY_PRIVATE).setPublicVersion(build(true).build()).build()
        }
    }
}
