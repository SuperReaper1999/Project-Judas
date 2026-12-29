package org.projectjudas.runtime;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.provider.MediaStore;

/** Activity-scoped one-shot. SDL polls, Android delivers before onResume.
 * No output URI, file, metadata or encoded image crosses this boundary. */
final class JudasPhoto {
    private static final int REQUEST = 0x4a54;
    private static final int SIDE = 16;
    private final Activity activity;
    private boolean foreground;
    private AlertDialog dialog;
    private boolean launched;
    private String state = "idle";
    private String image;
    private int generation;

    JudasPhoto(Activity activity) {
        this.activity = activity;
    }

    synchronized boolean pending() {
        return state.equals("pending");
    }

    synchronized void foreground(boolean active) {
        foreground = active;
        // The external camera normally pauses us. Preserve its outstanding request
        // but retire unconfirmed prompts and unread pixels on losing foreground.
        if (!active && !launched && (pending() || image != null)) {
            reset("cancelled");
            if (dialog != null) {
                dialog.dismiss();
                dialog = null;
            }
        }
    }

    synchronized void destroy() {
        launched = false;
        foreground(false);
    }

    private boolean allowed() {
        return !activity.isFinishing() && !activity.isDestroyed() &&
            activity.checkSelfPermission(Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED;
    }

    private void reset(String outcome) {
        state = outcome;
        image = null;
        launched = false;
        ++generation;
    }

    private static String status(String value) {
        return "{\"state\":\"" + value + "\"}";
    }

    synchronized String capture(String grant, boolean requestingPermission) {
        if (!foreground) return status("inactive");
        if (pending() || requestingPermission || image != null) return status("busy");
        if (!grant.equals("granted")) return status(grant);
        reset("pending");
        int ticket = generation;
        try {
            activity.runOnUiThread(() -> confirm(ticket));
        } catch (RuntimeException failure) {
            reset("unavailable");
        }
        return status(state);
    }

    private synchronized void confirm(int ticket) {
        if (ticket != generation) return;
        try {
            if (!foreground || !activity.hasWindowFocus()) {
                reset("cancelled");
                return;
            }
            if (!allowed()) {
                reset("revoked");
                return;
            }
            dialog = new AlertDialog.Builder(activity)
                .setTitle("Take a photo?")
                .setMessage("Open the camera and share a 16 × 16 pixel image with this game?")
                .setPositiveButton("Open camera", (d, which) -> choose(ticket, true))
                .setNegativeButton("Cancel", (d, which) -> choose(ticket, false))
                .setOnCancelListener(d -> choose(ticket, false))
                .show();
        } catch (RuntimeException failure) {
            dialog = null;
            reset("unavailable");
        }
    }

    private synchronized void choose(int ticket, boolean accept) {
        if (ticket != generation || launched) return;
        dialog = null;
        if (!accept || !foreground) {
            reset("cancelled");
            return;
        }
        try {
            if (!allowed()) {
                reset("revoked");
                return;
            }
            launched = true;
            activity.startActivityForResult(new Intent(MediaStore.ACTION_IMAGE_CAPTURE), REQUEST);
        } catch (RuntimeException failure) {
            reset("unavailable");
        }
    }

    synchronized boolean result(int code, int result, Intent data) {
        if (code != REQUEST) return false;
        if (!launched) return true;
        reset(result == Activity.RESULT_CANCELED ? "cancelled" : "invalid");
        if (result != Activity.RESULT_OK || data == null) return true;
        try {
            if (!allowed()) {
                reset("revoked");
                return true;
            }
            // ACTION_IMAGE_CAPTURE without EXTRA_OUTPUT returns a decoded Bitmap.
            // No MIME is normal. Never open a URI or decode supplied bytes.
            String mime = data.getType();
            if (mime != null && !"image/jpeg".equals(mime) && !"image/png".equals(mime)) return true;
            Object raw = data.getParcelableExtra("data");
            if (!(raw instanceof Bitmap)) return true;
            Bitmap bitmap = (Bitmap)raw;
            if (bitmap.isRecycled() || bitmap.getConfig() == Bitmap.Config.HARDWARE ||
                bitmap.getAllocationByteCount() <= 0 || bitmap.getAllocationByteCount() > 1024 * 1024)
                return true;
            int width = bitmap.getWidth(), height = bitmap.getHeight();
            if (width < 1 || height < 1 || width > 512 || height > 512) return true;
            int size = Math.min(width, height);
            StringBuilder out = new StringBuilder(2400);
            out.append("{\"state\":\"ready\",\"width\":").append(SIDE)
                .append(",\"height\":").append(SIDE).append(",\"rgb\":[");
            for (int y = 0; y < SIDE; ++y) {
                for (int x = 0; x < SIDE; ++x) {
                    int px = (width - size) / 2 + (2 * x + 1) * size / (2 * SIDE);
                    int py = (height - size) / 2 + (2 * y + 1) * size / (2 * SIDE);
                    if (x != 0 || y != 0) out.append(',');
                    out.append(bitmap.getPixel(px, py) & 0xffffff);
                }
            }
            image = out.append("]}").toString();
            state = "ready";
        } catch (RuntimeException malformed) {
            reset("invalid");
        }
        return true;
    }

    synchronized String read() {
        if (!foreground) return status("inactive");
        if (pending()) return status("pending");
        String value = image == null ? status(state) : status("revoked");
        try {
            if (image != null && allowed()) value = image;
            return value;
        } finally {
            reset("idle");
        }
    }
}
