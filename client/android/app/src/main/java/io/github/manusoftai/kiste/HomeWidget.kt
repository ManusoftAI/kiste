package io.github.manusoftai.kiste

import android.app.PendingIntent
import android.appwidget.AppWidgetManager
import android.appwidget.AppWidgetProvider
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.res.ColorStateList
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Shader
import android.os.Bundle
import android.text.Spannable
import android.text.SpannableString
import android.text.style.ForegroundColorSpan
import android.text.style.TypefaceSpan
import android.util.SizeF
import android.view.View
import android.widget.RemoteViews
import androidx.core.graphics.ColorUtils
import kotlin.math.roundToInt

/** The Kiste on the Home Screen, in three sizes. The same as client/ios/Widget. */
class HomeWidget : AppWidgetProvider() {
    override fun onUpdate(context: Context, all: AppWidgetManager, ids: IntArray) = draw(context)
    override fun onAppWidgetOptionsChanged(context: Context, all: AppWidgetManager, id: Int, options: Bundle) = draw(context)

    companion object {
        fun draw(context: Context) {
            val all = AppWidgetManager.getInstance(context)
            val ids = all.getAppWidgetIds(ComponentName(context, HomeWidget::class.java))
            if (ids.isEmpty()) return
            all.updateAppWidget(ids, views(context, Live.now))
        }

        /** The system asks whether it may put one onto the Home Screen. */
        fun pin(context: Context): Boolean =
            AppWidgetManager.getInstance(context).requestPinAppWidget(
                ComponentName(context, HomeWidget::class.java),
                Bundle().apply { putParcelable(AppWidgetManager.EXTRA_APPWIDGET_PREVIEW, RemoteViews(context.packageName, R.layout.large)) }, null)

        fun large(context: Context, now: Glance): RemoteViews = Drawing(context, now, Look.named(context, now.design), R.layout.large).views

        fun views(context: Context, now: Glance): RemoteViews {
            val look = Look.named(context, now.design)
            return RemoteViews(mapOf(
                SizeF(100f, 100f) to Drawing(context, now, look, R.layout.small).views,
                SizeF(250f, 100f) to Drawing(context, now, look, R.layout.medium).views,
                SizeF(250f, 260f) to Drawing(context, now, look, R.layout.large).views,
            ))
        }
    }
}

private class Drawing(val context: Context, val now: Glance, val look: Look, val layout: Int) {
    val views = RemoteViews(context.packageName, layout)
    private val large = layout == R.layout.large

    init {
        views.setInt(android.R.id.background, "setBackgroundResource", if (look.square) R.drawable.square else R.drawable.round)
        tint(android.R.id.background, look["bg"])
        when (layout) {
            R.layout.small -> { ball(R.id.ball, 84); says(R.id.says, R.id.time, true) }
            R.layout.medium -> {
                ball(R.id.ball, 84)
                says(R.id.says, R.id.time, true)
                show(R.id.modes, now.empty)
                show(R.id.question, !now.empty && now.question.isNotEmpty())
                show(R.id.answer, !now.empty)
                if (now.empty) modes() else read(R.layout.part_small)
                row()
            }
            else -> {
                modes()
                show(R.id.empty, now.empty)
                show(R.id.full, !now.empty)
                if (now.empty) { ball(R.id.ball, 140); says(R.id.says, R.id.time, false) } else {
                    show(R.id.question, now.question.isNotEmpty())
                    read(R.layout.part_large)
                    ball(R.id.ball2, 64)
                    says(R.id.says2, R.id.time2, false)
                }
                row()
                quota()
            }
        }
    }

    private fun show(id: Int, yes: Boolean) = views.setViewVisibility(id, if (yes) View.VISIBLE else View.GONE)
    private fun tint(id: Int, color: Int) = views.setColorStateList(id, "setBackgroundTintList", ColorStateList.valueOf(color))
    private fun tap(id: Int, what: String) = views.setOnClickPendingIntent(id, Work.tap(context, what))

