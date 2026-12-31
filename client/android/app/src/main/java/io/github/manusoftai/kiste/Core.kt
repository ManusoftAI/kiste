package io.github.manusoftai.kiste

import android.app.Application
import android.content.Context

/** The Kiste, which is written in Rust: client/desktop/src/phone_android.rs. */
object Core {
    init { System.loadLibrary("kiste_app") }

    /** The first thing the program does. */
    @JvmStatic external fun begin(program: Context, folder: String)
    /** Right before there is a window for the first time. */
    @JvmStatic external fun window()
    /** What a button does, see `act` in phone.rs. Returns at once, [tell] hears what becomes of it. */
    @JvmStatic external fun act(what: String)

    // From here on called by Rust, on any thread

    @JvmStatic fun tell(news: String) = Live.told(news)
    @JvmStatic fun need(what: Int): Boolean = Live.need(what)
    @JvmStatic fun pin() = HomeWidget.pin(Live.app)
    @JvmStatic fun copy(text: String): Boolean = Live.copy(text)
}

/** However the program is woken, by its window, a widget or a tile: the Kiste is there. */
class KisteApp : Application() {
    override fun onCreate() {
        super.onCreate()
        Live.begin(this)
        Core.begin(this, applicationInfo.dataDir) // where Tauri keeps the settings as well
    }
}
