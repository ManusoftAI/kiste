package io.github.manusoftai.kiste

import android.Manifest.permission.POST_NOTIFICATIONS
import android.Manifest.permission.RECORD_AUDIO
import android.content.Context
import android.content.Intent
import android.graphics.drawable.ColorDrawable
import android.os.Build
import android.os.Bundle
import android.os.Looper
import android.view.View
import android.webkit.WebView
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

/** The same window as on the computer. */
class MainActivity : TauriActivity() {
    private var talk: String? = null

    override fun onCreate(saved: Bundle?) {
        Core.window()
        super.onCreate(saved)
        WindowCompat.setDecorFitsSystemWindows(window, false)
        // The page knows nothing of the bars of the system and of the keyboard
        ViewCompat.setOnApplyWindowInsetsListener(findViewById(android.R.id.content)) { view: View, all ->
            val bars = all.getInsets(WindowInsetsCompat.Type.systemBars() or WindowInsetsCompat.Type.displayCutout() or WindowInsetsCompat.Type.ime())
            view.setPadding(bars.left, bars.top, bars.right, bars.bottom)
            WindowInsetsCompat.CONSUMED
        }
        if (saved == null) wants(intent)
    }

    /** The page says itself how wide it is, as on the iPhone. */
    override fun onWebViewCreate(webView: WebView) {
        webView.settings.useWideViewPort = true
        webView.settings.loadWithOverviewMode = true
        webView.settings.textZoom = 100
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        wants(intent)
    }

    /** Begun by a widget, a tile or a shortcut: listens as soon as it is seen. */
    private fun wants(intent: Intent) {
        if (intent.action == "kiste.talk") talk = intent.getStringExtra("mode") ?: ""
        intent.data?.let { Core.act("open:$it") } // the connection, from the page of `kiste phone`
        intent.data = null
        intent.action = null // not again when the phone is turned
    }

    override fun onResume() {
        super.onResume()
        Live.window = this
        Core.act("seen:yes")
        paint()
        val mode = talk ?: return
        talk = null
        window.decorView.postDelayed({
            if (!Live.now.connected) return@postDelayed // the page shows how to connect one
            // The system lets nobody work with a microphone that is not allowed yet. As soon as it is, told() begins the rest
            if (Live.mayListen()) Work.start(this, if (mode.isEmpty()) "talk" else "talk:$mode") else Live.talk(mode)
        }, 300)
    }

    /** The bars above and below the page. */
    fun paint() {
        val back = Look.named(this, Live.now.design)["bg"]
        window.setBackgroundDrawable(ColorDrawable(back))
        val light = android.graphics.Color.luminance(back) > 0.5f
        WindowCompat.getInsetsController(window, window.decorView).run { isAppearanceLightStatusBars = light; isAppearanceLightNavigationBars = light }
    }

    override fun onStop() {
        Live.window = null
        Core.act("seen:no")
        super.onStop()
    }

    /** Waits for the answer, so never on the main thread. */
    fun ask(): Boolean {
        if (Looper.myLooper() == Looper.getMainLooper()) return false
        val answered = CountDownLatch(1)
        runOnUiThread {
            requestPermissions(if (Build.VERSION.SDK_INT >= 33) arrayOf(RECORD_AUDIO, POST_NOTIFICATIONS) else arrayOf(RECORD_AUDIO)) { answered.countDown() }
        }
        answered.await(60, TimeUnit.SECONDS)
        Live.main.post { HomeWidget.draw(this) } // its button can now do without the window
        return Live.mayListen()
    }

    companion object {
        fun talk(context: Context, mode: String): Intent =
            Intent(context, MainActivity::class.java).setAction("kiste.talk").putExtra("mode", mode).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
    }
}
