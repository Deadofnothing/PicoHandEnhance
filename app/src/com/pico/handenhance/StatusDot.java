package com.pico.handenhance;

import android.animation.ValueAnimator;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.View;
import android.view.animation.AccelerateDecelerateInterpolator;

/** Calm indicator dot with an optional slow breathing halo. */
final class StatusDot extends View {

    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final int sizePx;
    private int color = Ui.NEUTRAL;
    private boolean pulsing = false;
    private long periodMs = 2200;
    private float phase = 0f;
    private ValueAnimator anim;

    StatusDot(Context c, int sizeDp) {
        super(c);
        sizePx = Ui.dp(c, sizeDp);
    }

    void setState(int color, boolean pulsing, boolean fast) {
        long period = fast ? 1200 : 2200;
        boolean restart = this.pulsing != pulsing || this.periodMs != period;
        this.color = color;
        this.pulsing = pulsing;
        this.periodMs = period;
        if (restart) {
            stop();
            if (pulsing && isAttachedToWindow()) {
                start();
            }
        }
        invalidate();
    }

    private void start() {
        anim = ValueAnimator.ofFloat(0f, 1f);
        anim.setDuration(periodMs);
        anim.setRepeatCount(ValueAnimator.INFINITE);
        anim.setInterpolator(new AccelerateDecelerateInterpolator());
        anim.addUpdateListener(a -> {
            phase = (Float) a.getAnimatedValue();
            invalidate();
        });
        anim.start();
    }

    private void stop() {
        if (anim != null) {
            anim.cancel();
            anim = null;
        }
        phase = 0f;
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        setMeasuredDimension(sizePx, sizePx);
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        if (pulsing && anim == null) {
            start();
        }
    }

    @Override
    protected void onDetachedFromWindow() {
        stop();
        super.onDetachedFromWindow();
    }

    @Override
    protected void onDraw(Canvas canvas) {
        float cx = getWidth() / 2f;
        float cy = getHeight() / 2f;
        float max = Math.min(cx, cy);
        float core = max * 0.38f;
        if (pulsing) {
            paint.setColor(Ui.alpha(color, (int) (0x60 * (1f - phase))));
            canvas.drawCircle(cx, cy, core + (max - core) * phase, paint);
        }
        paint.setColor(Ui.alpha(color, 0x2A));
        canvas.drawCircle(cx, cy, core * 1.7f, paint);
        paint.setColor(color);
        canvas.drawCircle(cx, cy, core, paint);
    }
}
