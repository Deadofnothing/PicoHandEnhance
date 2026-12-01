package com.pico.handenhance;

import android.animation.ValueAnimator;
import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.drawable.RippleDrawable;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.animation.DecelerateInterpolator;
import android.view.animation.LinearInterpolator;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * One of the two engine choice cards. Warm stone surface; the selected card gains a terracotta
 * hairline, a soft tint and a radio mark. A thin progress rail shows switching / cold-loading.
 */
final class EngineOption extends LinearLayout {

    private final Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint strokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint radioPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint railPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF rect = new RectF();
    private final float radius;

    private final Glyph glyph;
    private final FrameLayout iconTile;
    private final TextView tag;
    private final TextView title;
    private final TextView hint;
    private final StatusDot readyDot;
    private final TextView readyLabel;

    private float selected = 0f;
    private float hover = 0f;
    private int railColor = Ui.ACCENT;
    private float railPhase = 0f;
    private boolean loading = false;
    private ValueAnimator selectAnim;
    private ValueAnimator hoverAnim;
    private ValueAnimator railAnim;

    EngineOption(Context c, int glyphType, String titleText, String version, String subtitle) {
        super(c);
        setOrientation(VERTICAL);
        setWillNotDraw(false);
        setClickable(true);
        setFocusable(true);
        setMinimumHeight(Ui.dp(c, 172));
        int pad = Ui.dp(c, 22);
        setPadding(pad, Ui.dp(c, 20), pad, Ui.dp(c, 22));
        radius = Ui.dpf(c, 18);
        strokePaint.setStyle(Paint.Style.STROKE);
        radioPaint.setStrokeWidth(Ui.dpf(c, 1.5f));
        railPaint.setStrokeCap(Paint.Cap.ROUND);
        railPaint.setStrokeWidth(Ui.dpf(c, 2.5f));

        setForeground(new RippleDrawable(ColorStateList.valueOf(Ui.ACCENT_TINT), null,
                Ui.rounded(0xFFFFFFFF, 0, radius, 0)));

        LinearLayout top = new LinearLayout(c);
        top.setOrientation(HORIZONTAL);
        top.setGravity(Gravity.CENTER_VERTICAL);
        addView(top, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));

        iconTile = new FrameLayout(c);
        glyph = new Glyph(glyphType, Ui.dp(c, 24), Ui.TEXT_2, Ui.TEXT_3);
        ImageView iv = new ImageView(c);
        iv.setImageDrawable(glyph);
        iconTile.addView(iv, new FrameLayout.LayoutParams(Ui.dp(c, 24), Ui.dp(c, 24), Gravity.CENTER));
        top.addView(iconTile, new LayoutParams(Ui.dp(c, 44), Ui.dp(c, 44)));

        LinearLayout spacer = new LinearLayout(c);
        top.addView(spacer, new LayoutParams(0, 1, 1f));

        tag = Ui.text(c, "", 12.5f, Ui.TEXT_2, Ui.MEDIUM);
        tag.setSingleLine(true);
        tag.setPadding(Ui.dp(c, 11), Ui.dp(c, 4), Ui.dp(c, 11), Ui.dp(c, 4));
        LayoutParams taglp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        taglp.rightMargin = Ui.dp(c, 34);
        top.addView(tag, taglp);

        title = Ui.text(c, titleText, 21, Ui.TEXT_1, Ui.SERIF);
        LayoutParams tlp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        tlp.topMargin = Ui.dp(c, 16);
        addView(title, tlp);

        TextView ver = Ui.text(c, version, 12.5f, Ui.TEXT_3, Ui.MONO);
        LayoutParams vlp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        vlp.topMargin = Ui.dp(c, 3);
        addView(ver, vlp);

        TextView sub = Ui.text(c, subtitle, 14, Ui.TEXT_2, Ui.REGULAR);
        sub.setLineSpacing(Ui.dpf(c, 2), 1f);
        LayoutParams slp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        slp.topMargin = Ui.dp(c, 10);
        addView(sub, slp);

