package org.projectjudas.runtime;

import android.app.Activity;
import android.content.ContentResolver;
import android.content.Intent;
import android.content.res.AssetFileDescriptor;
import android.net.Uri;
import java.io.*;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

public class DocumentsProbe {
    private final JudasDocuments picker = new JudasDocuments();
    private final Activity owner = new Activity();
    private final ContentResolver provider = new ContentResolver();
    private final Intent selected = new Intent("result");

    private static void state(String json, String expected) {
        assert json.equals("{\"state\":\"" + expected + "\"}") : json;
    }

    private void start() {
        state(picker.open(owner), "pending");
        owner.queued.run();
    }

    private void submit(InputStream input) {
        start();
        provider.file = new AssetFileDescriptor();
        provider.file.input = input;
        assert picker.onResult(owner.code, Activity.RESULT_OK, selected, provider);
    }

    private String finish() throws Exception {
        for (int i = 0; i < 5000; ++i) {
            String value = picker.take();
            if (!value.equals("{\"state\":\"pending\"}")) {
                state(picker.take(), "idle");
                assert provider.opened == selected.data;
                if (provider.file != null) assert provider.file.closed;
                return value;
            }
            Thread.sleep(1);
        }
        throw new AssertionError("no result");
    }

    private void run() throws Exception {
        state(picker.open(owner), "inactive");
        picker.foreground(true);
        state(picker.open(owner), "pending");
        picker.foreground(false);
        owner.queued.run();
        assert owner.intent == null;
        state(picker.take(), "inactive");
        picker.foreground(true);
        owner.fail = true;
        start();
        state(picker.take(), "unavailable");
        owner.fail = false;
        start();
        assert owner.intent.action.equals(Intent.ACTION_OPEN_DOCUMENT);
        assert owner.intent.category.equals(Intent.CATEGORY_OPENABLE);
        assert owner.intent.type.equals("text/*");
        assert owner.intent.flags == Intent.FLAG_GRANT_READ_URI_PERMISSION;
        state(picker.open(owner), "busy");
        assert !picker.onResult(owner.code + 1, 0, null, provider);
        state(picker.take(), "pending");
        picker.foreground(false);
        assert picker.onResult(owner.code, Activity.RESULT_CANCELED, null, provider);
        picker.foreground(true);
        state(picker.open(owner), "busy");
        state(picker.take(), "cancelled");

        start();
        picker.onResult(owner.code, Activity.RESULT_OK, null, provider);
        state(picker.take(), "invalidUri");
        for (String uri : new String[]{null, "file:///secret", "content:///no-authority", "https://example.org"}) {
            start();
            selected.data = uri == null ? null : new Uri(uri);
            picker.onResult(owner.code, Activity.RESULT_OK, selected, provider);
            state(picker.take(), "invalidUri");
            assert provider.opened == null;
        }
        selected.data = new Uri("content://example.provider/doc/a%2Fb");
        start();
        picker.onResult(owner.code, Activity.RESULT_OK, selected, provider);
        state(finish(), "error"); // revoked grant
        start();
        picker.foreground(false);
        provider.file = new AssetFileDescriptor();
        provider.file.input = new ByteArrayInputStream(new byte[0]);
        picker.onResult(owner.code, Activity.RESULT_OK, selected, provider);
        picker.onResult(owner.code, Activity.RESULT_CANCELED, null, provider);
        picker.foreground(true);
        state(picker.open(owner), "busy");
        assert finish().equals("{\"state\":\"ready\",\"bytes\":0,\"text\":\"\"}");
        submit(new ByteArrayInputStream("a\"\\\n\0é🌍".getBytes("UTF-8")) {
            public int read(byte[] b, int off, int len) { return super.read(b, off, Math.min(len, 2)); }
        });
        assert finish().equals("{\"state\":\"ready\",\"bytes\":11,\"text\":\"a\\u0022\\u005c\\u000a\\u0000\\u00e9\\ud83c\\udf0d\"}");
        submit(new ByteArrayInputStream(new byte[]{(byte)0xc0, (byte)0x80}));
        state(finish(), "invalidUtf8");
        submit(new ByteArrayInputStream(new byte[65536]));
        assert finish().startsWith("{\"state\":\"ready\",\"bytes\":65536,");
        ByteArrayInputStream large = new ByteArrayInputStream(new byte[70000]);
        submit(large);
        state(finish(), "tooLarge");
        assert large.available() == 70000 - 65537;
        submit(new InputStream() {
            public int read() throws IOException { throw new IOException(); }
        });
        state(finish(), "error");

        CountDownLatch entered = new CountDownLatch(1), closed = new CountDownLatch(1);
        submit(new InputStream() {
            public int read() {
                entered.countDown();
                try { Thread.sleep(10000); } catch (InterruptedException expected) {}
                return -1;
            }
            public void close() { closed.countDown(); }
        });
        assert entered.await(3, TimeUnit.SECONDS);
        state(picker.take(), "pending");
        picker.destroy();
        assert provider.signal.cancelled && closed.await(3, TimeUnit.SECONDS);
        state(picker.take(), "inactive");
    }

    private static byte[] utf8(String text) {
        return text.getBytes(java.nio.charset.StandardCharsets.UTF_8);
    }

