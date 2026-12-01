package com.pico.handenhance;

import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.drawable.Drawable;

/** Fine line icons drawn on a 24-unit grid; scales crisply to any size. */
final class Glyph extends Drawable {

    static final int HAND = 0;
    static final int CHIP = 1;
    static final int REFRESH = 2;
    static final int CALIBRATE = 3;
    static final int POWER = 4;
    static final int PULSE = 5;
    static final int TERMINAL = 6;
    static final int WARN = 7;
    static final int GAUGE = 8;
    static final int HAND_ORBIT = 9;
    static final int LAYERS = 10;
    static final int CONTROLLER = 11;
    static final int SHIELD = 12;
    static final int RETRY = 13;
    static final int CHECK = 14;

    private final int type;
    private final int sizePx;
    private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path path = new Path();
    private final RectF rect = new RectF();
    private int color;
    private int accent;

    Glyph(int type, int sizePx, int color) {
        this(type, sizePx, color, color);
    }

    Glyph(int type, int sizePx, int color, int accent) {
        this.type = type;
        this.sizePx = sizePx;
        this.color = color;
        this.accent = accent;
        stroke.setStyle(Paint.Style.STROKE);
        stroke.setStrokeCap(Paint.Cap.ROUND);
        stroke.setStrokeJoin(Paint.Join.ROUND);
        fill.setStyle(Paint.Style.FILL);
    }

    void setColors(int color, int accent) {
        this.color = color;
        this.accent = accent;
        invalidateSelf();
    }

    @Override
    public int getIntrinsicWidth() {
        return sizePx;
    }

    @Override
    public int getIntrinsicHeight() {
        return sizePx;
    }

