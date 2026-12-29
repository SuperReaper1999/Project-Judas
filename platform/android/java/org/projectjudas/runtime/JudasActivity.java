package org.projectjudas.runtime;

import org.libsdl.app.SDLActivity;
import org.json.*;
import java.io.*;
import java.security.MessageDigest;

/** Native SDL Activity; gameplay, physics, rendering and JS run in libmain. */
public final class JudasActivity extends SDLActivity {
    @Override public void setOrientationBis(int width, int height, boolean resizable, String hint) {
        final int policy;
        try {
            policy = getPackageManager().getActivityInfo(getComponentName(), 0).screenOrientation;
        } catch (android.content.pm.PackageManager.NameNotFoundException error) {
            throw new IllegalStateException("Cannot read Judas activity orientation", error);
        }
        // SDL otherwise replaces even an explicit manifest policy with FULL_USER
        // when creating our resizable window. An omitted policy keeps SDL defaults.
        if (policy == android.content.pm.ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED) {
            super.setOrientationBis(width, height, resizable, hint);
        } else {
            setRequestedOrientation(policy);
        }
    }

    private android.media.AudioFocusRequest audioFocus;
    private final JudasAccess access = new JudasAccess(this);
    private final JudasDocuments documents = new JudasDocuments();
    @Override protected void onActivityResult(int code, int outcome, android.content.Intent data) {
        if (!documents.onResult(code, outcome, data, getApplicationContext().getContentResolver()) &&
            !access.photo.result(code, outcome, data))
            super.onActivityResult(code, outcome, data);
    }
    @Override protected void onDestroy() {
        access.foreground(false);
        documents.destroy();
        access.photo.destroy();
        super.onDestroy();
    }
    public String judasCreateText(byte[] text, byte[] title) {
        return documents.create(this, text, title);
    }
    public String judasAccess(String action, String name) {
        if ("documentOpenText".equals(action)) return documents.open(this);
        if ("documentTake".equals(action)) return documents.take();
        return access.call(action, name);
    }
    @Override public void onRequestPermissionsResult(int code, String[] names, int[] grants) {
        if (!access.onResult(code)) super.onRequestPermissionsResult(code, names, grants);
    }
    private boolean vibrationActive;
    private android.os.Vibrator vibrator;

    public synchronized boolean judasVibration(int amplitude, int milliseconds) {
        if (checkSelfPermission(android.Manifest.permission.VIBRATE) != android.content.pm.PackageManager.PERMISSION_GRANTED)
            return false;
        if (milliseconds == 0) {
            if (vibrator != null) vibrator.cancel();
            return true;
        }
        if (!vibrationActive) return false;
        if (vibrator == null) {
            vibrator = (android.os.Vibrator)getSystemService(VIBRATOR_SERVICE);
        }
        if (vibrator == null || !vibrator.hasVibrator()) return false;
        if (milliseconds < 0) return true;
        if (milliseconds > 5000 || amplitude < 1 || amplitude > 255) return false;
        try {
            vibrator.vibrate(android.os.VibrationEffect.createOneShot(milliseconds,
                vibrator.hasAmplitudeControl() ? amplitude : android.os.VibrationEffect.DEFAULT_AMPLITUDE));
            return true;
        } catch (SecurityException unavailable) {
            return false;
        }
    }

