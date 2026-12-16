package org.projectjudas.runtime;

import android.app.Activity;
import android.location.GnssStatus;
import android.location.Location;
import android.location.LocationListener;
import android.location.LocationManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import org.json.JSONException;
import org.json.JSONObject;

/** A foreground session. Only the dedicated GNSS feed can produce state "ready". */
final class JudasGps {
    private static final long MS = 1000000L;
    private final Activity activity;
    private LocationManager manager;
    private Feed gps, fused, network;
    private GnssStatus.Callback sky;
    private long started, skyAt;
    private int seen, used;
    private boolean estimates;

    JudasGps(Activity owner) { activity = owner; }

    /** A separate listener per source and session prevents an old callback
     * from restoring a discarded position, including after pause/resume. */
    private final class Feed implements LocationListener {
        final String provider;
        boolean subscribed;
        long since = started, lastSample;
        Location latest;
        String state = "listening";

        Feed(String name) { provider = name; }

        public void onLocationChanged(Location fix) {
            synchronized (JudasGps.this) {
                if (!subscribed || state.equals("disabled")) return;
                latest = null;
                state = "invalid";
                if (fix == null || (this == gps && !provider.equals(fix.getProvider()))) return;
                long sample = fix.getElapsedRealtimeNanos();
                if (sample < since || sample <= lastSample || sample > SystemClock.elapsedRealtimeNanos()) return;
                lastSample = sample;
                if (!fix.hasAccuracy() || !Float.isFinite(fix.getAccuracy()) || fix.getAccuracy() <= 0 ||
                    !Double.isFinite(fix.getLatitude()) || Math.abs(fix.getLatitude()) > 90 ||
                    !Double.isFinite(fix.getLongitude()) || Math.abs(fix.getLongitude()) > 180) return;
                latest = new Location(fix);
                state = "ready";
            }
        }

        private void reset(String value) {
            synchronized (JudasGps.this) {
                if (!subscribed) return;
                latest = null;
                since = SystemClock.elapsedRealtimeNanos();
                state = value;
            }
        }

        public void onProviderDisabled(String name) { reset("disabled"); }
        public void onProviderEnabled(String name) { reset("listening"); }
        public void onStatusChanged(String name, int status, Bundle extras) {}

        void close() {
            subscribed = false;
            latest = null;
            try { manager.removeUpdates(this); }
            catch (SecurityException revoked) { /* retired callbacks are inert */ }
        }

        boolean current(long now) {
            if (latest == null) return false;
            if (now >= lastSample && now - lastSample <= 10000 * MS) return true;
            latest = null;
            state = "stale";
            return false;
        }

        void write(JSONObject out, long now) throws JSONException {
            out.put("sampleMs", lastSample / MS).put("ageMs", (now - lastSample) / MS)
               .put("accuracy", latest.getAccuracy()).put("latitude", latest.getLatitude())
               .put("longitude", latest.getLongitude());
        }
    }

    private Feed listen(String name) {
        Feed feed = new Feed(name);
        try {
            manager.requestLocationUpdates(name, 500L, 0f, feed, Looper.getMainLooper());
            feed.subscribed = true;
            return feed;
        } catch (IllegalArgumentException | SecurityException | UnsupportedOperationException unavailable) {
            return null;
        }
    }

    private void monitorSky() {
        GnssStatus.Callback callback = new GnssStatus.Callback() {
            @Override public void onSatelliteStatusChanged(GnssStatus status) {
                synchronized (JudasGps.this) {
                    if (sky != this) return;
                    skyAt = SystemClock.elapsedRealtimeNanos();
                    seen = status.getSatelliteCount();
                    used = 0;
                    for (int i = 0; i < seen; ++i) if (status.usedInFix(i)) ++used;
                }
            }
        };
        try {
            if (manager.registerGnssStatusCallback(callback, new Handler(Looper.getMainLooper()))) sky = callback;
        } catch (SecurityException | UnsupportedOperationException unavailable) {
            // Satellite telemetry is optional, even on devices with working GPS.
        }
    }

    synchronized String start(boolean withEstimates) throws JSONException {
        if (gps != null && withEstimates == estimates) return read();
        stop();
        manager = activity.getSystemService(LocationManager.class);
        if (manager == null) return status("unavailable");
        try {
            if (!manager.isProviderEnabled(LocationManager.GPS_PROVIDER)) return status("disabled");
        } catch (IllegalArgumentException | SecurityException unavailable) {
            return status("unavailable");
        }
        started = SystemClock.elapsedRealtimeNanos();
        gps = listen(LocationManager.GPS_PROVIDER);
        if (gps == null) return status("unavailable");
        monitorSky();
        estimates = withEstimates;
        if (estimates) {
            if (Build.VERSION.SDK_INT >= 31) fused = listen(LocationManager.FUSED_PROVIDER);
            network = listen(LocationManager.NETWORK_PROVIDER);
        }
        return read();
    }

    synchronized String stop() {
        if (gps != null) gps.close();
        if (fused != null) fused.close();
        if (network != null) network.close();
        gps = fused = network = null;
        if (sky != null) {
            try { manager.unregisterGnssStatusCallback(sky); }
            catch (SecurityException revoked) { /* retired callbacks are inert */ }
            sky = null;
        }
        skyAt = 0;
        return status("inactive");
    }

    private static String status(String value) {
        return "{\"state\":\"" + value + "\"}";
    }

    synchronized String read() throws JSONException {
        if (gps == null) return status("inactive");
        if (gps.state.equals("disabled")) {
            stop();
            return status("disabled");
        }
        long now = SystemClock.elapsedRealtimeNanos();
        JSONObject out = new JSONObject().put("sessionMs", (now - started) / MS);
        if (skyAt != 0 && now - skyAt <= 5000 * MS)
            out.put("satellitesSeen", seen).put("satellitesUsed", used);
        if (gps.current(now)) gps.write(out, now);
        out.put("state", gps.state);
        // Label by the subscription even if a fused provider forwards a
        // Location whose upstream provider was "gps". Never promote it.
        Feed best = fused != null && fused.current(now) ? fused : null;
        if (network != null && network.current(now) && (best == null || network.lastSample > best.lastSample))
            best = network;
        if (best != null) {
            JSONObject estimate = new JSONObject().put("provider", best.provider);
            best.write(estimate, now);
            out.put("estimate", estimate);
        }
        return out.toString();
    }
}
