package io.github.manusoftai.kiste;

import android.app.Activity;
import android.appwidget.AppWidgetHost;
import android.appwidget.AppWidgetManager;
import android.content.ComponentName;
import android.os.Bundle;
import android.util.SizeF;
import android.widget.FrameLayout;
import java.util.List;

/**
 * A home screen with nothing but the widget: the one of the emulator puts a new widget into a queue and often leaves it there. A program of its
 * own, as every home screen, so in Java: Kotlin is only inside the app. It needs `appwidget grantbind`.
 */
public class HomeScreen extends Activity {
    private AppWidgetHost host;

    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        host = new AppWidgetHost(this, 1);
        host.deleteHost();
        int id = host.allocateAppWidgetId();
        AppWidgetManager all = AppWidgetManager.getInstance(this);
        ComponentName ours = new ComponentName("io.github.manusoftai.kiste", "io.github.manusoftai.kiste.HomeWidget");
        if (!all.bindAppWidgetIdIfAllowed(id, ours)) throw new IllegalStateException("appwidget grantbind is missing");
        int wide = getIntent().getIntExtra("wide", 360), high = getIntent().getIntExtra("high", 400);
        float dp = getResources().getDisplayMetrics().density;
        var view = host.createView(this, id, all.getAppWidgetInfo(id));
        view.updateAppWidgetSize(new Bundle(), List.of(new SizeF(wide, high)));
        var room = new FrameLayout(this);
        var place = new FrameLayout.LayoutParams((int) (wide * dp), (int) (high * dp));
        place.topMargin = (int) (80 * dp);
        room.addView(view, place);
        setContentView(room);
    }

    @Override protected void onStart() {
        super.onStart();
        host.startListening();
    }

    @Override protected void onStop() {
        super.onStop();
        host.stopListening();
    }
}
