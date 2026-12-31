package io.github.manusoftai.kiste

import android.app.Notification
import android.app.NotificationManager
import android.app.UiAutomation
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.SystemClock
import androidx.test.platform.app.InstrumentationRegistry
import androidx.test.uiautomator.By
import androidx.test.uiautomator.Configurator
import androidx.test.uiautomator.UiDevice
import androidx.test.uiautomator.UiObject2
import androidx.test.uiautomator.Until
import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.fail
import java.io.ByteArrayOutputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.CopyOnWriteArrayList
import java.util.regex.Pattern
import kotlin.concurrent.thread
import kotlin.math.PI
import kotlin.math.sin

/** What all tests need of the phone. They run inside the program itself, so they see [Live] as well as the screen. */
object Phone {
    private val test get() = InstrumentationRegistry.getInstrumentation()
    val context: Context get() = test.targetContext
    val screen: UiDevice by lazy {
        Configurator.getInstance().uiAutomationFlags = UiAutomation.FLAG_DONT_SUPPRESS_ACCESSIBILITY_SERVICES
        UiDevice.getInstance(test)
    }

    fun text(id: Int) = context.getString(id)
    fun shell(command: String): String = screen.executeShellCommand(command)
    fun main(what: () -> Unit) = test.runOnMainSync(what)

    fun until(what: String, seconds: Int = 20, yes: () -> Boolean) {
        val end = SystemClock.elapsedRealtime() + seconds * 1000
        while (!yes()) {
            if (SystemClock.elapsedRealtime() > end) fail("$what: still not after $seconds s. ${Live.now.json}")
            SystemClock.sleep(50)
        }
    }

    /** As if the Kiste had said it. */
    fun told(vararg news: Pair<String, Any>) {
        Live.told(JSONObject(mapOf("server" to JSONObject().put("place", "home")) + news).toString())
        test.waitForIdleSync()
    }

    /** By what stands there or by what is read out for the blind, whatever the language: the page has its own texts. */
    fun find(vararg names: String, seconds: Int = 15): UiObject2 {
        val any = Pattern.compile(names.joinToString("|") { Pattern.quote(it) })
        val end = SystemClock.elapsedRealtime() + seconds * 1000
        while (SystemClock.elapsedRealtime() < end) {
            screen.wait(Until.findObject(By.text(any)), 300)?.let { return it }
            screen.findObject(By.desc(any))?.let { return it }
        }
        throw AssertionError("not on the screen: ${names.joinToString()}")
    }

    fun sees(vararg names: String, seconds: Int = 15) = runCatching { find(*names, seconds = seconds) }.isSuccess

    /** Our window, in front. */
    fun window(link: String? = null) {
        context.startActivity(Intent(context, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK).apply {
            if (link != null) { action = Intent.ACTION_VIEW; data = Uri.parse("kiste://connect?link=" + Uri.encode(link)) }
        })
        until("the window is there") { Live.window != null }
    }

    fun home() {
        until("the window is gone") {   // a busy system swallows the key now and then
            screen.pressHome()
            SystemClock.sleep(700)
            Live.window == null
        }
    }

    /** The same as a tap on that button of a widget or a notification. */
    fun tap(what: String) = Work.tap(context, what).send()

    val note: Notification? get() = context.getSystemService(NotificationManager::class.java).activeNotifications.firstOrNull { it.id == 1 }?.notification
    val Notification.title get() = extras.getCharSequence(Notification.EXTRA_TITLE).toString()
    val Notification.text get() = extras.getCharSequence(Notification.EXTRA_TEXT)?.toString()
    val Notification.buttons get() = actions.orEmpty().map { it.title.toString() }
}

/** Answers every question with the same three sentences, and says what it was asked. */
class Server(port: Int = PORT) : AutoCloseable {
    val asked = CopyOnWriteArrayList<String>()
    /** How long it thinks, and how long each sentence takes to read out. */
    @Volatile var thinks = 1.5
    @Volatile var reads = 2.0
    @Volatile var away = false
    private val door = ServerSocket().apply { reuseAddress = true; bind(InetSocketAddress(InetAddress.getByName("127.0.0.1"), port)) }
    private val jobs = HashMap<String, Long>()

    private val waits = thread(isDaemon = true) {
        while (!door.isClosed) runCatching { door.accept() }.onSuccess { thread(isDaemon = true) { runCatching { it.use(::answer) } } }
    }

