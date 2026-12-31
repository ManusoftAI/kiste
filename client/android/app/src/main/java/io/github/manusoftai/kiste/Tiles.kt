package io.github.manusoftai.kiste

import android.annotation.SuppressLint
import android.app.PendingIntent
import android.os.Build
import android.service.quicksettings.Tile
import android.service.quicksettings.TileService

/** Beside the switches for WLAN and light, also on the Lock Screen. */
open class AskTile : TileService() {
    protected open val mode = "ask"

    override fun onStartListening() = show()

    @SuppressLint("StartActivityAndCollapseDeprecated")
    override fun onClick() {
        if (Live.ready()) {
            Work.start(this, "talk:$mode")
            Live.main.postDelayed(::show, 500)
            return
        }
        val window = MainActivity.talk(this, mode)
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

class DictateTile : AskTile() {
    override val mode = "dictation"
}
