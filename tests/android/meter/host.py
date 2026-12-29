"""Compile real access + meter against minimal in-memory Android doubles. No device."""
from pathlib import Path
from subprocess import run
from tempfile import TemporaryDirectory

runtime = Path('platform/android/java/org/projectjudas/runtime')
stubs = {
# Unrelated services owned by the shared access broker. Fail on accidental dispatch.
'org.projectjudas.runtime.JudasPhoto': '''class JudasPhoto {
 JudasPhoto(android.app.Activity owner){}
 void foreground(boolean active){}
 boolean pending(){return false;}
 String read(){throw new AssertionError();}
 String capture(String grant,boolean pending){throw new AssertionError();}
}''',
'org.projectjudas.runtime.JudasNotifications': '''class JudasNotifications {
 JudasNotifications(android.app.Activity owner,JudasAccess access){}
 void pause(){}
 String call(String action,String name){throw new AssertionError();}
}''',
'android.Manifest': '''public class Manifest { public static class permission {
 public static final String RECORD_AUDIO="record", CAMERA="camera", ACCESS_COARSE_LOCATION="coarse",
 ACCESS_FINE_LOCATION="fine", INTERNET="internet", VIBRATE="vibrate", POST_NOTIFICATIONS="notifications";
}}''',
'android.os.Build': 'public class Build { public static class VERSION { public static int SDK_INT=36; }}',
'android.os.SystemClock': '''public class SystemClock {
 public static volatile long now;
 public static long elapsedRealtime(){return now;}
}''',
'android.app.NotificationManager': 'public class NotificationManager { public boolean areNotificationsEnabled(){return true;} }',
'android.content.pm.PackageManager': '''public class PackageManager {
 public static class NameNotFoundException extends Exception {}
 public static final int GET_PERMISSIONS=1, PERMISSION_GRANTED=0;
 public String[] requestedPermissions={"record","camera"};
 public PackageManager getPackageInfo(String name,int flags) throws NameNotFoundException {return this;}
}''',
'android.content.SharedPreferences': '''public class SharedPreferences {
 java.util.Map<String,String> values=new java.util.HashMap<>();
 public String getString(String key,String fallback){return values.getOrDefault(key,fallback);}
 public SharedPreferences edit(){return this;}
 public SharedPreferences putString(String key,String value){values.put(key,value);return this;}
 public void apply(){}
}''',
'android.app.Activity': '''import android.content.pm.PackageManager;
import android.content.SharedPreferences;
public class Activity {
 public final PackageManager pm=new PackageManager();
 public static final int MODE_PRIVATE=0;
 public volatile boolean granted;
 public boolean focus=true;
 public int requests, code;
 public String getPackageName(){return "test";}
 public PackageManager getPackageManager(){return pm;}
 public SharedPreferences getSharedPreferences(String key,int mode){return new SharedPreferences();}
 public int checkSelfPermission(String key){return granted && key.equals("record") ? 0 : -1;}
 public <T> T getSystemService(Class<T> type){throw new AssertionError();}
 public boolean isFinishing(){return false;}
 public boolean isDestroyed(){return false;}
 public boolean hasWindowFocus(){return focus;}
 public void runOnUiThread(Runnable r){r.run();}
 public void requestPermissions(String[] names,int request){
   if(names.length!=1 || !names[0].equals("record"))throw new AssertionError();
   requests++; code=request;
 }
}''',
'org.json.JSONException': 'public class JSONException extends Exception {}',
'org.json.JSONObject': '''public class JSONObject {
 String state;
 public JSONObject put(String key,String value) throws JSONException {if(key.equals("state"))state=value;return this;}
 public String toString(){return state;}
}''',
'org.projectjudas.runtime.JudasGps': '''class JudasGps {
 JudasGps(android.app.Activity a){}
 String stop(){return "";}
 String start(boolean estimates){throw new AssertionError();}
 String read(){throw new AssertionError();}
}''',
'org.projectjudas.runtime.MicControls': '''class MicControls {
 static Runnable confirm,cancel;
 MicControls(android.app.Activity owner){}
 void show(Runnable yes,Runnable no){confirm=yes;cancel=no;}
 void listening(){}
 void hide(){}
}''',
'android.media.AudioFormat': 'public class AudioFormat {public static final int CHANNEL_IN_MONO=1, ENCODING_PCM_16BIT=2;}',
'android.media.MediaRecorder': 'public class MediaRecorder { public static class AudioSource {public static final int MIC=1;} }',
'android.media.AudioRecord': '''public class AudioRecord {
 public static final int STATE_INITIALIZED=1, RECORDSTATE_RECORDING=2, READ_NON_BLOCKING=3;
 public static volatile int opened, starts, stops, releases, reads, bytes=640, count=320;
 public static short[] last;
 public static int getMinBufferSize(int rate,int channel,int format){return bytes;}
 public AudioRecord(int source,int rate,int channel,int format,int size){opened++;}
 public int getState(){return STATE_INITIALIZED;}
 public int getRecordingState(){return RECORDSTATE_RECORDING;}
 public void startRecording(){starts++;}
 public void stop(){stops++;}
 public void release(){releases++;}
 public int read(short[] buffer,int offset,int size,int mode){
   if(size!=320 || mode!=READ_NON_BLOCKING)throw new AssertionError();
   reads++;
   last=buffer;
   java.util.Arrays.fill(buffer,(short)16384);
   return count;
 }
}'''
}

with TemporaryDirectory() as tmp:
    for name, body in stubs.items():
        folder, cls = name.rsplit('.', 1)
        file = Path(tmp, folder.replace('.', '/'), cls + '.java')
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_text('package ' + folder + ';\n' + body)
    run(['javac', '--release', '8', '-d', tmp, *Path(tmp).rglob('*.java'),
         runtime/'JudasAccess.java', runtime/'JudasMicrophone.java', Path(__file__).with_name('Host.java')], check=True)
    run(['java', '-ea', '-cp', tmp, 'org.projectjudas.runtime.Host'], check=True, timeout=15)
