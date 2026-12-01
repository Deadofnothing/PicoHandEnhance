package com.pico.handenhance;

import android.animation.ValueAnimator;
import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.drawable.RippleDrawable;
import android.graphics.drawable.StateListDrawable;
import android.view.Gravity;
import android.view.View;
import android.view.animation.DecelerateInterpolator;
import android.widget.LinearLayout;
import android.widget.TextView;

/** Settings row with a title, a quiet description and a terracotta switch; the whole row is the hit target. */
final class ToggleRow extends LinearLayout {

    interface Listener {
        void onToggle(boolean wantOn);
    }

    private final SwitchView sw;
    private final TextView title;
    private final TextView desc;
    private boolean checked = false;

    ToggleRow(Context c, String titleText, String descText, Listener listener) {
        super(c);
        setOrientation(HORIZONTAL);
        setGravity(Gravity.CENTER_VERTICAL);
        setMinimumHeight(Ui.dp(c, 64));
        int ph = Ui.dp(c, 14);
        setPadding(ph, Ui.dp(c, 12), ph, Ui.dp(c, 12));
        setClickable(true);
        setFocusable(true);
        float r = Ui.dpf(c, 12);
        StateListDrawable hover = new StateListDrawable();
        hover.setEnterFadeDuration(120);
        hover.setExitFadeDuration(160);
        hover.addState(new int[]{android.R.attr.state_hovered}, Ui.rounded(0x0AF0ECE4, 0, r, 0));
        hover.addState(new int[]{android.R.attr.state_focused}, Ui.rounded(0x0AF0ECE4, 0, r, 0));
        hover.addState(new int[0], Ui.rounded(0x00000000, 0, r, 0));
        setBackground(new RippleDrawable(ColorStateList.valueOf(Ui.ACCENT_TINT_SOFT), hover,
                Ui.rounded(0xFFFFFFFF, 0, r, 0)));

        LinearLayout text = new LinearLayout(c);
        text.setOrientation(VERTICAL);
        addView(text, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));
        title = Ui.text(c, titleText, 16, Ui.TEXT_1, Ui.MEDIUM);
        text.addView(title);
        desc = Ui.text(c, descText, 13.5f, Ui.TEXT_2, Ui.REGULAR);
        desc.setLineSpacing(Ui.dpf(c, 2), 1f);
        LayoutParams dlp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        dlp.topMargin = Ui.dp(c, 3);
        text.addView(desc, dlp);

        sw = new SwitchView(c);
        LayoutParams slp = new LayoutParams(Ui.dp(c, 48), Ui.dp(c, 28));
        slp.leftMargin = Ui.dp(c, 18);
        addView(sw, slp);

        setOnClickListener(v -> listener.onToggle(!checked));
    }

    void setChecked(boolean on, boolean animate) {
        checked = on;
        sw.setOn(on, animate && isLaidOut());
    }

    void setDescription(CharSequence text) {
        desc.setText(text);
    }

    @Override
    public void setEnabled(boolean enabled) {
        super.setEnabled(enabled);
        setAlpha(enabled ? 1f : 0.5f);
    }

    private static final class SwitchView extends View {
        private final Paint track = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint knob = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF rect = new RectF();
        private float pos = 0f;
        private ValueAnimator anim;

        SwitchView(Context c) {
            super(c);
            stroke.setStyle(Paint.Style.STROKE);
            stroke.setStrokeWidth(Math.max(1f, Ui.dpf(c, 1)));
        }

        void setOn(boolean on, boolean animate) {
            float target = on ? 1f : 0f;
            if (anim != null) {
                anim.cancel();
                anim = null;
            }
            if (!animate) {
                pos = target;
                invalidate();
                return;
            }
            anim = ValueAnimator.ofFloat(pos, target);
            anim.setDuration(220);
            anim.setInterpolator(new DecelerateInterpolator(1.5f));
            anim.addUpdateListener(a -> {
                pos = (Float) a.getAnimatedValue();
                invalidate();
            });
            anim.start();
        }

        @Override
        protected void onDraw(Canvas canvas) {
            float w = getWidth();
            float h = getHeight();
            float half = stroke.getStrokeWidth() / 2f;
            rect.set(half, half, w - half, h - half);
            float r = rect.height() / 2f;
            track.setColor(Ui.lerp(Ui.INSET, Ui.ACCENT, pos));
            canvas.drawRoundRect(rect, r, r, track);
            stroke.setColor(Ui.lerp(Ui.RAISED_STROKE, Ui.ACCENT, pos));
            canvas.drawRoundRect(rect, r, r, stroke);
            float kr = r - Ui.dpf(getContext(), 4);
            float cx = r + (w - 2f * r) * pos;
            knob.setColor(Ui.lerp(Ui.TEXT_2, Ui.ON_ACCENT, pos));
            canvas.drawCircle(cx, h / 2f, kr, knob);
        }

        @Override
        protected void onDetachedFromWindow() {
            if (anim != null) {
                anim.cancel();
                anim = null;
            }
            super.onDetachedFromWindow();
        }
    }
}