    @Override
    public void draw(Canvas c) {
        Rect b = getBounds();
        float s = Math.min(b.width(), b.height()) / 24f;
        int save = c.save();
        c.translate(b.left + (b.width() - 24f * s) / 2f, b.top + (b.height() - 24f * s) / 2f);
        c.scale(s, s);
        stroke.setStrokeWidth(1.6f);
        stroke.setColor(color);
        fill.setColor(accent);
        switch (type) {
            case HAND:
                drawHand(c);
                break;
            case CHIP:
                drawChip(c);
                break;
            case REFRESH:
                rect.set(5f, 5f, 19f, 19f);
                c.drawArc(rect, -60f, 290f, false, stroke);
                path.reset();
                path.moveTo(15.2f, 3.6f);
                path.lineTo(15.6f, 6.6f);
                path.lineTo(18.6f, 6.0f);
                c.drawPath(path, stroke);
                break;
            case RETRY:
                rect.set(4.5f, 5f, 19.5f, 20f);
                c.drawArc(rect, 200f, 280f, false, stroke);
                path.reset();
                path.moveTo(3.6f, 8.2f);
                path.lineTo(5.2f, 11.4f);
                path.lineTo(8.4f, 9.8f);
                c.drawPath(path, stroke);
                c.drawCircle(12f, 12.5f, 1.5f, fill);
                break;
            case CALIBRATE:
                c.drawCircle(12f, 12f, 7f, stroke);
                c.drawLine(12f, 2.5f, 12f, 6f, stroke);
                c.drawLine(12f, 18f, 12f, 21.5f, stroke);
                c.drawLine(2.5f, 12f, 6f, 12f, stroke);
                c.drawLine(18f, 12f, 21.5f, 12f, stroke);
                c.drawCircle(12f, 12f, 2f, fill);
                break;
            case POWER:
                rect.set(5f, 5.5f, 19f, 19.5f);
                c.drawArc(rect, -55f, 290f, false, stroke);
                c.drawLine(12f, 3.5f, 12f, 11f, stroke);
                break;
            case PULSE:
                path.reset();
                path.moveTo(2.5f, 12.5f);
                path.lineTo(7f, 12.5f);
                path.lineTo(9.5f, 6f);
                path.lineTo(13.5f, 18.5f);
                path.lineTo(16f, 12.5f);
                path.lineTo(21.5f, 12.5f);
                c.drawPath(path, stroke);
                break;
            case TERMINAL:
                rect.set(3f, 4.5f, 21f, 19.5f);
                c.drawRoundRect(rect, 3f, 3f, stroke);
                path.reset();
                path.moveTo(7f, 9.5f);
                path.lineTo(10f, 12f);
                path.lineTo(7f, 14.5f);
                c.drawPath(path, stroke);
                stroke.setColor(accent);
                c.drawLine(12.5f, 15f, 16.5f, 15f, stroke);
                break;
            case WARN:
                path.reset();
                path.moveTo(12f, 3.8f);
                path.lineTo(21.2f, 19.6f);
                path.lineTo(2.8f, 19.6f);
                path.close();
                c.drawPath(path, stroke);
                c.drawLine(12f, 9.5f, 12f, 13.8f, stroke);
                fill.setColor(color);
                c.drawCircle(12f, 16.8f, 1f, fill);
                break;
            case GAUGE:
                rect.set(3.5f, 5f, 20.5f, 22f);
                c.drawArc(rect, 160f, 220f, false, stroke);
                stroke.setColor(accent);
                c.drawLine(12f, 13.5f, 16.5f, 9f, stroke);
                fill.setColor(accent);
                c.drawCircle(12f, 13.5f, 1.6f, fill);
                break;
            case HAND_ORBIT:
                drawHandOrbit(c);
                break;
            case LAYERS:
                path.reset();
                path.moveTo(12f, 3.5f);
                path.lineTo(21f, 8.2f);
                path.lineTo(12f, 12.9f);
                path.lineTo(3f, 8.2f);
                path.close();
                c.drawPath(path, stroke);
                path.reset();
                path.moveTo(3f, 12.2f);
                path.lineTo(12f, 16.9f);
                path.lineTo(21f, 12.2f);
                c.drawPath(path, stroke);
                stroke.setColor(accent);
                path.reset();
                path.moveTo(3f, 16.2f);
                path.lineTo(12f, 20.9f);
                path.lineTo(21f, 16.2f);
                c.drawPath(path, stroke);
                break;
            case CONTROLLER:
                path.reset();
                path.moveTo(7.2f, 7.5f);
                path.lineTo(16.8f, 7.5f);
                path.cubicTo(19.6f, 7.5f, 21.2f, 10f, 21.4f, 13.6f);
                path.cubicTo(21.6f, 17.4f, 19.4f, 18.8f, 17.6f, 17f);
                path.lineTo(15.6f, 15f);
                path.lineTo(8.4f, 15f);
                path.lineTo(6.4f, 17f);
                path.cubicTo(4.6f, 18.8f, 2.4f, 17.4f, 2.6f, 13.6f);
                path.cubicTo(2.8f, 10f, 4.4f, 7.5f, 7.2f, 7.5f);
                path.close();
                c.drawPath(path, stroke);
                c.drawLine(7.5f, 10f, 7.5f, 13f, stroke);
                c.drawLine(6f, 11.5f, 9f, 11.5f, stroke);
                c.drawCircle(16.2f, 10.6f, 1.05f, fill);
                c.drawCircle(18f, 12.6f, 1.05f, fill);
                break;
            case SHIELD:
                path.reset();
                path.moveTo(12f, 3f);
                path.lineTo(19.5f, 5.8f);
                path.lineTo(19.5f, 11.5f);
                path.cubicTo(19.5f, 16f, 16.4f, 19.6f, 12f, 21f);
                path.cubicTo(7.6f, 19.6f, 4.5f, 16f, 4.5f, 11.5f);
                path.lineTo(4.5f, 5.8f);
                path.close();
                c.drawPath(path, stroke);
                stroke.setColor(accent);
                path.reset();
                path.moveTo(8.6f, 12f);
                path.lineTo(11f, 14.4f);
                path.lineTo(15.6f, 9.6f);
                c.drawPath(path, stroke);
                break;
            case CHECK:
                stroke.setStrokeWidth(2f);
                path.reset();
                path.moveTo(5.5f, 12.5f);
                path.lineTo(10f, 17f);
                path.lineTo(18.5f, 7.5f);
                c.drawPath(path, stroke);
                break;
            default:
                break;
        }
        c.restoreToCount(save);
    }

