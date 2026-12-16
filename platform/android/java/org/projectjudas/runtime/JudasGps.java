package org.projectjudas.runtime;

import android.app.Activity;
import android.location.Location;
import android.location.LocationListener;
import android.location.LocationManager;
import android.os.Bundle;
import android.os.Looper;
import android.os.SystemClock;
import org.json.JSONException;
import org.json.JSONObject;

/** Foreground GPS only. No last-known fix, background service or persisted position. */
final class JudasGps {
    private final Activity activity;
    private LocationManager manager;
    private LocationListener listener;
    private Location latest;
    private long started;
    private long lastSample;
    private String state = "inactive";

    JudasGps(Activity owner) { activity = owner; }

    synchronized String start() throws JSONException {
        if (listener != null) return read();
        manager = activity.getSystemService(LocationManager.class);
        if (manager == null) return status("unavailable");
        try {
            if (!manager.isProviderEnabled(LocationManager.GPS_PROVIDER)) return status("disabled");
            started = SystemClock.elapsedRealtimeNanos();
            lastSample = 0;
            state = "listening";
            listener = new LocationListener() {
                public void onLocationChanged(Location fix) { accept(this, fix); }
                public void onProviderDisabled(String provider) { reset(this, "disabled"); }
                public void onProviderEnabled(String provider) { reset(this, "listening"); }
                public void onStatusChanged(String provider, int status, Bundle extras) {}
            };
            manager.requestLocationUpdates(LocationManager.GPS_PROVIDER, 500L, 0f, listener, Looper.getMainLooper());
            return read();
        } catch (IllegalArgumentException | SecurityException unavailable) {
            stop();
            return status("unavailable");
        }
    }

    private synchronized void reset(LocationListener source, String value) {
        if (listener != source) return;
        latest = null;
        started = SystemClock.elapsedRealtimeNanos();
        state = value;
    }

    private synchronized void accept(LocationListener source, Location fix) {
        if (listener != source || state.equals("disabled")) return;
        latest = null;
        state = "invalid";
        if (fix == null || !LocationManager.GPS_PROVIDER.equals(fix.getProvider())) return;
        long sample = fix.getElapsedRealtimeNanos();
        if (sample < started || sample <= lastSample || sample > SystemClock.elapsedRealtimeNanos()) return;
        lastSample = sample;
        if (!fix.hasAccuracy() || !Float.isFinite(fix.getAccuracy()) || fix.getAccuracy() <= 0 ||
            !Double.isFinite(fix.getLatitude()) || Math.abs(fix.getLatitude()) > 90 ||
            !Double.isFinite(fix.getLongitude()) || Math.abs(fix.getLongitude()) > 180) return;
        latest = new Location(fix);
    }

    synchronized String stop() {
        LocationListener retired = listener;
        listener = null;
        latest = null;
        if (retired != null) {
            try { manager.removeUpdates(retired); }
            catch (SecurityException revoked) { /* detached callbacks cannot re-install a fix */ }
        }
        return status("inactive");
    }

    private String status(String value) {
        state = value;
        return "{\"state\":\"" + state + "\"}";
    }

    synchronized String read() throws JSONException {
        if (latest == null) return status(state);
        long age = SystemClock.elapsedRealtimeNanos() - lastSample;
        if (age < 0 || age > 10000000000L) {
            latest = null;
            return status("stale");
        }
        return new JSONObject().put("state", "ready").put("sampleMs", lastSample / 1000000L)
            .put("ageMs", age / 1000000L).put("accuracy", latest.getAccuracy())
            .put("latitude", latest.getLatitude()).put("longitude", latest.getLongitude()).toString();
    }
}
