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
import android.view.animation.DecelerateInterpolator;
import android.widget.LinearLayout;
import android.widget.TextView;

/** N-option segmented control: warm inset track, raised sliding thumb with a terracotta mark. */
final class SegmentedControl extends LinearLayout {

    interface Listener {
        void onSegmentClicked(int index);
    }

    private final Paint trackPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint trackStroke = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint thumbPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint thumbStroke = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint markPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF rect = new RectF();
    private final LinearLayout[] segments;
    private final TextView[] titles;
    private final TextView[] subs;
    private final int count;
    private final float radius;
    private final int pad;

    private float position = 0f;
    private int selectedIndex = -1;
    private ValueAnimator anim;

    SegmentedControl(Context c, String[] titleTexts, String[] subTexts, Listener listener) {
        super(c);
        count = titleTexts.length;
        segments = new LinearLayout[count];
        titles = new TextView[count];
        subs = new TextView[count];
        setOrientation(HORIZONTAL);
        setWillNotDraw(false);
        pad = Ui.dp(c, 4);
        setPadding(pad, pad, pad, pad);
        radius = Ui.dpf(c, 14);
        trackPaint.setColor(Ui.INSET);
        trackStroke.setStyle(Paint.Style.STROKE);
        trackStroke.setStrokeWidth(Math.max(1f, Ui.dpf(c, 1)));
        trackStroke.setColor(Ui.INSET_STROKE);
        thumbPaint.setColor(Ui.RAISED);
        thumbStroke.setStyle(Paint.Style.STROKE);
        thumbStroke.setStrokeWidth(Math.max(1f, Ui.dpf(c, 1)));
        thumbStroke.setColor(Ui.RAISED_STROKE);
        markPaint.setColor(Ui.ACCENT);
        markPaint.setStrokeCap(Paint.Cap.ROUND);
        markPaint.setStrokeWidth(Ui.dpf(c, 2.5f));

        float segR = radius - pad;
        for (int i = 0; i < count; i++) {
            final int idx = i;
            LinearLayout seg = new LinearLayout(c);
            seg.setOrientation(VERTICAL);
            seg.setGravity(Gravity.CENTER);
            seg.setMinimumHeight(Ui.dp(c, 48));
            seg.setPadding(Ui.dp(c, 4), Ui.dp(c, 6), Ui.dp(c, 4), Ui.dp(c, 8));
            seg.setClickable(true);
            seg.setFocusable(true);
            StateListDrawable hover = new StateListDrawable();
            hover.setEnterFadeDuration(120);
            hover.setExitFadeDuration(160);
            hover.addState(new int[]{android.R.attr.state_hovered}, Ui.rounded(0x0DF0ECE4, 0, segR, 0));
            hover.addState(new int[]{android.R.attr.state_focused}, Ui.rounded(0x0DF0ECE4, 0, segR, 0));
            hover.addState(new int[0], Ui.rounded(0x00000000, 0, segR, 0));
            seg.setBackground(new RippleDrawable(ColorStateList.valueOf(Ui.ACCENT_TINT), hover,
                    Ui.rounded(0xFFFFFFFF, 0, segR, 0)));
            seg.setOnClickListener(v -> listener.onSegmentClicked(idx));
            titles[i] = Ui.text(c, titleTexts[i], 16, Ui.TEXT_2, Ui.MEDIUM);
            titles[i].setGravity(Gravity.CENTER);
            seg.addView(titles[i]);
            if (subTexts != null) {
                subs[i] = Ui.text(c, subTexts[i], 12, Ui.TEXT_3, Ui.REGULAR);
                subs[i].setGravity(Gravity.CENTER);
                seg.addView(subs[i]);
            }
            segments[i] = seg;
            addView(seg, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));
        }
    }

    void setSelectedIndex(int index) {
        if (index == selectedIndex) {
            return;
        }
        boolean first = selectedIndex < 0 || !isLaidOut();
        selectedIndex = index;
        float target = index < 0 ? 0f : index;
        if (anim != null) {
            anim.cancel();
        }
        if (first) {
            position = target;
            invalidate();
        } else {
            anim = ValueAnimator.ofFloat(position, target);
            anim.setDuration(300);
            anim.setInterpolator(new DecelerateInterpolator(1.8f));
            anim.addUpdateListener(a -> {
                position = (Float) a.getAnimatedValue();
                invalidate();
            });
            anim.start();
        }
        for (int i = 0; i < count; i++) {
            boolean on = i == index;
            titles[i].setTextColor(on ? Ui.TEXT_1 : Ui.TEXT_2);
            if (subs[i] != null) {
                subs[i].setTextColor(on ? Ui.soft(Ui.ACCENT, 0.15f) : Ui.TEXT_3);
            }
            segments[i].setSelected(on);
        }
    }

    @Override
    public void setEnabled(boolean enabled) {
        super.setEnabled(enabled);
        for (LinearLayout s : segments) {
            s.setEnabled(enabled);
        }
        setAlpha(enabled ? 1f : 0.5f);
    }

    @Override
    protected void onDraw(Canvas canvas) {
        float half = trackStroke.getStrokeWidth() / 2f;
        rect.set(half, half, getWidth() - half, getHeight() - half);
        canvas.drawRoundRect(rect, radius, radius, trackPaint);
        canvas.drawRoundRect(rect, radius, radius, trackStroke);
        if (selectedIndex < 0) {
            return;
        }
        float segW = (getWidth() - pad * 2f) / count;
        float left = pad + segW * position;
        rect.set(left, pad, left + segW, getHeight() - pad);
        float r = radius - pad;
        canvas.drawRoundRect(rect, r, r, thumbPaint);
        canvas.drawRoundRect(rect, r, r, thumbStroke);
        float cx = rect.centerX();
        float mw = Math.min(Ui.dpf(getContext(), 9), segW * 0.18f);
        float y = rect.bottom - Ui.dpf(getContext(), 5);
        canvas.drawLine(cx - mw, y, cx + mw, y, markPaint);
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