    private fun text(into: RemoteViews, id: Int, text: String, color: Int) {
        val shown = SpannableString(text)
        if (look.mono) shown.setSpan(TypefaceSpan("monospace"), 0, text.length, Spannable.SPAN_EXCLUSIVE_EXCLUSIVE)
        into.setTextViewText(id, shown)
        into.setTextColor(id, color)
    }

    /** The big button. What it shows is what the next tap does. */
    private fun ball(id: Int, size: Int) {
        val sign = when {
            now.recording -> R.drawable.stop
            now.listening -> R.drawable.send
            now.mode == "dictation" -> R.drawable.pencil
            now.mode == "meeting" -> R.drawable.people
            now.mode == "kids" -> R.drawable.smile
            else -> R.drawable.mic
        }
        views.setImageViewBitmap(id, picture(size) { canvas, full ->
            val glow = if (now.live) intArrayOf(0xffff7a59.toInt(), 0xfff04545.toInt(), 0xffbf123d.toInt()) else look.glow(now.mode)
            val at = if (now.live) null else floatArrayOf(0.05f, 0.35f, 0.65f, 0.95f)
            val edge = full * 0.07f
            fun shape(from: Float, paint: Paint) = RectF(from, from, full - from, full - from).let { if (look.square) canvas.drawRect(it, paint) else canvas.drawOval(it, paint) }
            if (!now.live) shape(0f, Paint(Paint.ANTI_ALIAS_FLAG).apply { color = ColorUtils.setAlphaComponent(glow[1], 41) })
            shape(edge, Paint(Paint.ANTI_ALIAS_FLAG).apply { shader = LinearGradient(edge, edge, full - edge, full - edge, glow, at, Shader.TileMode.CLAMP) })
            val inside = (full * 0.29f).roundToInt()
            context.getDrawable(sign)!!.mutate().run {
                setTint(if (now.live) Color.WHITE else look["ink"])
                setBounds(inside, inside, full.roundToInt() - inside, full.roundToInt() - inside)
                draw(canvas)
            }
        })
        views.setContentDescription(id, context.getString(if (now.live) now.says else R.string.talk))
        tap(id, "talk")
    }

    private fun picture(size: Int, draw: (Canvas, Float) -> Unit): Bitmap {
        val full = size * context.resources.displayMetrics.density
        return Bitmap.createBitmap(full.roundToInt(), full.roundToInt(), Bitmap.Config.ARGB_8888).also { draw(Canvas(it), full) }
    }

    /** What it does right now, with the time it has been at it. */
    private fun says(id: Int, time: Int, short: Boolean) {
        text(views, id, context.getString(if (short && now.listening) R.string.send else if (short && now.recording) R.string.meeting else now.says), look[if (now.trouble != null) "bad" else "dim"])
        val counts = now.live || now.waits && !short
        show(time, counts)
        views.setChronometer(time, Live.since, null, counts)
        views.setTextColor(time, look["dim"])
    }

    /** "Ask" leads back from an answer; tapped once more it changes over to the kids and back. */
    private fun modes() {
        val kids = now.mode == "kids"
        val asks = kids || now.mode == "ask"
        views.setInt(R.id.modes, "setBackgroundResource", if (look.square) R.drawable.square else R.drawable.card)
        tint(R.id.modes, look["card"])
        one(R.id.ask, context.getString(if (kids) R.string.kids else R.string.ask) + if (asks && now.empty) " ▾" else "", asks, if (!asks) "mode:ask" else if (!now.empty) "home" else if (kids) "mode:ask" else "mode:kids")
        one(R.id.dictate, context.getString(R.string.dictate), now.mode == "dictation", "mode:dictation")
        one(R.id.meeting, context.getString(R.string.meeting), now.mode == "meeting", "mode:meeting")
    }

    private fun one(id: Int, name: String, on: Boolean, to: String) {
        text(views, id, name, look[if (on) "fg" else "dim"])
        views.setInt(id, "setBackgroundResource", if (!on) R.drawable.clear else if (look.square) R.drawable.square else R.drawable.chosen)
        if (on) tint(id, look["off"])
        tap(id, to)
    }

