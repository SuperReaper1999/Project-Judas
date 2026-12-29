package org.projectjudas.runtime;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/** No Android SDK, dialogs, network or OS notification delivery. */
public final class ReminderSessionTest implements ReminderSession.Host {
    private boolean active;
    private String grant = "granted";
    private long now, ticket;
    private int prompts, dismissed, posts, lastId;
    private boolean reject;
    private final List<Integer> cancelled = new ArrayList<>();
    private final ReminderSession session = new ReminderSession(this);

    public boolean active() { return active; }
    public String permission() { return grant; }
    public long elapsed() { return now; }
    public void confirm(long token) { prompts++; ticket = token; }
    public void dismiss() { dismissed++; }
    public void cancel(int id) {
        cancelled.add(id);
        if (reject && id == 2) throw new SecurityException();
    }
    public void submit(int id, String title, String body) {
        if (reject) throw new SecurityException();
        lastId = id;
        posts++;
    }

    private static void expect(Object wanted, Object actual) {
        if (!wanted.equals(actual)) throw new AssertionError("expected " + wanted + ", got " + actual);
    }
    private String op(String action) {
        return session.call("notification" + action, 2, "Game", "Checkpoint saved");
    }
    private String show(int id, String title, String body) {
        return session.call("notificationShow", id, title, body);
    }
    private void run() {
        expect("inactive", op("Enable"));
        active = true;
        for (String state : new String[]{"undeclared", "notRequested", "pending", "denied",
                                        "revoked", "blocked", "unavailable"}) {
            grant = state;
            expect(state, op("Enable"));
            expect(state, op("Show"));
        }
        expect(0, prompts);
        grant = "granted";
        expect("disabled", op("Show"));
        expect("pending", op("Enable"));
        expect("pending", op("Enable"));
        expect("pending", op("Show"));
        expect(1, prompts);
        long stale = ticket;
        active = false;
        session.pause();
        expect(1, dismissed);
        active = true;
        expect("throttled", op("Enable"));
        now += 30000;
        expect("pending", op("Enable"));
        session.answer(stale, true);
        expect("pending", op("Status"));
        session.answer(ticket, false);
        expect("disabled", op("Status"));
        now += 30000;
        expect("pending", op("Enable"));
        session.answer(ticket, true);
        expect("enabled", op("Status"));
        for (int id : new int[]{-1, 0, 5, Integer.MAX_VALUE}) {
            expect("invalid", show(id, "A", "B"));
            expect("invalid", session.call("notificationCancel", id, null, null));
        }
        for (String text : new String[]{null, "", "   ", "a\0b", "\n", "\ud800", "\udc00"}) {
            expect("invalid", show(1, text, "B"));
            expect("invalid", show(1, "A", text));
        }
        String title = String.join("", java.util.Collections.nCopies(20, "🌟"));
        String body = title + title + title + title;
        expect("invalid", show(1, title + "a", body));
        expect("invalid", show(1, title, body + "a"));
        expect(0, posts);
        expect("submitted", show(4, title, body));
        expect(4, lastId);
        expect("throttled", op("Show"));
        expect(1, posts);
        active = false;
        session.pause();
        now += 5000;
        expect("inactive", op("Show"));
        active = true;
        expect("submitted", op("Show"));
        expect(2, lastId);
        grant = "revoked";
        expect("revoked", op("Show"));
        active = false;
        expect("cancelled", op("Cancel"));
        expect("cancelled", op("Cancel"));
        expect(Arrays.asList(2, 2), cancelled);
        active = true;
        grant = "granted";
        expect("disabled", op("Show"));
        now += 30000;
        expect("pending", op("Enable"));
        expect("disabled", op("Disable"));
        session.answer(ticket, true);
        expect("disabled", op("Status"));
        expect(Arrays.asList(2, 2, 1, 2, 3, 4), cancelled);
        now += 30000;
        expect("pending", op("Enable"));
        session.answer(ticket, true);
        reject = true;
        expect("unavailable", op("Show"));
        expect("disabled", op("Status"));
        expect(2, posts);
        cancelled.clear();
        expect("unavailable", op("Disable"));
        expect(Arrays.asList(1, 2, 3, 4), cancelled);
        expect("disabled", new ReminderSession(this).call("notificationShow", 1, "A", "B"));
        System.out.println("PASS consent, lifecycle, grants, UTF-8 bounds, throttle, cancellation and errors");
    }

    public static void main(String[] args) { new ReminderSessionTest().run(); }
}
