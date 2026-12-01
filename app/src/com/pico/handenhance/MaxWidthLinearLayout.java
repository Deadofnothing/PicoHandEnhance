package com.pico.handenhance;

import android.content.Context;
import android.widget.LinearLayout;

/** Vertical container whose width is capped so wide panels don't stretch the UI. */
final class MaxWidthLinearLayout extends LinearLayout {

    private final int maxWidthPx;

    MaxWidthLinearLayout(Context c, int maxWidthDp) {
        super(c);
        maxWidthPx = Ui.dp(c, maxWidthDp);
        setOrientation(VERTICAL);
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        int size = MeasureSpec.getSize(widthMeasureSpec);
        if (size > maxWidthPx) {
            widthMeasureSpec = MeasureSpec.makeMeasureSpec(maxWidthPx, MeasureSpec.EXACTLY);
        }
        super.onMeasure(widthMeasureSpec, heightMeasureSpec);
    }
}
