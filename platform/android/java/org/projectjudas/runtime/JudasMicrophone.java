package org.projectjudas.runtime;

import android.Manifest.permission;
import android.app.Activity;
import android.content.pm.PackageManager;
import android.media.AudioFormat;
import android.media.AudioRecord;
import android.media.MediaRecorder;
import android.os.SystemClock;
import java.util.Arrays;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;

/** One foreground meter per Activity. No samples cross this boundary. */
final class JudasMicrophone {
    private static final int RATE = 16000, WINDOW = 320;
    private final Activity owner;
    private final short[] scratch = new short[WINDOW];
    private MicControls controls;
    private AudioRecord source;
    private ScheduledExecutorService timer;
    private long deadline;
    private int polls;
    private String state = "stopped";
    private double rms;

    JudasMicrophone(Activity activity) { owner = activity; }

    static double level(short[] pcm, int count) {
        long sum = 0;
        for (int i = 0; i < count; ++i) sum += (long)pcm[i] * pcm[i];
        return count == 0 ? 0 : Math.sqrt((double)sum / count) / 32768;
    }

    synchronized String result() {
        return "{\"state\":\"" + state + "\"" +
            ("ready".equals(state) ? ",\"rms\":" + rms : "") + "}";
    }

    synchronized String stop(String reason) {
        if (timer != null) timer.shutdownNow();
        timer = null;
        if (source != null) {
            try { source.stop(); } catch (RuntimeException ignored) {}
            try { source.release(); } catch (RuntimeException error) { reason = "error"; }
            source = null;
        }
        rms = 0;
        state = reason;
        MicControls prior = controls;
        controls = null;
        if (prior != null) owner.runOnUiThread(prior::hide);
        return result();
    }

    // Activity window state belongs to the UI thread. Pause and focus callbacks
    // synchronously retire this panel, including queued clicks and reads.
    private boolean eligible() {
        if (owner.isFinishing() || owner.isDestroyed() || !owner.hasWindowFocus()) {
            stop("inactive");
            return false;
        }
        return granted();
    }

    private boolean granted() {
        if (owner.checkSelfPermission(permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            stop("revoked");
            return false;
        }
        return true;
    }

    synchronized String offer() {
        if (controls != null) return result();
        state = "confirming";
        MicControls panel = new MicControls(owner);
        controls = panel;
        deadline = SystemClock.elapsedRealtime() + 15000;
        owner.runOnUiThread(() -> {
            synchronized (JudasMicrophone.this) {
                if (controls != panel) return;
                try {
                    if (!eligible()) return;
                    long remaining = deadline - SystemClock.elapsedRealtime();
                    if (remaining <= 0) { stop("expired"); return; }
                    timer = Executors.newSingleThreadScheduledExecutor();
                    timer.schedule(() -> expire(panel, true), remaining, TimeUnit.MILLISECONDS);
                    panel.show(() -> confirm(panel), () -> cancel(panel));
                } catch (RuntimeException error) { stop("unavailable"); }
            }
        });
        return result();
    }

    private synchronized void expire(MicControls panel, boolean promptOnly) {
        if (controls == panel && (!promptOnly || source == null)) stop("expired");
    }

    private synchronized void cancel(MicControls panel) {
        if (controls == panel) stop("stopped");
    }

    // Only the native consent button can reach this method.
    private synchronized void confirm(MicControls panel) {
        if (controls != panel || !"confirming".equals(state)) return;
        try {
            if (!eligible()) return;
            if (SystemClock.elapsedRealtime() >= deadline) { stop("expired"); return; }
            int bytes = AudioRecord.getMinBufferSize(RATE, AudioFormat.CHANNEL_IN_MONO,
                AudioFormat.ENCODING_PCM_16BIT);
            if (bytes <= 0 || bytes > 65536) { stop("unsupported"); return; }
            source = new AudioRecord(MediaRecorder.AudioSource.MIC, RATE, AudioFormat.CHANNEL_IN_MONO,
                AudioFormat.ENCODING_PCM_16BIT, Math.max(bytes, WINDOW * 4));
            if (source.getState() != AudioRecord.STATE_INITIALIZED) { stop("unavailable"); return; }
            panel.listening();
            deadline = SystemClock.elapsedRealtime() + 5000;
            polls = 0;
            state = "listening";
            source.startRecording();
            if (source.getRecordingState() != AudioRecord.RECORDSTATE_RECORDING) {
                stop("unavailable");
                return;
            }
            timer.scheduleWithFixedDelay(() -> tick(panel), 20, 20, TimeUnit.MILLISECONDS);
            timer.schedule(() -> expire(panel, false),
                Math.max(0, deadline - SystemClock.elapsedRealtime()), TimeUnit.MILLISECONDS);
        } catch (SecurityException error) { stop("denied"); }
        catch (RuntimeException error) { stop("unavailable"); }
    }

    private synchronized void tick(MicControls panel) {
        if (controls != panel) return;
        try {
            if (SystemClock.elapsedRealtime() >= deadline || polls++ >= 250) {
                stop("expired");
                return;
            }
            if (!granted()) return;
            int n = source.read(scratch, 0, WINDOW, AudioRecord.READ_NON_BLOCKING);
            if (n < 0) { stop("error"); return; }
            rms = level(scratch, n);
            state = n > 0 ? "ready" : "listening";
        } catch (SecurityException error) { stop("denied"); }
        catch (RuntimeException error) { stop("error"); }
        finally { Arrays.fill(scratch, (short)0); }
    }
}
