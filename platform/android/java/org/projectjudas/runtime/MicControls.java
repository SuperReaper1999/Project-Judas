package org.projectjudas.runtime;

import android.app.Activity;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;

/** Activity-owned controls stay above the game without taking window focus. */
final class MicControls {
    private final Activity owner;
    private LinearLayout bar;
    private Button allow, cancel;
    MicControls(Activity owner) { this.owner = owner; }

    void show(Runnable agree, Runnable decline) {
        bar = new LinearLayout(owner);
        bar.setBackgroundColor(0xff172238);
        allow = button("Use mic for 5s · level only, no audio saved", agree);
        cancel = button("Cancel", decline);
        owner.addContentView(bar, new FrameLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT,
            Gravity.CENTER_HORIZONTAL | Gravity.CENTER_VERTICAL));
    }

    private Button button(String label, Runnable action) {
        Button button = new Button(owner);
        button.setText(label);
        button.setFilterTouchesWhenObscured(true);
        button.setOnClickListener(v -> action.run());
        bar.addView(button, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT,
            bar.getChildCount() == 0 ? 2 : 1));
        return button;
    }

    void listening() {
        allow.setVisibility(View.GONE);
        cancel.setText("Mic active · Stop");
        ((FrameLayout.LayoutParams)bar.getLayoutParams()).gravity = Gravity.TOP;
        bar.requestLayout();
    }

    void hide() {
        if (bar != null && bar.getParent() instanceof ViewGroup)
            ((ViewGroup)bar.getParent()).removeView(bar);
    }
}