    /** The answer can be scrolled. What is being read out is bright and moves along. */
    private fun read(part: Int) {
        text(views, R.id.question, now.question, look["dim"])
        val items = RemoteViews.RemoteCollectionItems.Builder().setHasStableIds(true).setViewTypeCount(1)
        now.answer.forEachIndexed { i, sentence ->
            val one = RemoteViews(context.packageName, part)
            text(one, R.id.part, sentence, look[if (now.speaks && i != now.part) "dim" else "fg"])
            one.setOnClickFillInIntent(R.id.part, Intent())
            items.addItem(i.toLong(), one)
        }
        views.setRemoteAdapter(R.id.answer, items.build())
        views.setPendingIntentTemplate(R.id.answer, PendingIntent.getActivity(context, 1, Intent(context, MainActivity::class.java), PendingIntent.FLAG_MUTABLE or PendingIntent.FLAG_UPDATE_CURRENT))
        if (now.speaks) views.setScrollPosition(R.id.answer, now.part)
    }

    /** Only what makes sense right now, but each always in its place. */
    private fun row() {
        if (now.listening || now.waits || now.speaks) sign(R.id.left, R.drawable.close, "bad", R.string.stop, "stop")
        else sign(R.id.left, R.drawable.pencil, if (now.fresh) "accent" else "p1", R.string.new_one, "new")
        when {
            now.speaks -> sign(R.id.middle, if (now.paused) R.drawable.play else R.drawable.pause, if (now.paused) "warn" else "fg", if (now.paused) R.string.go_on else R.string.pause, "pause")
            now.unsent -> sign(R.id.middle, R.drawable.again, "warn", R.string.again, "again")
            else -> sign(R.id.middle, R.drawable.play, if (now.busy) "off" else "p2", R.string.read, if (now.busy) "" else "read")
        }
        sign(R.id.mute, if (now.muted) R.drawable.muted else R.drawable.sound, if (now.muted) "warn" else "p3", R.string.sound, "mute")
        show(R.id.server, now.many)
        if (now.many) sign(R.id.server, when (now.place) { "home" -> R.drawable.home; "work" -> R.drawable.work; "cloud" -> R.drawable.cloud; else -> R.drawable.server }, "p0", R.string.server, "server:next")
    }

    private fun sign(id: Int, icon: Int, color: String, name: Int, what: String) {
        views.setImageViewResource(id, icon)
        views.setInt(id, "setColorFilter", look[color])
        views.setContentDescription(id, context.getString(name))
        if (what.isEmpty()) views.setOnClickPendingIntent(id, null) else tap(id, what)
    }

    private fun quota() {
        show(R.id.quota, now.quota != null)
        val quota = now.quota ?: return
        val used = quota.optDouble("used", 0.0).coerceIn(0.0, 1.0).toFloat()
        val full = quota.optString("status", "allowed") != "allowed" || used >= 0.9f
        views.setImageViewBitmap(R.id.quota, picture(30) { canvas, size ->
            val line = size * 0.12f
            val ring = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; strokeWidth = line; strokeCap = Paint.Cap.ROUND }
            val box = RectF(line / 2, line / 2, size - line / 2, size - line / 2)
            canvas.drawOval(box, ring.apply { color = ColorUtils.setAlphaComponent(look["ring0"], 56) })
            canvas.drawArc(box, -90f, 360 * used, false, ring.apply { color = look[if (full) "bad" else "ring0"] })
            val number = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = look["fg"]; textSize = size * 0.38f; textAlign = Paint.Align.CENTER }
            canvas.drawText("${(used * 100).roundToInt()}", size / 2, size / 2 - (number.ascent() + number.descent()) / 2, number)
        })
        views.setContentDescription(R.id.quota, "${context.getString(R.string.quota)} ${(used * 100).roundToInt()} %")
        tap(R.id.quota, "quota")
    }
}
