package org.projectjudas.runtime;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.os.SystemClock;
import org.json.JSONArray;
import org.json.JSONException;

/** App-local only. No pending intents, scheduling, listeners or permission requests. */
final class JudasNotifications implements ReminderSession.Host {
    private static final String CHANNEL = "judas.game.reminders";
    private final Activity activity;
    private final JudasAccess access;
    private final ReminderSession session = new ReminderSession(this);
    private AlertDialog dialog;

    JudasNotifications(Activity owner, JudasAccess access) {
        this.activity = owner;
        this.access = access;
    }

    void pause() { session.pause(); }

    String call(String action, String payload) {
        try {
            if ("notificationShow".equals(action)) {
                if (payload.length() > 2500) return "invalid";
                JSONArray args = new JSONArray(payload);
                if (args.length() != 3 || !(args.get(0) instanceof Integer) ||
                        !(args.get(1) instanceof String) || !(args.get(2) instanceof String)) return "invalid";
                return session.call(action, args.getInt(0), args.getString(1), args.getString(2));
            }
            int id = "notificationCancel".equals(action) ? Integer.parseInt(payload) : 0;
            return session.call(action, id, null, null);
        } catch (JSONException | NumberFormatException badInput) {
            return "invalid";
        }
    }

    public boolean active() {
        return access.active() && !activity.isFinishing() && !activity.isDestroyed();
    }

    private NotificationManager manager() {
        NotificationManager service = activity.getSystemService(NotificationManager.class);
        if (service == null) throw new IllegalStateException("No notification service");
        return service;
    }

    public String permission() {
        String grant = access.notificationGrant();
        if (!"granted".equals(grant)) return grant;
        NotificationManager service = manager();
        if (!service.areNotificationsEnabled()) return "blocked";
        NotificationChannel channel = service.getNotificationChannel(CHANNEL);
        return channel != null && channel.getImportance() == NotificationManager.IMPORTANCE_NONE
            ? "blocked" : "granted";
    }

    public long elapsed() { return SystemClock.elapsedRealtime(); }

    private void answer(long ticket, boolean accepted) {
        synchronized (access) {
            if (!session.waiting(ticket)) return;
            dialog = null;
            session.answer(ticket, accepted);
        }
    }

    public void confirm(long ticket) {
        activity.runOnUiThread(() -> {
            synchronized (access) {
                if (!session.waiting(ticket)) return;
                if (!active()) {
                    answer(ticket, false);
                    return;
                }
                try {
                    dialog = new AlertDialog.Builder(activity)
                        .setTitle("Game reminders")
                        .setMessage("Allow this game to post local reminders while you play this session?")
                        .setPositiveButton("Allow", (d, which) -> answer(ticket, true))
                        .setNegativeButton(android.R.string.cancel, (d, which) -> answer(ticket, false))
                        .setOnCancelListener(d -> answer(ticket, false)).show();
                } catch (RuntimeException unavailable) {
                    answer(ticket, false);
                }
            }
        });
    }

    public void dismiss() {
        AlertDialog current = dialog;
        dialog = null;
        if (current != null) activity.runOnUiThread(current::dismiss);
    }

    public void submit(int id, String title, String body) {
        NotificationManager service = manager();
        service.createNotificationChannel(new NotificationChannel(
            CHANNEL, "Game reminders", NotificationManager.IMPORTANCE_LOW));
        Notification notification = new Notification.Builder(activity, CHANNEL)
            .setSmallIcon(android.R.drawable.ic_popup_reminder)
            .setContentTitle(title).setContentText(body)
            .setLocalOnly(true).setVisibility(Notification.VISIBILITY_SECRET)
            .setOnlyAlertOnce(true).setTimeoutAfter(600000).build();
        service.notify(CHANNEL, id, notification);
    }

    public void cancel(int id) { manager().cancel(CHANNEL, id); }
}
