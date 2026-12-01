package com.pico.handenhance;

import android.app.Dialog;
import android.content.Context;
import android.graphics.drawable.ColorDrawable;
import android.view.Gravity;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

/** Calm warm-stone confirmation dialog for the low-frequency service restart. */
final class ConfirmDialog extends Dialog {

    ConfirmDialog(Context c, String title, CharSequence message, String confirmText, Runnable onConfirm) {
        super(c);
        requestWindowFeature(Window.FEATURE_NO_TITLE);

        LinearLayout box = new LinearLayout(c);
        box.setOrientation(LinearLayout.VERTICAL);
        int pad = Ui.dp(c, 28);
        box.setPadding(pad, Ui.dp(c, 26), pad, Ui.dp(c, 24));
        box.setBackground(Ui.rounded(Ui.SURFACE, Ui.SURFACE_STROKE, Ui.dpf(c, 20), Math.max(1, Ui.dp(c, 1))));

        FrameLayout iconTile = new FrameLayout(c);
        iconTile.setBackground(Ui.tile(c, Ui.DANGER, 12));
        ImageView iv = new ImageView(c);
        iv.setImageDrawable(new Glyph(Glyph.POWER, Ui.dp(c, 22), Ui.soft(Ui.DANGER, 0.25f)));
        iconTile.addView(iv, new FrameLayout.LayoutParams(Ui.dp(c, 22), Ui.dp(c, 22), Gravity.CENTER));
        box.addView(iconTile, new LinearLayout.LayoutParams(Ui.dp(c, 44), Ui.dp(c, 44)));

        TextView tvTitle = Ui.text(c, title, 22, Ui.TEXT_1, Ui.SERIF);
        LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(-2, -2);
        tlp.topMargin = Ui.dp(c, 18);
        box.addView(tvTitle, tlp);

        TextView tvMsg = Ui.text(c, message, 15, Ui.TEXT_2, Ui.REGULAR);
        tvMsg.setLineSpacing(Ui.dpf(c, 4), 1f);
        LinearLayout.LayoutParams mlp = new LinearLayout.LayoutParams(-1, -2);
        mlp.topMargin = Ui.dp(c, 10);
        box.addView(tvMsg, mlp);

        LinearLayout row = new LinearLayout(c);
        row.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams rlp = new LinearLayout.LayoutParams(-1, -2);
        rlp.topMargin = Ui.dp(c, 26);
        box.addView(row, rlp);

        ActionButton cancel = new ActionButton(c, Glyph.REFRESH, c.getString(R.string.btn_cancel), ActionButton.SECONDARY);
        cancel.icon.setVisibility(View.GONE);
        cancel.setOnClickListener(v -> dismiss());
        row.addView(cancel, new LinearLayout.LayoutParams(0, -2, 1f));

        ActionButton confirm = new ActionButton(c, Glyph.POWER, confirmText, ActionButton.PRIMARY);
        confirm.setOnClickListener(v -> {
            dismiss();
            onConfirm.run();
        });
        LinearLayout.LayoutParams clp = new LinearLayout.LayoutParams(0, -2, 1f);
        clp.leftMargin = Ui.dp(c, 12);
        row.addView(confirm, clp);

        setContentView(box);
        Window w = getWindow();
        if (w != null) {
            w.setBackgroundDrawable(new ColorDrawable(0x00000000));
            w.setLayout(Math.min(Ui.dp(c, 480), c.getResources().getDisplayMetrics().widthPixels - Ui.dp(c, 32)),
                    WindowManager.LayoutParams.WRAP_CONTENT);
            w.addFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
            w.setDimAmount(0.55f);
        }
        cancel.requestFocus();
    }
}