    private synchronized void enableVibration(boolean enabled) {
        vibrationActive = enabled;
        if (!enabled) judasVibration(0, 0);
    }
    private static native void nativeAudioFocus(boolean focused);
    @Override protected void onResume() {
        documents.foreground(true);
        access.foreground(true);
        super.onResume();
        enableVibration(true);
        android.media.AudioManager manager=(android.media.AudioManager)getSystemService(AUDIO_SERVICE);
        if(manager==null){nativeAudioFocus(false);return;}
        if(audioFocus==null)audioFocus=new android.media.AudioFocusRequest.Builder(android.media.AudioManager.AUDIOFOCUS_GAIN)
            .setAudioAttributes(new android.media.AudioAttributes.Builder().setUsage(android.media.AudioAttributes.USAGE_GAME)
                .setContentType(android.media.AudioAttributes.CONTENT_TYPE_MUSIC).build())
            .setWillPauseWhenDucked(true)
            .setOnAudioFocusChangeListener(change -> nativeAudioFocus(change==android.media.AudioManager.AUDIOFOCUS_GAIN)).build();
        nativeAudioFocus(manager.requestAudioFocus(audioFocus)==android.media.AudioManager.AUDIOFOCUS_REQUEST_GRANTED);
    }
    @Override public void onWindowFocusChanged(boolean focused) {
        if (!focused) access.lostFocus();
        super.onWindowFocusChanged(focused);
    }
    @Override protected void onPause() {
        documents.foreground(false);
        access.foreground(false);
        enableVibration(false);
        nativeAudioFocus(false);
        android.media.AudioManager manager=(android.media.AudioManager)getSystemService(AUDIO_SERVICE);
        if(manager!=null&&audioFocus!=null)manager.abandonAudioFocusRequest(audioFocus);
        super.onPause();
    }
    @Override protected void onCreate(android.os.Bundle state) {
        super.onCreate(state);
        if(android.os.Build.VERSION.SDK_INT>=33)BackApi33.install(this);
    }
    private static final class BackApi33 {
        static void install(final JudasActivity activity) {
            activity.getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                android.window.OnBackInvokedDispatcher.PRIORITY_DEFAULT,
                new android.window.OnBackInvokedCallback(){@Override public void onBackInvoked(){activity.onBackPressed();}});
        }
    }
    @Override public void onBackPressed() {
        // Back is ordinary logical input. It never silently terminates a game
        // while its project-owned pause menu should receive the action.
        SDLActivity.onNativeKeyDown(android.view.KeyEvent.KEYCODE_ESCAPE);
        SDLActivity.onNativeKeyUp(android.view.KeyEvent.KEYCODE_ESCAPE);
    }
    @Override protected String[] getLibraries() { return new String[]{"c++_shared", "SDL2", "main"}; }

    @Override protected String[] getArguments() {
        try {
            // SDL asks on its native application thread, not the Android UI thread.
            // Publish a complete immutable content generation before any engine IO.
            byte[] bytes=readAsset("judas-content.json", 8*1024*1024);
            JSONObject manifest=new JSONObject(new String(bytes, "UTF-8"));
            String generation=hex(MessageDigest.getInstance("SHA-256").digest(bytes));
            File parent=new File(getFilesDir(), "judas-content");
            File root=new File(parent,generation), ready=new File(root,".ready");
            if(!ready.isFile()) {
                File staging=new File(parent,generation+".staging");
                erase(staging); if(!staging.mkdirs())throw new IOException("Cannot create content staging");
                JSONArray files=manifest.getJSONArray("files");
                if(files.length()>50000)throw new IOException("Content file limit exceeded");
                long total=0;
                for(int i=0;i<files.length();++i) {
                    JSONObject entry=files.getJSONObject(i);String path=entry.getString("path");
                    File out=new File(staging,path);
                    if(path.startsWith("/")||path.contains("\\")||!out.getCanonicalPath().startsWith(staging.getCanonicalPath()+File.separator))
                        throw new IOException("Unsafe content path");
                    long expected=entry.getLong("bytes");total+=expected;
                    if(expected<0||total>1024L*1024*1024)throw new IOException("Content size limit exceeded");
                    File directory=out.getParentFile();if(!directory.isDirectory()&&!directory.mkdirs())throw new IOException("Cannot create content directory");
                    MessageDigest hash=MessageDigest.getInstance("SHA-256");long size=0;
                    try(InputStream in=getAssets().open("content/"+path); FileOutputStream stream=new FileOutputStream(out)) {
                        byte[] buffer=new byte[65536];int n;
                        while((n=in.read(buffer))!=-1){size+=n;if(size>expected)throw new IOException("Content length mismatch");hash.update(buffer,0,n);stream.write(buffer,0,n);}
                        stream.getFD().sync();
                    }
                    if(size!=expected||!hex(hash.digest()).equals(entry.getString("sha256")))throw new IOException("Content hash mismatch: "+path);
                }
                try(FileOutputStream marker=new FileOutputStream(new File(staging,".ready"))){marker.write(generation.getBytes("UTF-8"));marker.getFD().sync();}
                erase(root);if(!staging.renameTo(root))throw new IOException("Cannot publish content generation");
                // Only engine-owned immutable APK content is retired; saves are
                // elsewhere in private storage and never touched by this adapter.
                File[] old=parent.listFiles();if(old!=null)for(File f:old)if(!f.equals(root))erase(f);
            }
            android.os.Bundle settings=getPackageManager().getApplicationInfo(getPackageName(),android.content.pm.PackageManager.GET_META_DATA).metaData;
            boolean shadows=settings!=null&&settings.getBoolean("judas.shadows",false);
            if((getApplicationInfo().flags&android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE)!=0&&getIntent().hasExtra("judas.shadows"))
                shadows=getIntent().getBooleanExtra("judas.shadows",shadows);
            SDLActivity.nativeSetenv("JUDAS_SHADOWS",shadows?"1":"0");
            if(getIntent().getBooleanExtra("judas.profile",false)) {
                SDLActivity.nativeSetenv("JUDAS_PROFILE","1");
                SDLActivity.nativeSetenv("JUDAS_PROFILE_OUTPUT",new File(getFilesDir(),"judas-profile.json").getAbsolutePath());
            }
            configureBenchmark(settings);
            return new String[]{"--android-content",root.getAbsolutePath()};
        } catch(Exception e) {
            android.util.Log.e("Judas", "Native content startup failed",e);
            // No fallback to a partially extracted game or development tree.
            throw new IllegalStateException("Cannot prepare Judas content",e);
        }
    }
    private void configureBenchmark(android.os.Bundle settings) throws IOException {
        // A fixed developer interface, not arbitrary environment/path injection.
        SDLActivity.nativeSetenv("JUDAS_APP_BENCHMARK","0");
        if((getApplicationInfo().flags&android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE)==0)return;
        boolean enabled=settings!=null&&settings.getBoolean("judas.benchmark",false);
        if(getIntent().hasExtra("judas.benchmark"))enabled=getIntent().getBooleanExtra("judas.benchmark",enabled);
        if(!enabled)return;
        String key=settings==null?"":settings.getString("judas.benchmark.key","");
        int seconds=settings==null?20:settings.getInt("judas.benchmark.seconds",20);
        int warmup=settings==null?10:settings.getInt("judas.benchmark.warmup",10);
        if(getIntent().hasExtra("judas.benchmark.key"))key=getIntent().getStringExtra("judas.benchmark.key");
        if(getIntent().hasExtra("judas.benchmark.seconds"))seconds=getIntent().getIntExtra("judas.benchmark.seconds",seconds);
        if(getIntent().hasExtra("judas.benchmark.warmup"))warmup=getIntent().getIntExtra("judas.benchmark.warmup",warmup);
        if(key==null)key="";
        if(seconds<2||seconds>120||warmup<0||warmup>30||key.length()>64)
            throw new IOException("Invalid developer benchmark duration, warmup or control");
        for(int i=0;i<key.length();++i)if(key.charAt(i)<32)throw new IOException("Invalid developer benchmark control");
        // The native recorder owns creation of this new output directory.
        File output=new File(getFilesDir(),"benchmark-"+System.currentTimeMillis()+"-"+java.util.UUID.randomUUID());
        SDLActivity.nativeSetenv("JUDAS_BENCHMARK_DIR",output.getAbsolutePath());
        SDLActivity.nativeSetenv("JUDAS_BENCHMARK_KEY",key);
        SDLActivity.nativeSetenv("JUDAS_BENCHMARK_SECONDS",Integer.toString(seconds));
        SDLActivity.nativeSetenv("JUDAS_BENCHMARK_WARMUP",Integer.toString(warmup));
        SDLActivity.nativeSetenv("JUDAS_PROFILE_DEPTH","1");
        SDLActivity.nativeSetenv("JUDAS_APP_BENCHMARK","1");
    }
    private byte[] readAsset(String name,int limit)throws IOException {
        try(InputStream in=getAssets().open(name);ByteArrayOutputStream out=new ByteArrayOutputStream()){
            byte[] buffer=new byte[8192];int n;while((n=in.read(buffer))!=-1){if(out.size()+n>limit)throw new IOException("Manifest too large");out.write(buffer,0,n);}return out.toByteArray();
        }
    }
    private static String hex(byte[] bytes){StringBuilder s=new StringBuilder();for(byte b:bytes)s.append(String.format(java.util.Locale.ROOT,"%02x",b&255));return s.toString();}
    private static void erase(File file)throws IOException {
        if(file.isDirectory()){File[] children=file.listFiles();if(children==null)throw new IOException("Cannot list content");for(File child:children)erase(child);}
        if(file.exists()&&!file.delete())throw new IOException("Cannot retire content");
    }
}
