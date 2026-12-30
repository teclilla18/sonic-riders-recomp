package net.srnative.sonicriders.standalone;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.os.SystemClock;
import android.view.View;

/** The game's start-up logo on black with "Updating..." fading in and out and a bar: the same picture as on the PC (runtime/src/menu.cpp
 *  update_window). Drawn in its units, a picture 1280 wide and 720 high; upright phones see the middle of it, larger. */
final class UpdateScreen extends View {
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final RectF box = new RectF();
    private Bitmap logo;
    private String what = "", right = "";
    private float part;

    UpdateScreen(Context context) {
        super(context);
        setBackgroundColor(0xff000000);
        setClickable(true);  // the page under it gets no taps
        setContentDescription("Updating");
        try (var in = context.getAssets().open("logo.png")) {
            logo = BitmapFactory.decodeStream(in);
        } catch (java.io.IOException ignored) { }
    }

    void show(String what, float part, String right) {
        this.what = what;
        this.right = right;
        this.part = Math.max(0, Math.min(1, part));
        invalidate();
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        float scale = Math.min(getHeight() / 720f, getWidth() / 640f);
        canvas.translate(getWidth() / 2f, (getHeight() - 720 * scale) / 2f);
        canvas.scale(scale, scale);
        paint.setColor(0xffffffff);
        if (logo != null) {
            float h = 500f * logo.getHeight() / logo.getWidth();
            box.set(-250, 330 - h, 250, 330);
            canvas.drawBitmap(logo, null, box, paint);
        }
        float t = SystemClock.uptimeMillis() % 2400 / 2400f, glow = .25f + .75f * (.5f + .5f * (float) Math.cos(t * 2 * Math.PI));
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTextSize(32);
        paint.setAlpha((int) (255 * glow));
        canvas.drawText("Updating...", 0, 440, paint);
        box.set(-280, 492, 280, 514);
        paint.setColor(0x1effffff);
        canvas.drawRoundRect(box, 11, 11, paint);
        if (part > 0) {
            box.right = -280 + Math.max(22, 560 * part);
            paint.setColor(0xff4da8ff);
            canvas.drawRoundRect(box, 11, 11, paint);
        }
        box.right = 280;
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(1.5f);
        paint.setColor(0x5affffff);
        canvas.drawRoundRect(box, 11, 11, paint);
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(0xffa8b4d8);
        paint.setTextSize(21);
        paint.setTextAlign(right.isEmpty() ? Paint.Align.CENTER : Paint.Align.LEFT);
        canvas.drawText(what, right.isEmpty() ? 0 : -276, 546, paint);
        paint.setTextAlign(Paint.Align.RIGHT);
        canvas.drawText(right, 276, 546, paint);
        if (getVisibility() == VISIBLE) postInvalidateDelayed(40);
    }
}
