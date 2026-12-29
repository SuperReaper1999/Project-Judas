package org.projectjudas.runtime;

import java.nio.charset.StandardCharsets;

/** One Activity's consent. JudasAccess serializes SDL calls and UI callbacks. */
final class ReminderSession {
    interface Host {
        boolean active();
        String permission();
        void confirm(long ticket);
        void dismiss();
        long elapsed();
        void submit(int id, String title, String body);
        void cancel(int id);
    }

    private final Host host;
    private long generation;
    private boolean pending;
    private boolean enabled;
    private long nextPost;
    private long nextPrompt;

    ReminderSession(Host host) { this.host = host; }

    boolean waiting(long ticket) { return pending && generation == ticket; }

    void answer(long ticket, boolean accepted) {
        if (!waiting(ticket)) return;
        pending = false;
        enabled = accepted && host.active();
    }

    void pause() {
        if (pending) {
            pending = false;
            host.dismiss();
        }
    }

    private static boolean valid(String text, int max) {
        if (text == null || text.length() > max || text.trim().isEmpty() ||
                text.getBytes(StandardCharsets.UTF_8).length > max) return false;
        for (int i = 0; i < text.length(); ++i) {
            char c = text.charAt(i);
            if (Character.isISOControl(c)) return false;
            if (Character.isSurrogate(c) && (!Character.isHighSurrogate(c) ||
                    ++i == text.length() || !Character.isLowSurrogate(text.charAt(i)))) return false;
        }
        return true;
    }

    String call(String action, int id, String title, String body) {
        try {
            if ("notificationDisable".equals(action)) {
                enabled = false;
                pause();
                boolean cleared = true;
                for (int slot = 1; slot <= 4; ++slot) {
                    try {
                        host.cancel(slot);
                    } catch (RuntimeException unavailable) {
                        cleared = false;
                    }
                }
                return cleared ? "disabled" : "unavailable";
            }
            boolean show = "notificationShow".equals(action);
            if (show || "notificationCancel".equals(action)) {
                if (id < 1 || id > 4) return "invalid";
                if (!show) {
                    host.cancel(id);
                    return "cancelled";
                }
                if (!valid(title, 80) || !valid(body, 320)) return "invalid";
            }
            if (!host.active()) return "inactive";
            String access = host.permission();
            if (!"granted".equals(access)) {
                enabled = false;
                pause();
                return access;
            }
            if (pending) return "pending";
            if ("notificationEnable".equals(action) && !enabled) {
                long now = host.elapsed();
                if (now < nextPrompt) return "throttled";
                nextPrompt = now + 30000;
                pending = true;
                host.confirm(++generation);
                return "pending";
            }
            if (!enabled) return "disabled";
            if (!show) return "enabled";
            long now = host.elapsed();
            if (now < nextPost) return "throttled";
            nextPost = now + 5000;
            host.submit(id, title, body);
            return "submitted";
        } catch (RuntimeException unavailable) {
            pending = false;
            enabled = false;
            return "unavailable";
        }
    }
}
