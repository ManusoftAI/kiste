package io.github.manusoftai.kiste

import android.annotation.SuppressLint
import android.app.Activity
import android.app.KeyguardManager
import android.app.PendingIntent
import android.appwidget.AppWidgetHostView
import android.content.Intent
import android.os.Build
import android.os.Bundle
import android.service.quicksettings.Tile
import android.service.quicksettings.TileService
import android.view.Gravity
import android.view.WindowManager
import android.widget.FrameLayout

/** Beside the switches for WLAN and light, also on the Lock Screen. */
open class AskTile : TileService() {
    protected open val mode = "ask"

    override fun onStartListening() = show()

    @SuppressLint("StartActivityAndCollapseDeprecated")
    override fun onClick() {
        if (Live.now.live) return Live.act("talk") // sends what was said
        val window = if (Live.ready()) Intent(this, Doorway::class.java).putExtra("mode", mode).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK) else MainActivity.talk(this, mode)
        if (Build.VERSION.SDK_INT >= 34) startActivityAndCollapse(PendingIntent.getActivity(this, 0, window, PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT))
        else @Suppress("DEPRECATION") startActivityAndCollapse(window)
    }

    private fun show() {
        val tile = qsTile ?: return
        val now = Live.now
        val ours = now.busy && now.mode == mode
        tile.state = if (ours) Tile.STATE_ACTIVE else Tile.STATE_INACTIVE
        tile.subtitle = if (ours) getString(now.says) else null
        tile.updateTile()
    }
}

/**
 * Only with a window the system lets a tile listen. Usually nobody sees it, it is gone after a moment. On the Lock Screen it is the large
 * widget, so that the answer can be read and stopped without unlocking.
 */
class Doorway : Activity() {
    private var panel: AppWidgetHostView? = null
    private var begun = false

    override fun onCreate(saved: Bundle?) {
        super.onCreate(saved)
        if (!getSystemService(KeyguardManager::class.java).isKeyguardLocked) return window.addFlags(WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE)
        val space = (12 * resources.displayMetrics.density).toInt()
        val high = minOf(resources.displayMetrics.heightPixels * 2 / 3, (460 * resources.displayMetrics.density).toInt())
        panel = AppWidgetHostView(this)
        setContentView(FrameLayout(this).apply {
            setBackgroundColor(Look.named(context, Live.now.design)["bg"])
            setPadding(space, 0, space, 0)
            addView(panel, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, high, Gravity.CENTER))
        })
        shown = this
        draw()
    }

    private fun draw() {
        panel?.updateAppWidget(HomeWidget.large(Live.app, Live.now))
        if (Live.now.busy) window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) else window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
    }

    override fun onResume() {
        super.onResume()
        if (!begun) Work.start(this, "talk:${intent.getStringExtra("mode") ?: ""}")
        begun = true
        if (panel == null) Live.main.postDelayed(::finish, 700)
    }

    override fun onStop() {
        super.onStop()
        finish() // whoever wakes the phone up again wants to see the time
    }

    override fun onDestroy() {
        if (shown === this) shown = null
        super.onDestroy()
    }

    companion object {
        @SuppressLint("StaticFieldLeak") // until it is closed
        private var shown: Doorway? = null

        fun changed() = shown?.draw()
    }
}

class DictateTile : AskTile() {
    override val mode = "dictation"
}
