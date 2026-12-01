package com.pico.handenhance;

import android.content.Context;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;

/** Lays children side by side when wide enough, stacks them otherwise. */
final class ResponsiveRow extends LinearLayout {

    private final int breakpointPx;
    private final int gapPx;
    private final float[] weights;

    ResponsiveRow(Context c, int breakpointDp, int gapDp, float... weights) {
        super(c);
        this.breakpointPx = Ui.dp(c, breakpointDp);
        this.gapPx = Ui.dp(c, gapDp);
        this.weights = weights;
        setBaselineAligned(false);
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        boolean wide = MeasureSpec.getSize(widthMeasureSpec) >= breakpointPx;
        int orientation = wide ? HORIZONTAL : VERTICAL;
        if (getOrientation() != orientation) {
            setOrientation(orientation);
        }
        int n = getChildCount();
        for (int i = 0; i < n; i++) {
            View child = getChildAt(i);
            LayoutParams lp = (LayoutParams) child.getLayoutParams();
            float w = i < weights.length ? weights[i] : 1f;
            lp.height = wide && w > 0 ? ViewGroup.LayoutParams.MATCH_PARENT : ViewGroup.LayoutParams.WRAP_CONTENT;
            if (wide) {
                lp.width = w > 0 ? 0 : ViewGroup.LayoutParams.WRAP_CONTENT;
                lp.weight = w;
                lp.leftMargin = i > 0 ? gapPx : 0;
                lp.topMargin = 0;
            } else {
                lp.width = ViewGroup.LayoutParams.MATCH_PARENT;
                lp.weight = 0;
                lp.leftMargin = 0;
                lp.topMargin = i > 0 ? gapPx : 0;
            }
        }
        super.onMeasure(widthMeasureSpec, heightMeasureSpec);
    }
}
