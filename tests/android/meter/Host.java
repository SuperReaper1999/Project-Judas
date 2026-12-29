package org.projectjudas.runtime;

import android.app.Activity;
import android.media.AudioRecord;
import android.os.SystemClock;

public final class Host {
    private static final Activity host = new Activity();
    private static final JudasAccess access = new JudasAccess(host);
    private static String mic(String action) { return access.call("mic" + action, ""); }
    private static void expect(String action, String state) {
        String actual = mic(action);
        assert actual.equals("{\"state\":\"" + state + "\"}") : actual;
    }
    private static void await(String state) throws Exception {
        for (int i = 0; i < 1400; i++) {
            if (mic("Read").contains("\"" + state + "\"")) return;
            Thread.sleep(5);
        }
        throw new AssertionError(mic("Read"));
    }
    // Do not poll the bridge here. A poll could itself notice a lost grant.
    private static void awaitRelease(int expected) throws Exception {
        for (int i = 0; i < 400 && AudioRecord.releases < expected; ++i) Thread.sleep(5);
        assert AudioRecord.releases == expected;
    }
    private static void start() {
        expect("Offer", "confirming");
        MicControls.confirm.run();
    }
    public static void main(String[] args) throws Exception {
        short[] extremes = {Short.MIN_VALUE, Short.MAX_VALUE, 0};
        assert JudasMicrophone.level(extremes, 0) == 0;
        assert JudasMicrophone.level(new short[320], 320) == 0;
        assert JudasMicrophone.level(extremes, 1) == 1;
        assert JudasMicrophone.level(extremes, 2) > .9999;
        assert JudasMicrophone.level(new short[]{16384,-16384,32767}, 2) == .5;
        short[] loud = new short[320];
        java.util.Arrays.fill(loud, Short.MIN_VALUE);
        assert JudasMicrophone.level(loud, 320) == 1;
        System.out.println("PASS PCM silence, full scale, signed extremes, partial window, accumulator");

        Activity missing = new Activity();
        missing.pm.requestedPermissions = null;
        JudasAccess empty = new JudasAccess(missing);
        empty.foreground(true);
        assert empty.call("micOffer","").contains("undeclared");
        expect("Offer", "inactive");
        access.foreground(true);
        expect("Offer", "notRequested");
        assert host.requests == 0;
        assert access.call("permissionRequest","microphone").equals("pending");
        expect("Offer", "pending");
        assert access.call("permissionRequest","camera").equals("notRequested");
        assert host.requests == 1 && !access.onResult(0);
        assert access.onResult(host.code);
        expect("Offer", "denied");
        assert access.call("permissionRequest","microphone").equals("pending");
        host.granted = true;
        assert access.onResult(host.code);
        expect("Read", "inactive");
        expect("Offer", "confirming");
        Runnable stale = MicControls.confirm;
        MicControls.cancel.run();
        expect("Read", "stopped");
        expect("Offer", "confirming");
        stale.run();
        assert AudioRecord.opened == 0;
        SystemClock.now += 15000;
        MicControls.confirm.run();
        expect("Read", "expired");
        assert AudioRecord.opened == 0;
        System.out.println("PASS permission serialization, denial, grant, stale and expired consent");

        start();
        await("ready");
        assert mic("Read").equals("{\"state\":\"ready\",\"rms\":0.5}");
        mic("Offer");
        assert AudioRecord.opened == 1;
        expect("Stop", "stopped");
        for (short sample : AudioRecord.last) assert sample == 0;
        start();
        MicControls.cancel.run();
        expect("Read", "stopped");
        start();
        access.foreground(false);
        expect("Read", "inactive");
        access.foreground(true);
        expect("Read", "inactive");
        start();
        access.lostFocus();
        expect("Read", "inactive");
        start();
        SystemClock.now += 5000;
        awaitRelease(5);
        expect("Read", "expired");
        start();
        host.granted = false;
        awaitRelease(6);
        expect("Read", "revoked");
        host.granted = true;
        AudioRecord.bytes = -1;
        start();
        expect("Read", "unsupported");
        AudioRecord.bytes = 1024;
        AudioRecord.count = -3;
        start();
        await("error");
        assert AudioRecord.starts == 7 && AudioRecord.stops == 7 && AudioRecord.releases == 7;
        assert host.requests == 2;
        host.focus = false;
        expect("Offer", "inactive");
        host.focus = true;
        expect("Offer", "confirming");
        host.granted = false;
        MicControls.confirm.run();
        expect("Read", "revoked");
        assert AudioRecord.opened == 7;
        host.granted = true;
        AudioRecord.count = 0;
        start();
        int before = AudioRecord.reads;
        await("expired");
        assert AudioRecord.reads - before <= 250 && AudioRecord.releases == 8;
        System.out.println("PASS focus gate, revoke during prompt, zero reads and real five-second watchdog");
        System.out.println("PASS fake recorder, stop, pause/resume, focus, autonomous timeout/revocation, failures and cleanup");
    }
}
