package com.pico.handenhance;

import android.content.Context;
import android.view.View;
import android.view.ViewGroup;

/** Wraps children onto multiple lines (used for status capsules). */
final class FlowLayout extends ViewGroup {

    private final int hGap;
    private final int vGap;

    FlowLayout(Context c, int hGapDp, int vGapDp) {
        super(c);
        hGap = Ui.dp(c, hGapDp);
        vGap = Ui.dp(c, vGapDp);
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        int maxW = MeasureSpec.getSize(widthMeasureSpec) - getPaddingLeft() - getPaddingRight();
        int x = 0;
        int y = 0;
        int lineH = 0;
        int usedW = 0;
        for (int i = 0; i < getChildCount(); i++) {
            View ch = getChildAt(i);
            if (ch.getVisibility() == GONE) {
                continue;
            }
            ch.measure(MeasureSpec.makeMeasureSpec(maxW, MeasureSpec.AT_MOST),
                    MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED));
            int w = ch.getMeasuredWidth();
            if (x > 0 && x + w > maxW) {
                y += lineH + vGap;
                x = 0;
                lineH = 0;
            }
            x += w + hGap;
            usedW = Math.max(usedW, x - hGap);
            lineH = Math.max(lineH, ch.getMeasuredHeight());
        }
        int h = y + lineH + getPaddingTop() + getPaddingBottom();
        setMeasuredDimension(resolveSize(usedW + getPaddingLeft() + getPaddingRight(), widthMeasureSpec),
                resolveSize(h, heightMeasureSpec));
    }

    @Override
    protected void onLayout(boolean changed, int l, int t, int r, int b) {
        int maxW = r - l - getPaddingLeft() - getPaddingRight();
        int x = 0;
        int y = 0;
        int lineH = 0;
        for (int i = 0; i < getChildCount(); i++) {
            View ch = getChildAt(i);
            if (ch.getVisibility() == GONE) {
                continue;
            }
            int w = ch.getMeasuredWidth();
            int h = ch.getMeasuredHeight();
            if (x > 0 && x + w > maxW) {
                y += lineH + vGap;
                x = 0;
                lineH = 0;
            }
            ch.layout(getPaddingLeft() + x, getPaddingTop() + y, getPaddingLeft() + x + w, getPaddingTop() + y + h);
            x += w + hGap;
            lineH = Math.max(lineH, h);
        }
    }
}
