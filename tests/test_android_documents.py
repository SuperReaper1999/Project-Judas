"""Host contract test for the production picker with controlled Android boundaries."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
STUBS = {
    'app/Activity': '''
import android.content.Intent;
public class Activity {
    public static final int RESULT_OK=-1, RESULT_CANCELED=0;
    public Runnable queued;
    public int code;
    public Intent intent;
    public boolean fail;
    public void runOnUiThread(Runnable r) { queued=r; }
    public boolean isFinishing() { return false; }
    public boolean isDestroyed() { return false; }
    public void startActivityForResult(Intent i,int c) {
        if(fail) throw new IllegalStateException();
        intent=i; code=c;
    }
}''',
    'content/Intent': '''
import android.net.Uri;
public class Intent {
    public static final String ACTION_OPEN_DOCUMENT="open", CATEGORY_OPENABLE="openable";
    public static final int FLAG_GRANT_READ_URI_PERMISSION=1, FLAG_GRANT_WRITE_URI_PERMISSION=2;
    public static final String ACTION_CREATE_DOCUMENT="create", EXTRA_TITLE="title";
    public String title;
    public Intent putExtra(String key,String value) {
        if(!key.equals(EXTRA_TITLE)) throw new AssertionError();
        title=value; return this;
    }
    public int getFlags() { return flags; }
    public String action, category, type;
    public int flags;
    public Uri data;
    public Intent(String a) { action=a; }
    public Intent addCategory(String s) { category=s; return this; }
    public Intent setType(String s) { type=s; return this; }
    public Intent addFlags(int f) { flags|=f; return this; }
    public Uri getData() { return data; }
}''',
    'net/Uri': '''
public class Uri {
    private final java.net.URI uri;
    public Uri(String s) { uri=java.net.URI.create(s); }
    public String getScheme() { return uri.getScheme(); }
    public String getAuthority() { return uri.getAuthority(); }
}''',
    'os/CancellationSignal': '''
public class CancellationSignal {
    public volatile boolean cancelled;
    public void cancel() { cancelled=true; }
}''',
    'content/res/AssetFileDescriptor': '''
import java.io.*;
public class AssetFileDescriptor implements AutoCloseable {
    public OutputStream output;
    public OutputStream createOutputStream() { return output; }
    public InputStream input;
    public boolean closed;
    public InputStream createInputStream() { return input; }
    public void close() { closed=true; }
}''',
    'content/ContentResolver': '''
import android.content.res.AssetFileDescriptor;
import android.os.CancellationSignal;
import android.net.Uri;
public class ContentResolver {
    public AssetFileDescriptor file;
    public String mode;
    public int opens;
    public Uri opened;
    public CancellationSignal signal;
    public AssetFileDescriptor openAssetFileDescriptor(Uri uri,String mode,CancellationSignal c) {
        if(file!=null && !mode.equals(file.output!=null ? "wt" : "r")) throw new AssertionError();
        this.mode=mode; opens++;
        opened=uri; signal=c;
        if(file==null) throw new SecurityException();
        return file;
    }
}'''
}


class AndroidDocuments(unittest.TestCase):
    def test_picker(self):
        javac = (str(Path(os.environ['JAVA_HOME']) / 'bin/javac')
                 if os.environ.get('JAVA_HOME') else shutil.which('javac'))
        if not javac or not Path(javac).is_file():
            self.skipTest('JDK unavailable')
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name, body in STUBS.items():
                path = root / 'android' / (name + '.java')
                path.parent.mkdir(parents=True, exist_ok=True)
                package = 'android.' + name.rsplit('/', 1)[0].replace('/', '.')
                path.write_text('package ' + package + ';\n' + body)
            subprocess.run([javac, '--release', '8', '-encoding', 'UTF-8', '-d', root,
                            *root.rglob('*.java'),
                            ROOT / 'platform/android/java/org/projectjudas/runtime/JudasDocuments.java',
                            ROOT / 'tests/android/DocumentsProbe.java'], check=True, timeout=45)
            subprocess.run([Path(javac).with_name('java'), '-ea', '-cp', root,
                            'org.projectjudas.runtime.DocumentsProbe'], check=True, timeout=20)


if __name__ == '__main__':
    unittest.main()