    /** Claude-styled small hand framed by twin hot-switch orbit arcs. */
    private void drawHandOrbit(Canvas c) {
        // Upper Quest orbit arc (terracotta) + lower Stock orbit arc (warm stone)
        stroke.setStrokeWidth(1.25f);
        stroke.setColor(accent);
        rect.set(2.2f, 2.2f, 21.8f, 21.8f);
        c.drawArc(rect, 200f, 102f, false, stroke);
        fill.setColor(accent);
        c.drawCircle(17.1f, 3.6f, 1.1f, fill);

        stroke.setColor(Ui.alpha(color, 0x7A));
        c.drawArc(rect, 20f, 102f, false, stroke);
        fill.setColor(Ui.alpha(color, 0x99));
        c.drawCircle(6.9f, 20.4f, 1.0f, fill);

        // Compact hand silhouette in warm cream
        stroke.setStrokeWidth(1.55f);
        stroke.setColor(color);
        path.reset();
        path.moveTo(8.3f, 12.7f);
        path.lineTo(8.3f, 9.1f);
        path.moveTo(10.5f, 11.7f);
        path.lineTo(10.5f, 6.8f);
        path.moveTo(12.7f, 11.7f);
        path.lineTo(12.7f, 6.4f);
        path.moveTo(14.9f, 12.1f);
        path.lineTo(14.9f, 8.0f);
        c.drawPath(path, stroke);

        path.reset();
        path.moveTo(14.9f, 12.1f);
        path.lineTo(14.9f, 13.5f);
        path.lineTo(16.1f, 11.7f);
        path.cubicTo(16.7f, 10.8f, 18.1f, 11.3f, 17.7f, 12.4f);
        path.lineTo(15.8f, 16.9f);
        path.cubicTo(15.0f, 18.6f, 13.6f, 19.4f, 11.9f, 19.4f);
        path.lineTo(11.3f, 19.4f);
        path.cubicTo(9.5f, 19.4f, 8.3f, 18.0f, 8.3f, 16.2f);
        path.lineTo(8.3f, 12.7f);
        c.drawPath(path, stroke);

        // Terracotta tracked fingertip dots + warm palm node
        fill.setColor(accent);
        c.drawCircle(8.3f, 7.6f, 0.85f, fill);
        c.drawCircle(10.5f, 5.4f, 0.85f, fill);
        c.drawCircle(12.7f, 5.0f, 0.85f, fill);
        c.drawCircle(14.9f, 6.6f, 0.85f, fill);
        fill.setColor(Ui.soft(accent, 0.35f));
        c.drawCircle(11.8f, 15.6f, 1.15f, fill);
    }

    private void drawHand(Canvas c) {
        stroke.setStrokeWidth(1.6f);
        path.reset();
        path.moveTo(7.2f, 12.6f);
        path.lineTo(7.2f, 7.6f);
        path.moveTo(10.1f, 11.2f);
        path.lineTo(10.1f, 4.6f);
        path.moveTo(13.0f, 11.2f);
        path.lineTo(13.0f, 4.2f);
        path.moveTo(15.9f, 11.6f);
        path.lineTo(15.9f, 6.2f);
        c.drawPath(path, stroke);

        path.reset();
        path.moveTo(15.9f, 11.6f);
        path.lineTo(15.9f, 13.4f);
        path.lineTo(17.4f, 11.0f);
        path.cubicTo(18.1f, 9.9f, 19.9f, 10.5f, 19.4f, 11.9f);
        path.lineTo(17.0f, 17.6f);
        path.cubicTo(16.0f, 19.9f, 14.2f, 21.0f, 12.0f, 21.0f);
        path.lineTo(11.2f, 21.0f);
        path.cubicTo(8.9f, 21.0f, 7.2f, 19.2f, 7.2f, 16.9f);
        path.lineTo(7.2f, 12.6f);
        c.drawPath(path, stroke);

        c.drawCircle(11.6f, 15.8f, 1.5f, fill);
    }

    private void drawChip(Canvas c) {
        rect.set(6f, 6f, 18f, 18f);
        c.drawRoundRect(rect, 2.6f, 2.6f, stroke);
        for (int i = 0; i < 3; i++) {
            float p = 9f + i * 3f;
            c.drawLine(p, 2.8f, p, 6f, stroke);
            c.drawLine(p, 18f, p, 21.2f, stroke);
            c.drawLine(2.8f, p, 6f, p, stroke);
            c.drawLine(18f, p, 21.2f, p, stroke);
        }
        rect.set(9.6f, 9.6f, 14.4f, 14.4f);
        c.drawRoundRect(rect, 1.2f, 1.2f, fill);
    }

    @Override
    public void setAlpha(int alpha) {
        stroke.setAlpha(alpha);
        fill.setAlpha(alpha);
    }

    @Override
    public void setColorFilter(ColorFilter colorFilter) {
        stroke.setColorFilter(colorFilter);
        fill.setColorFilter(colorFilter);
    }

    @Override
    @SuppressWarnings("deprecation")
    public int getOpacity() {
        return PixelFormat.TRANSLUCENT;
    }
}
