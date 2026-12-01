package com.pico.handenhance;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.graphics.drawable.StateListDrawable;
import android.util.TypedValue;
import android.view.View;
import android.widget.TextView;

/** Claude warm-dark design tokens and drawable factories shared by the panel UI. */
final class Ui {

    static final int BG = 0xFF1A1917;
    static final int BG_DEEP = 0xFF161513;
    static final int SURFACE = 0xFF252421;
    static final int SURFACE_STROKE = 0xFF36342F;
    static final int INSET = 0xFF1E1D1B;
    static final int INSET_STROKE = 0xFF2F2D29;
    static final int RAISED = 0xFF302E2A;
    static final int RAISED_STROKE = 0xFF45423C;
    static final int HOVER_STROKE = 0xFF5A554D;
    static final int DIVIDER = 0xFF2E2C28;

    static final int TEXT_1 = 0xFFF0ECE4;
    static final int TEXT_2 = 0xFFA69F93;
    static final int TEXT_3 = 0xFF787268;
    static final int LOG_TEXT = 0xFFD8D2C7;
    static final int LOG_VALUE = 0xFFE6A68C;

    static final int ACCENT = 0xFFD97757;
    static final int ACCENT_PRESSED = 0xFFC6613F;
    static final int ACCENT_TINT = 0x22D97757;
    static final int ACCENT_TINT_SOFT = 0x16D97757;
    static final int ON_ACCENT = 0xFFFFF8F3;

    static final int SAGE = 0xFF6FA07A;
    static final int AMBER = 0xFFD9A05B;
    static final int DANGER = 0xFFD96B5B;
    static final int NEUTRAL = 0xFF8A8378;

    static final Typeface SERIF = Typeface.create(Typeface.SERIF, 400, false);
    static final Typeface REGULAR = Typeface.create(Typeface.SANS_SERIF, 400, false);
    static final Typeface MEDIUM = Typeface.create(Typeface.SANS_SERIF, 500, false);
    static final Typeface BOLD = Typeface.create(Typeface.SANS_SERIF, 600, false);
    static final Typeface MONO = Typeface.MONOSPACE;

    private Ui() {
    }

    static float dpf(Context c, float v) {
        return TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, c.getResources().getDisplayMetrics());
    }

    static int dp(Context c, float v) {
        return Math.round(dpf(c, v));
    }

    static int alpha(int color, int a) {
        return (color & 0x00FFFFFF) | ((Math.max(0, Math.min(255, a))) << 24);
    }

    static int lerp(int from, int to, float t) {
        t = Math.max(0f, Math.min(1f, t));
        int a = Math.round(Color.alpha(from) + (Color.alpha(to) - Color.alpha(from)) * t);
        int r = Math.round(Color.red(from) + (Color.red(to) - Color.red(from)) * t);
        int g = Math.round(Color.green(from) + (Color.green(to) - Color.green(from)) * t);
        int b = Math.round(Color.blue(from) + (Color.blue(to) - Color.blue(from)) * t);
        return Color.argb(a, r, g, b);
    }

    /** Tone mixed toward cream so semantic colors stay legible as text on warm charcoal. */
    static int soft(int tone, float t) {
        return lerp(tone, TEXT_1, t);
    }

    static TextView text(Context c, CharSequence s, float sp, int color, Typeface tf) {
        TextView tv = new TextView(c);
        tv.setText(s);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        tv.setTextColor(color);
        tv.setTypeface(tf);
        tv.setIncludeFontPadding(true);
        return tv;
    }

    static GradientDrawable rounded(int fill, int stroke, float radiusPx, int strokePx) {
        GradientDrawable gd = new GradientDrawable();
        gd.setShape(GradientDrawable.RECTANGLE);
        gd.setCornerRadius(radiusPx);
        gd.setColor(fill);
        if (strokePx > 0) {
            gd.setStroke(strokePx, stroke);
        }
        return gd;
    }

    /** Warm stone card with a crisp hairline border. */
    static Drawable card(Context c) {
        return rounded(SURFACE, SURFACE_STROKE, dpf(c, 18), Math.max(1, dp(c, 1)));
    }

    static GradientDrawable tile(Context c, int tone, float radiusDp) {
        return rounded(alpha(tone, 0x1F), alpha(tone, 0x40), dpf(c, radiusDp), Math.max(1, dp(c, 1)));
    }

    static View divider(Context c) {
        View v = new View(c);
        v.setBackgroundColor(DIVIDER);
        return v;
    }

    /** Interactive surface: hairline that warms on hover / focus, deeper fill and ripple on press. */
    static Drawable interactive(Context c, int fill, int pressFill, int stroke, int hoverStroke,
                                int ripple, float radiusDp) {
        float r = dpf(c, radiusDp);
        int sw = Math.max(1, dp(c, 1));
        StateListDrawable s = new StateListDrawable();
        s.setEnterFadeDuration(120);
        s.setExitFadeDuration(180);
        s.addState(new int[]{-android.R.attr.state_enabled}, rounded(fill, stroke, r, sw));
        s.addState(new int[]{android.R.attr.state_pressed}, rounded(pressFill, hoverStroke, r, sw));
        s.addState(new int[]{android.R.attr.state_hovered}, rounded(fill, hoverStroke, r, dp(c, 1.5f)));
        s.addState(new int[]{android.R.attr.state_focused}, rounded(fill, hoverStroke, r, dp(c, 1.5f)));
        s.addState(new int[0], rounded(fill, stroke, r, sw));
        return new RippleDrawable(ColorStateList.valueOf(ripple), s, rounded(0xFFFFFFFF, 0, r, 0));
    }
}
