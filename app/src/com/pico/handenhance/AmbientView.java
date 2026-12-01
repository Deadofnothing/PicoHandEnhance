package com.pico.handenhance;

import android.animation.ArgbEvaluator;
import android.animation.ValueAnimator;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.RadialGradient;
import android.graphics.Shader;
import android.view.View;

/** Warm charcoal canvas with a whisper-soft paper-light glow that shifts gently with state. */
final class AmbientView extends View {

    private final Paint basePaint = new Paint();
    private final Paint linenPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint glowPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private int accent = Ui.ACCENT;
    private int target = Ui.ACCENT;
    private ValueAnimator colorAnim;

    AmbientView(Context c) {
        super(c);
    }

    void setAccent(int color) {
        if (color == target) {
            return;
        }
        target = color;
        if (colorAnim != null) {
            colorAnim.cancel();
        }
        colorAnim = ValueAnimator.ofObject(new ArgbEvaluator(), accent, color);
        colorAnim.setDuration(900);
        colorAnim.addUpdateListener(a -> {
            accent = (Integer) a.getAnimatedValue();
            rebuildGlow();
            invalidate();
        });
        colorAnim.start();
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        basePaint.setShader(new LinearGradient(0, 0, 0, h, Ui.BG, Ui.BG_DEEP, Shader.TileMode.CLAMP));
        linenPaint.setShader(new RadialGradient(w * 0.5f, -h * 0.12f, Math.max(w, h) * 0.8f,
                new int[]{0x0FF0ECE4, 0x05F0ECE4, 0x00000000},
                new float[]{0f, 0.5f, 1f}, Shader.TileMode.CLAMP));
        rebuildGlow();
    }

    private void rebuildGlow() {
        int w = getWidth();
        int h = getHeight();
        if (w == 0 || h == 0) {
            return;
        }
        glowPaint.setShader(new RadialGradient(w * 0.82f, -h * 0.05f, Math.max(w, h) * 0.6f,
                new int[]{Ui.alpha(accent, 0x14), Ui.alpha(accent, 0x06), 0x00000000},
                new float[]{0f, 0.5f, 1f}, Shader.TileMode.CLAMP));
    }

    @Override
    protected void onDraw(Canvas canvas) {
        int w = getWidth();
        int h = getHeight();
        canvas.drawRect(0, 0, w, h, basePaint);
        canvas.drawRect(0, 0, w, h, linenPaint);
        canvas.drawRect(0, 0, w, h, glowPaint);
    }

    @Override
    protected void onDetachedFromWindow() {
        if (colorAnim != null) {
            colorAnim.cancel();
            colorAnim = null;
        }
        super.onDetachedFromWindow();
    }
}