    override fun close() {
        door.close()
        waits.join(3000) // only then the next test gets the port
    }

    fun count(what: String) = asked.count { it.startsWith(what) }

    private fun answer(socket: Socket) {
        val input = socket.getInputStream().buffered()
        fun line() = buildString { while (true) { val c = input.read(); if (c < 0 || c == '\n'.code) break; if (c != '\r'.code) append(c.toChar()) } }
        val (method, whole) = line().split(' ')
        val heads = generateSequence { line().ifEmpty { null } }.associate { it.substringBefore(':').lowercase() to it.substringAfter(':').trim() }
        val body = input.readNBytes(heads["content-length"]?.toInt() ?: 0)
        if (away) return
        val path = whole.substringBefore('?')
        asked += "$method $path"
        var kind = "application/json"
        val job = path.removePrefix("/api/jobs/").substringBefore('/')
        val out: ByteArray = when {
            method == "POST" && path.endsWith("ask") -> {
                val id = Regex("name=\"id\"\r\n\r\n([\\w-]+)").find(String(body, Charsets.ISO_8859_1))?.groupValues?.get(1) ?: "x"
                synchronized(jobs) { jobs[id] = SystemClock.elapsedRealtime() }
                json("id" to id, "status" to "queued")
            }
            path == "/api/dictate" -> { Thread.sleep(1000); json("text" to TEXT, "inserted" to TEXT) }
            path.endsWith("/next") -> {
                val after = Regex("after=(\\d+)").find(whole)!!.groupValues[1].toInt()
                val began = synchronized(jobs) { jobs.getOrPut(job) { 0 } }
                while (SystemClock.elapsedRealtime() < began + (thinks * 1000).toLong() + after * 300) Thread.sleep(50)
                if (after < ANSWER.size) json("ready" to "yes", "part" to after + 1, "url" to "http://x/api/jobs/$job/parts/${after + 1}", "text" to ANSWER[after],
                    "transcript" to QUESTION, "more" to if (after + 1 < ANSWER.size) "yes" else "no", "empty" to "no")
                else json("ready" to "no", "more" to "no", "empty" to "no")
            }
            "/parts/" in path -> { kind = "audio/wav"; tone(reads) }
            path == "/api/box/usage" -> json("limits" to JSONArray().put(JSONObject().put("label", "5 h").put("used", 0.37).put("status", "allowed")))
            path.endsWith("conversations") -> json("conversations" to JSONArray().put(JSONObject().put("id", "c1").put("title", "Swifts").put("t", 1798000000)))
            "conversations/" in path -> json("turns" to JSONArray().put(JSONObject().put("job", "j1").put("question", QUESTION).put("answer", ANSWER[0])))
            path == "/api/version" -> json("version" to "0.3.0")
            path == "/api/box/meetings" -> json("meetings" to JSONArray())
            else -> json("jobs" to JSONArray(), "dictations" to JSONArray(), "ok" to true)
        }
        socket.getOutputStream().run {
            write("HTTP/1.1 200 OK\r\nContent-Type: $kind\r\nContent-Length: ${out.size}\r\nConnection: close\r\n\r\n".toByteArray())
            write(out)
            flush()
        }
    }

    private fun json(vararg all: Pair<String, Any>) = JSONObject(all.toMap()).toString().toByteArray()

    private fun tone(seconds: Double): ByteArray {
        val rate = 16000
        val n = (rate * seconds).toInt()
        val b = ByteBuffer.allocate(44 + 2 * n).order(ByteOrder.LITTLE_ENDIAN)
        b.put("RIFF".toByteArray()).putInt(36 + 2 * n).put("WAVEfmt ".toByteArray()).putInt(16).putShort(1).putShort(1).putInt(rate).putInt(2 * rate).putShort(2).putShort(16)
        b.put("data".toByteArray()).putInt(2 * n)
        for (i in 0 until n) b.putShort((6000 * sin(i * 2 * PI * 330 / rate)).toInt().toShort())
        return ByteArrayOutputStream().apply { write(b.array()) }.toByteArray()
    }

    companion object {
        const val PORT = 8797
        const val LINK = "http://127.0.0.1:$PORT#key"
        const val QUESTION = "When do the swifts come back?"
        const val TEXT = "Please bring some milk."
        val ANSWER = listOf("At the beginning of May.", "They stay until August.", "Then they fly to Africa.")
    }
}
