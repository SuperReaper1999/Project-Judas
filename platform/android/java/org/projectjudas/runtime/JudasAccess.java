package org.projectjudas.runtime;

import android.Manifest.permission;
import android.app.Activity;
import android.app.NotificationManager;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.os.Build;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashSet;
import java.util.Set;
import org.json.JSONException;
import org.json.JSONObject;

/** One permission dialog at a time. The SDL thread polls and the UI thread
 * delivers answers. Only Android grants access. History labels a lost grant
 * across process death, and never stores a location or a permission token. */
final class JudasAccess {
    private static final int REQUEST = 0x4a53;
    private final Activity activity;
    private final JudasGps gps;
    private final JudasNotifications notifications;
    final JudasPhoto photo;
    private final JudasMicrophone mic;
    private Set<String> declared;
    private SharedPreferences history;
    private String pending;
    private boolean foreground;

    JudasAccess(Activity owner) {
        activity = owner;
        gps = new JudasGps(owner);
        notifications = new JudasNotifications(owner, this);
        photo = new JudasPhoto(owner);
        mic = new JudasMicrophone(owner);
    }

    synchronized void foreground(boolean active) {
        foreground = active;
        photo.foreground(active);
        if (!active) {
            notifications.pause();
            mic.stop("inactive");
            gps.stop();
        }
    }

    boolean active() { return foreground; }
    String notificationGrant() {
        String grant = state("notifications");
        // Before API 33 only Settings can unblock notifications.
        return preNotificationDialog("notifications") && grant.equals("notRequested")
            ? "blocked" : grant;
    }

    synchronized void lostFocus() {
        mic.stop("inactive");
    }

    private void initialize() throws PackageManager.NameNotFoundException {
        if (declared != null) return;
        String[] names = activity.getPackageManager().getPackageInfo(
            activity.getPackageName(), PackageManager.GET_PERMISSIONS).requestedPermissions;
        history = activity.getSharedPreferences("judas-access", Activity.MODE_PRIVATE);
        declared = names == null ? Collections.emptySet() : new HashSet<>(Arrays.asList(names));
    }

    private static String permissionFor(String name) {
        switch (name) {
            case "location": return permission.ACCESS_COARSE_LOCATION;
            case "camera": return permission.CAMERA;
            case "microphone": return permission.RECORD_AUDIO;
            case "notifications": return permission.POST_NOTIFICATIONS;
            case "internet": return permission.INTERNET;
            case "vibrate": return permission.VIBRATE;
            default: throw new IllegalArgumentException("Unknown Judas permission");
        }
    }

    private boolean allowed(String key) {
        return declared.contains(key) &&
            activity.checkSelfPermission(key) == PackageManager.PERMISSION_GRANTED;
    }

    private boolean preNotificationDialog(String name) {
        return "notifications".equals(name) && Build.VERSION.SDK_INT < 33;
    }

    private String state(String name) {
        String key = permissionFor(name);
        if (!declared.contains(key)) return "undeclared";
        if (name.equals(pending)) return "pending";
        boolean granted = preNotificationDialog(name)
            ? activity.getSystemService(NotificationManager.class).areNotificationsEnabled()
            : allowed(key);
        String prior = history.getString(name, "notRequested");
        String now = granted ? "granted" : prior.equals("granted") ? "revoked" : prior;
        if (!prior.equals(now)) history.edit().putString(name, now).apply();
        return now;
    }

    private void ask(String name) {
        pending = name;
        activity.runOnUiThread(() -> {
            synchronized (JudasAccess.this) {
                if (!name.equals(pending)) return;
                if (!foreground || activity.isFinishing() || activity.isDestroyed()) {
                    pending = null;
                    return;
                }
                String[] keys = "location".equals(name) && declared.contains(permission.ACCESS_FINE_LOCATION)
                    ? new String[]{permission.ACCESS_COARSE_LOCATION, permission.ACCESS_FINE_LOCATION}
                    : new String[]{permissionFor(name)};
                try {
                    activity.requestPermissions(keys, REQUEST);
                } catch (IllegalStateException | SecurityException exception) {
                    pending = null;
                    history.edit().putString(name, "denied").apply();
                }
            }
        });
    }

    synchronized boolean onResult(int code) {
        if (code != REQUEST) return false;
        if (pending != null) {
            String name = pending;
            pending = null;
            history.edit().putString(name, allowed(permissionFor(name)) ? "granted" : "denied").apply();
        }
        return true;
    }

    synchronized String call(String action, String name) {
        try {
            if (action.equals("micStop")) return mic.stop("stopped");
            if (action.equals("notificationCancel") || action.equals("notificationDisable"))
                return new JSONObject().put("state", notifications.call(action, name)).toString();
            initialize();
            if (action.startsWith("notification"))
                return new JSONObject().put("state", notifications.call(action, name)).toString();
            if (action.equals("photoRead")) return photo.read();
            if (action.equals("photoCapture")) return photo.capture(state("camera"), pending != null);
            if (action.equals("micOffer") || action.equals("micRead")) {
                if (!foreground) return mic.stop("inactive");
                String grant = state("microphone");
                if (!grant.equals("granted")) {
                    mic.stop("inactive");
                    return "{\"state\":\"" + grant + "\"}";
                }
                return action.equals("micOffer") ? mic.offer() : mic.result();
            }
            if (action.startsWith("gps")) {
                if (action.equals("gpsStop")) return gps.stop();
                String grant = state("location");
                if (!foreground || !grant.equals("granted") || !allowed(permission.ACCESS_FINE_LOCATION)) {
                    gps.stop();
                    return new JSONObject().put("state", !foreground ? "inactive" :
                        grant.equals("granted") ? "approximate" : grant).toString();
                }
                return action.equals("gpsStart") ? gps.start("estimates".equals(name)) : gps.read();
            }
            String status = state(name);
            if (action.equals("permissionRequest") && foreground && pending == null && !photo.pending() &&
                    !name.equals("internet") && !name.equals("vibrate") && !preNotificationDialog(name) &&
                    (status.equals("notRequested") || status.equals("denied") || status.equals("revoked"))) {
                ask(name);
                status = state(name);
            }
            String precision = "none";
            if (name.equals("location") && status.equals("granted"))
                precision = allowed(permission.ACCESS_FINE_LOCATION) ? "precise" : "approximate";
            return new JSONObject().put("state", status).put("precision", precision).toString();
        } catch (PackageManager.NameNotFoundException | JSONException | SecurityException error) {
            if (action.startsWith("mic")) return mic.stop("unavailable");
            gps.stop();
            return "{\"state\":\"unavailable\",\"precision\":\"none\"}";
        }
    }
}
