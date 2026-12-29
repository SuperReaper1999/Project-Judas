package org.projectjudas.runtime;

import android.app.Activity;
import android.content.ContentResolver;
import android.content.Intent;
import android.net.Uri;
import android.os.CancellationSignal;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.charset.CharacterCodingException;
import java.nio.charset.StandardCharsets;

/** One foreground picker and one consumable result per Activity. */
final class JudasDocuments {
    private static final int OPEN = 0x4a44;
    // A delayed result must never write a later export's bytes to an old URI.
    // Keep request codes in the low 16 bits and separate from SDL and permission requests.
    private static final java.util.concurrent.atomic.AtomicInteger exports =
        new java.util.concurrent.atomic.AtomicInteger();
    private static final int LIMIT = 64 * 1024;
    private boolean foreground, destroyed, launched;
    private int request;
    private byte[] outgoing;
    private String result;
    private Thread worker;
    private CancellationSignal signal;

    private static String status(String state) {
        return "{\"state\":\"" + state + "\"}";
    }

    synchronized void foreground(boolean active) {
        foreground = active;
    }

    synchronized String open(Activity activity) {
        return begin(activity, null, null);
    }

    synchronized String create(Activity activity, byte[] text, byte[] title) {
        if (text == null || title == null) return status("invalidArgument");
        if (text.length > LIMIT) return status("tooLarge");
        if (title.length > 64) return status("invalidTitle");
        String name = new String(title, StandardCharsets.US_ASCII);
        if (!name.matches("[A-Za-z0-9][A-Za-z0-9 _-]{0,59}\\.txt")) return status("invalidTitle");
        try {
            StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(text));
        } catch (CharacterCodingException malformed) {
            return status("invalidUtf8");
        }
        return begin(activity, text, name);
    }

    private String begin(Activity activity, byte[] text, String title) {
        if (!foreground || destroyed) return status("inactive");
        if (request != 0 || worker != null || result != null) return status("busy");
        request = text == null ? OPEN : 0x5000 + (exports.getAndIncrement() & 0xfff);
        outgoing = text == null ? null : text.clone();
        activity.runOnUiThread(() -> launch(activity, title));
        return status("pending");
    }

    private void clearRequest() {
        request = 0;
        launched = false;
        outgoing = null;
    }

    private synchronized void launch(Activity activity, String title) {
        if (request == 0) return;
        if (!foreground || activity.isFinishing() || activity.isDestroyed()) {
            clearRequest();
            result = status("inactive");
            return;
        }
        try {
            Intent intent = request == OPEN
                ? new Intent(Intent.ACTION_OPEN_DOCUMENT).setType("text/*")
                    .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                : new Intent(Intent.ACTION_CREATE_DOCUMENT).setType("text/plain")
                    .putExtra(Intent.EXTRA_TITLE, title).addFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            launched = true;
            activity.startActivityForResult(intent, request);
        } catch (RuntimeException unavailable) {
            clearRequest();
            result = status("unavailable");
        }
    }

    synchronized String take() {
        if (destroyed) return status("inactive");
        if (request != 0 || worker != null) return status("pending");
        if (result == null) return status("idle");
        String value = result;
        result = null;
        return value;
    }

    // The picker itself pauses the Activity. A result can arrive before resume.
    synchronized boolean onResult(int code, int outcome, Intent data, ContentResolver resolver) {
        if (code != OPEN && (request == 0 || code != request)) return false;
        if (!launched || code != request) return true;
        byte[] payload = outgoing;
        clearRequest();
        if (outcome != Activity.RESULT_OK) {
            result = status(outcome == Activity.RESULT_CANCELED ? "cancelled" : "error");
            return true;
        }
        Uri uri = data == null ? null : data.getData();
        if (uri == null || !"content".equals(uri.getScheme()) ||
                uri.getAuthority() == null || uri.getAuthority().isEmpty()) {
            result = status("invalidUri");
            return true;
        }
        if (payload != null && (data.getFlags() & Intent.FLAG_GRANT_WRITE_URI_PERMISSION) == 0) {
            result = status("writeDenied");
            return true;
        }
        CancellationSignal cancellation = new CancellationSignal();
        signal = cancellation;
        worker = new Thread(() -> transfer(resolver, uri, cancellation, payload), "JudasDocument");
        worker.start();
        return true;
    }

    void destroy() {
        CancellationSignal cancellation;
        synchronized (this) {
            destroyed = true;
            clearRequest();
            result = null;
            if (worker != null) worker.interrupt();
            cancellation = signal;
        }
        if (cancellation != null) cancellation.cancel();
    }

    private void transfer(ContentResolver resolver, Uri uri, CancellationSignal cancellation, byte[] payload) {
        String value;
        try (android.content.res.AssetFileDescriptor file =
                 resolver.openAssetFileDescriptor(uri, payload == null ? "r" : "wt", cancellation)) {
            if (file == null || Thread.currentThread().isInterrupted()) throw new IOException();
            if (payload == null) {
                try (InputStream stream = file.createInputStream()) {
                    value = readText(stream);
                }
            } else {
                try (OutputStream stream = file.createOutputStream()) {
                    stream.write(payload);
                    stream.flush();
                }
                value = "{\"state\":\"written\",\"bytes\":" + payload.length + "}";
            }
        } catch (CharacterCodingException malformed) {
            value = status(payload == null ? "invalidUtf8" : "writeFailed");
        } catch (SecurityException denied) {
            value = status(payload == null ? "error" : "writeDenied");
        } catch (IOException | RuntimeException failed) {
            value = status(payload == null ? "error" : "writeFailed");
        }
        synchronized (this) {
            if (!destroyed) result = value;
            signal = null;
            worker = null;
        }
    }

    private static String readText(InputStream input) throws IOException {
        byte[] bytes = new byte[LIMIT + 1];
        int size = 0;
        while (size <= LIMIT) {
            if (Thread.currentThread().isInterrupted()) throw new IOException();
            int count = input.read(bytes, size, bytes.length - size);
            if (count < 0) break;
            if (count == 0) throw new IOException();
            size += count;
        }
        if (size > LIMIT) return status("tooLarge");
        String text = StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(bytes, 0, size)).toString();
        // GetStringUTFChars uses modified UTF-8. Escape UTF-16 units so even
        // supplementary characters and embedded NUL cross JNI as ASCII JSON.
        String hex = "0123456789abcdef";
        StringBuilder json = new StringBuilder("{\"state\":\"ready\",\"bytes\":");
        json.append(size).append(",\"text\":\"");
        for (int i = 0; i < text.length(); ++i) {
            char c = text.charAt(i);
            if (c >= ' ' && c <= '~' && c != '"' && c != '\\') json.append(c);
            else {
                json.append("\\u");
                for (int shift = 12; shift >= 0; shift -= 4)
                    json.append(hex.charAt((c >> shift) & 15));
            }
        }
        return json.append("\"}").toString();
    }
}
