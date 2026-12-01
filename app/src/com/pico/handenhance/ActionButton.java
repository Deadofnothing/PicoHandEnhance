package com.pico.handenhance;

import android.content.Context;
import android.view.Gravity;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

/** Ray-friendly button (≥48dp): filled terracotta primary, warm-surface secondary, or danger outline. */
final class ActionButton extends LinearLayout {

    static final int PRIMARY = 0;
    static final int SECONDARY = 1;
    static final int DANGER = 2;

    final ImageView icon;
    private final TextView label;

    ActionButton(Context c, int glyph, CharSequence text, int style) {
        super(c);
        setOrientation(HORIZONTAL);
        setGravity(Gravity.CENTER);
        setMinimumHeight(Ui.dp(c, 50));
        setPadding(Ui.dp(c, 18), Ui.dp(c, 10), Ui.dp(c, 20), Ui.dp(c, 10));
        setClickable(true);
        setFocusable(true);

        int fg;
        if (style == PRIMARY) {
            setBackground(Ui.interactive(c, Ui.ACCENT, Ui.ACCENT_PRESSED, Ui.ACCENT,
                    Ui.soft(Ui.ACCENT, 0.35f), 0x33FFFFFF, 14));
            fg = Ui.ON_ACCENT;
        } else if (style == DANGER) {
            setBackground(Ui.interactive(c, Ui.alpha(Ui.DANGER, 0x12), Ui.alpha(Ui.DANGER, 0x2A),
                    Ui.alpha(Ui.DANGER, 0x55), Ui.alpha(Ui.DANGER, 0xC0), Ui.alpha(Ui.DANGER, 0x30), 14));
            fg = Ui.soft(Ui.DANGER, 0.3f);
        } else {
            setBackground(Ui.interactive(c, Ui.RAISED, Ui.INSET, Ui.RAISED_STROKE, Ui.HOVER_STROKE,
                    Ui.ACCENT_TINT, 14));
            fg = Ui.TEXT_1;
        }

        icon = new ImageView(c);
        icon.setImageDrawable(new Glyph(glyph, Ui.dp(c, 18), fg,
                style == SECONDARY ? Ui.ACCENT : fg));
        addView(icon, new LayoutParams(Ui.dp(c, 18), Ui.dp(c, 18)));

        label = Ui.text(c, text, 15, fg, Ui.MEDIUM);
        label.setSingleLine(true);
        LayoutParams lp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        lp.leftMargin = Ui.dp(c, 9);
        addView(label, lp);
    }

    void setLabel(CharSequence text) {
        label.setText(text);
    }

    @Override
    public void setEnabled(boolean enabled) {
        super.setEnabled(enabled);
        setAlpha(enabled ? 1f : 0.45f);
    }
}
