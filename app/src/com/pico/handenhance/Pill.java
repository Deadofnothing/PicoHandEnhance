package com.pico.handenhance;

import android.content.Context;
import android.view.Gravity;
import android.widget.LinearLayout;
import android.widget.TextView;

/** Capsule with a tone dot. Quiet pills keep a neutral surface and only tint the dot. */
final class Pill extends LinearLayout {

    private final StatusDot dot;
    private final TextView label;
    private final boolean quiet;

    Pill(Context c, boolean mono, boolean quiet) {
        super(c);
        this.quiet = quiet;
        setOrientation(HORIZONTAL);
        setGravity(Gravity.CENTER_VERTICAL);
        setMinimumHeight(Ui.dp(c, 32));
        setPadding(Ui.dp(c, 9), Ui.dp(c, 5), Ui.dp(c, 13), Ui.dp(c, 5));
        dot = new StatusDot(c, 14);
        addView(dot);
        label = Ui.text(c, "", 13, Ui.TEXT_2, mono ? Ui.MONO : Ui.MEDIUM);
        label.setSingleLine(true);
        LayoutParams lp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        lp.leftMargin = Ui.dp(c, 5);
        addView(label, lp);
        set("", Ui.NEUTRAL, false);
    }

    void set(CharSequence text, int color, boolean pulsing) {
        label.setText(text);
        boolean neutral = quiet || color == Ui.NEUTRAL;
        label.setTextColor(neutral ? Ui.TEXT_2 : Ui.soft(color, 0.35f));
        dot.setState(color, pulsing, false);
        setBackground(Ui.rounded(neutral ? Ui.INSET : Ui.alpha(color, 0x14),
                neutral ? Ui.INSET_STROKE : Ui.alpha(color, 0x3A),
                Ui.dpf(getContext(), 16), Math.max(1, Ui.dp(getContext(), 1))));
    }
}