        hint = Ui.text(c, "", 13, Ui.TEXT_3, Ui.REGULAR);
        hint.setMaxLines(2);
        hint.setEllipsize(TextUtils.TruncateAt.END);
        LayoutParams hlp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        hlp.topMargin = Ui.dp(c, 10);
        addView(hint, hlp);

        LinearLayout ready = new LinearLayout(c);
        ready.setOrientation(HORIZONTAL);
        ready.setGravity(Gravity.CENTER_VERTICAL);
        readyDot = new StatusDot(c, 14);
        ready.addView(readyDot);
        readyLabel = Ui.text(c, "", 12.5f, Ui.TEXT_3, Ui.REGULAR);
        readyLabel.setSingleLine(true);
        LayoutParams rlp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        rlp.leftMargin = Ui.dp(c, 4);
        ready.addView(readyLabel, rlp);
        LayoutParams rowlp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        rowlp.topMargin = Ui.dp(c, 8);
        addView(ready, rowlp);

        applyColors();
    }

    /** Engine readiness line (ready / degraded / initializing / failed), independent of selection. */
    void setReadiness(String text, int tone, boolean pulsing) {
        readyDot.setState(tone, pulsing, false);
        readyLabel.setText(text);
        readyLabel.setTextColor(tone == Ui.NEUTRAL ? Ui.TEXT_3 : Ui.soft(tone, 0.4f));
    }

    /** @param tagColor tone of the state badge; a non-zero {@code loadingColor} shows the progress rail. */
    void setState(boolean isSelected, String tagText, int tagColor, String hintText, int loadingColor) {
        animateSelected(isSelected ? 1f : 0f);
        tag.setText(tagText);
        boolean neutral = tagColor == Ui.NEUTRAL;
        tag.setTextColor(neutral ? Ui.TEXT_2 : Ui.soft(tagColor, 0.3f));
        tag.setBackground(Ui.rounded(neutral ? Ui.INSET : Ui.alpha(tagColor, 0x1A),
                neutral ? Ui.INSET_STROKE : Ui.alpha(tagColor, 0x48),
                Ui.dpf(getContext(), 12), Math.max(1, Ui.dp(getContext(), 1))));
        hint.setText(hintText);
        setLoading(loadingColor != 0, loadingColor);
    }

    private void setLoading(boolean on, int color) {
        if (on) {
            railColor = color;
        }
        if (on == loading) {
            invalidate();
            return;
        }
        loading = on;
        if (railAnim != null) {
            railAnim.cancel();
            railAnim = null;
        }
        if (on && isAttachedToWindow()) {
            startRail();
        }
        invalidate();
    }

    private void startRail() {
        railAnim = ValueAnimator.ofFloat(0f, 1f);
        railAnim.setDuration(1500);
        railAnim.setRepeatCount(ValueAnimator.INFINITE);
        railAnim.setInterpolator(new LinearInterpolator());
        railAnim.addUpdateListener(a -> {
            railPhase = (Float) a.getAnimatedValue();
            invalidate();
        });
        railAnim.start();
    }

    private void animateSelected(float target) {
        if (selectAnim != null) {
            selectAnim.cancel();
        }
        if (!isAttachedToWindow() || !isLaidOut()) {
            selected = target;
            applyColors();
            invalidate();
            return;
        }
        selectAnim = ValueAnimator.ofFloat(selected, target);
        selectAnim.setDuration(320);
        selectAnim.setInterpolator(new DecelerateInterpolator(1.6f));
        selectAnim.addUpdateListener(a -> {
            selected = (Float) a.getAnimatedValue();
            applyColors();
            invalidate();
        });
        selectAnim.start();
    }

    private void animateHover(float target) {
        if (hoverAnim != null) {
            hoverAnim.cancel();
        }
        hoverAnim = ValueAnimator.ofFloat(hover, target);
        hoverAnim.setDuration(160);
        hoverAnim.addUpdateListener(a -> {
            hover = (Float) a.getAnimatedValue();
            invalidate();
        });
        hoverAnim.start();
    }

    private void applyColors() {
        glyph.setColors(Ui.lerp(Ui.TEXT_2, Ui.TEXT_1, selected), Ui.lerp(Ui.TEXT_3, Ui.ACCENT, selected));
        iconTile.setBackground(Ui.rounded(Ui.lerp(Ui.INSET, Ui.ACCENT_TINT, selected),
                Ui.lerp(Ui.INSET_STROKE, Ui.alpha(Ui.ACCENT, 0x55), selected),
                Ui.dpf(getContext(), 12), Math.max(1, Ui.dp(getContext(), 1))));
        title.setTextColor(Ui.lerp(Ui.TEXT_2, Ui.TEXT_1, 0.55f + 0.45f * selected));
    }

    @Override
    public boolean onHoverEvent(MotionEvent event) {
        int a = event.getActionMasked();
        if (a == MotionEvent.ACTION_HOVER_ENTER) {
            animateHover(1f);
        } else if (a == MotionEvent.ACTION_HOVER_EXIT) {
            animateHover(0f);
        }
        return super.onHoverEvent(event);
    }

    @Override
    protected void drawableStateChanged() {
        super.drawableStateChanged();
        invalidate();
    }

    @Override
    protected void onDraw(Canvas canvas) {
        float hair = Math.max(1f, Ui.dpf(getContext(), 1f));
        float sw = hair + hair * 0.5f * selected;
        float focusBoost = (isFocused() || isPressed()) ? 1f : hover;
        rect.set(sw / 2f, sw / 2f, getWidth() - sw / 2f, getHeight() - sw / 2f);

        fillPaint.setColor(Ui.lerp(Ui.SURFACE, Ui.lerp(Ui.SURFACE, Ui.ACCENT, 0.07f), selected));
        canvas.drawRoundRect(rect, radius, radius, fillPaint);

        int idle = Ui.lerp(Ui.SURFACE_STROKE, Ui.HOVER_STROKE, focusBoost);
        int active = Ui.lerp(Ui.alpha(Ui.ACCENT, 0xB0), Ui.ACCENT, focusBoost);
        strokePaint.setStrokeWidth(sw);
        strokePaint.setColor(Ui.lerp(idle, active, selected));
        canvas.drawRoundRect(rect, radius, radius, strokePaint);

        float d = Ui.dpf(getContext(), 1);
        float rcx = getWidth() - getPaddingRight() - 10 * d;
        float rcy = getPaddingTop() + 22 * d;
        radioPaint.setStyle(Paint.Style.STROKE);
        radioPaint.setColor(Ui.lerp(Ui.RAISED_STROKE, Ui.ACCENT, selected));
        canvas.drawCircle(rcx, rcy, 9 * d, radioPaint);
        if (selected > 0.01f) {
            radioPaint.setStyle(Paint.Style.FILL);
            radioPaint.setColor(Ui.alpha(Ui.ACCENT, Math.round(255 * selected)));
            canvas.drawCircle(rcx, rcy, 4.5f * d * selected, radioPaint);
        }

        if (loading) {
            float y = getHeight() - Ui.dpf(getContext(), 8);
            float left = radius;
            float right = getWidth() - radius;
            railPaint.setColor(Ui.alpha(railColor, 0x24));
            canvas.drawLine(left, y, right, y, railPaint);
            float span = (right - left) * 0.28f;
            float head = left - span + (right - left + span) * railPhase;
            float s = Math.max(left, head);
            float e = Math.min(right, head + span);
            if (e > s) {
                railPaint.setColor(railColor);
                canvas.drawLine(s, y, e, y, railPaint);
            }
        }
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        if (loading && railAnim == null) {
            startRail();
        }
    }

    @Override
    protected void onDetachedFromWindow() {
        for (ValueAnimator a : new ValueAnimator[]{selectAnim, hoverAnim, railAnim}) {
            if (a != null) {
                a.cancel();
            }
        }
        selectAnim = null;
        hoverAnim = null;
        railAnim = null;
        super.onDetachedFromWindow();
    }
}