    private void beginExport(byte[] bytes) {
        state(picker.create(owner, bytes, utf8("Travel notes.txt")), "pending");
        owner.queued.run();
        assert owner.intent.action.equals(Intent.ACTION_CREATE_DOCUMENT);
        assert owner.intent.category.equals(Intent.CATEGORY_OPENABLE);
        assert owner.intent.type.equals("text/plain");
        assert owner.intent.title.equals("Travel notes.txt");
        assert owner.intent.flags == Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
    }

    private void destination(OutputStream stream) {
        provider.file = new AssetFileDescriptor();
        provider.file.output = stream;
        assert picker.onResult(owner.code, Activity.RESULT_OK, selected, provider);
    }

    private void exports() throws Exception {
        byte[] note = utf8("A\0é🌍\n"), name = utf8("Note.txt");
        state(picker.create(owner, note, name), "inactive");
        picker.foreground(true);
        state(picker.create(owner, null, name), "invalidArgument");
        state(picker.create(owner, new byte[65537], name), "tooLarge");
        state(picker.create(owner, new byte[]{(byte)0xed,(byte)0xa0,(byte)0x80}, name), "invalidUtf8");
        for (String title : new String[]{"", ".txt", "../note.txt", "a/b.txt", "C:\\a.txt", "x.txt.exe",
                "note.txt\n", "a\0.txt", "a\u202e.txt", "a.b.txt", " a.txt", "1" + new String(new char[60]).replace('\0','a') + ".txt"})
            state(picker.create(owner, note, utf8(title)), "invalidTitle");
        assert owner.queued == null;
        state(picker.take(), "idle");
        start();
        state(picker.create(owner, note, name), "busy");
        picker.onResult(owner.code, Activity.RESULT_CANCELED, null, provider);
        state(picker.take(), "cancelled");

        state(picker.create(owner, note, name), "pending");
        picker.foreground(false);
        owner.queued.run();
        state(picker.take(), "inactive");
        picker.foreground(true);
        owner.fail = true;
        state(picker.create(owner, note, name), "pending");
        owner.queued.run();
        state(picker.take(), "unavailable");
        owner.fail = false;
        beginExport(note);
        int cancelled = owner.code;
        state(picker.open(owner), "busy");
        state(picker.create(owner, note, name), "busy");
        picker.onResult(cancelled, Activity.RESULT_CANCELED, null, provider);
        state(picker.create(owner, note, name), "busy");
        state(picker.take(), "cancelled");
        beginExport(note);
        selected.data = new Uri("file:///tmp/no");
        picker.onResult(owner.code, Activity.RESULT_OK, selected, provider);
        state(picker.take(), "invalidUri");
        beginExport(note);
        selected.data = new Uri("content://example.provider/document/id%2F7");
        picker.onResult(owner.code, Activity.RESULT_OK, selected, provider);
        state(picker.take(), "writeDenied");
        assert provider.opens == 0;

        selected.addFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
        beginExport(note);
        picker.onResult(owner.code, Activity.RESULT_OK, selected, provider);
        state(finish(), "writeDenied");
        assert provider.opens == 1;
        byte[] snapshot = note.clone();
        beginExport(snapshot);
        snapshot[0] = 0;
        assert owner.code != cancelled;
        assert !picker.onResult(cancelled, Activity.RESULT_OK, selected, provider);
        assert provider.opens == 1;
        state(picker.take(), "pending");
        picker.foreground(false);
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        destination(out);
        picker.onResult(owner.code, Activity.RESULT_OK, selected, provider);
        picker.foreground(true);
        assert finish().equals("{\"state\":\"written\",\"bytes\":" + note.length + "}");
        assert provider.opens == 2 && provider.mode.equals("wt");
        assert java.util.Arrays.equals(out.toByteArray(), note);
        for (int size : new int[]{0,65536}) {
            beginExport(new byte[size]);
            out = new ByteArrayOutputStream();
            destination(out);
            assert finish().equals("{\"state\":\"written\",\"bytes\":" + size + "}");
            assert out.size() == size;
        }
        beginExport(note);
        destination(new OutputStream() {
            public void write(int b) throws IOException { throw new IOException("full"); }
        });
        state(finish(), "writeFailed");
        beginExport(note);
        destination(new ByteArrayOutputStream() {
            public void close() throws IOException { throw new IOException("close failed"); }
        });
        state(finish(), "writeFailed");

        CountDownLatch entered = new CountDownLatch(1), closed = new CountDownLatch(1);
        beginExport(note);
        destination(new OutputStream() {
            public void write(int b) throws IOException {
                entered.countDown();
                try { Thread.sleep(10000); } catch (InterruptedException e) { throw new IOException(e); }
            }
            public void close() { closed.countDown(); }
        });
        assert entered.await(3, TimeUnit.SECONDS);
        state(picker.open(owner), "busy");
        picker.destroy();
        assert provider.signal.cancelled && closed.await(3, TimeUnit.SECONDS);
        state(picker.take(), "inactive");
    }

    public static void main(String[] args) throws Exception {
        new DocumentsProbe().run();
        new DocumentsProbe().exports();
        JudasDocuments discarded = new JudasDocuments();
        Activity owner = new Activity();
        discarded.foreground(true);
        state(discarded.open(owner), "pending");
        discarded.destroy();
        owner.queued.run();
        assert owner.intent == null;
        state(discarded.take(), "inactive");
    }
}
