"""JDK + Node host test. Only synthetic decoded pixels, no SDK or device."""
import json
import os
import shutil
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
JAVA = ROOT / 'platform/android/java/org/projectjudas/runtime/JudasPhoto.java'

# Minimal Android doubles. Also compile the adapter separately against the SDK.
STUBS = {
    'android/Manifest': 'public class Manifest {public static class permission {public static final String CAMERA="camera";}}',
    'android/content/pm/PackageManager': 'public class PackageManager {public static final int PERMISSION_GRANTED=0;}',
    'android/provider/MediaStore': 'public class MediaStore {public static final String ACTION_IMAGE_CAPTURE="still";}',
    'android/content/Intent': """
public class Intent {
    public String action, type;
    public Object data;
    public Intent(String a) { action=a; }
    public String getType() { return type; }
    public Object getParcelableExtra(String name) {
        if (!name.equals("data")) throw new AssertionError();
        return data;
    }
}""",
    'android/graphics/Bitmap': """
public class Bitmap {
    public enum Config { HARDWARE, ARGB_8888 }
    public int width=64, height=32, bytes=8192;
    public boolean broken, recycled;
    public Config config=Config.ARGB_8888;
    public Config getConfig(){ return config; }
    public int getWidth(){ return width; }
    public int getHeight(){ return height; }
    public int getAllocationByteCount(){ return bytes; }
    public boolean isRecycled(){ return recycled; }
    public int getPixel(int x,int y){
        if (broken) throw new IllegalStateException();
        if (x<0 || y<0 || x>=width || y>=height) throw new AssertionError();
        return 0xff000080 | x<<16 | y<<8;
    }
}""",
    'android/app/Activity': """
public class Activity {
    public static final int RESULT_CANCELED=0, RESULT_OK=-1;
    public int grant=0, launches=0, code;
    public boolean missing, focus=true;
    public Runnable queued;
    public boolean isFinishing(){ return false; }
    public boolean isDestroyed(){ return false; }
    public boolean hasWindowFocus(){ return focus; }
    public int checkSelfPermission(String s){ return grant; }
    public void runOnUiThread(Runnable task){ queued=task; }
    public void startActivityForResult(android.content.Intent intent, int request){
        if (!intent.action.equals("still")) throw new AssertionError();
        if (missing) throw new IllegalStateException();
        launches++;
        code=request;
    }
}""",
    'android/app/AlertDialog': """
public class AlertDialog {
    public interface Click {void click(Object d, int which);}
    public interface Cancel {void cancel(Object d);}
    public static Click yes,no;
    public static Cancel back;
    public void dismiss(){}
    public static class Builder {
        public Builder(Activity a){}
        public Builder setTitle(String s){return this;}
        public Builder setMessage(String s){return this;}
        public Builder setPositiveButton(String s, Click c){yes=c;return this;}
        public Builder setNegativeButton(String s, Click c){no=c;return this;}
        public Builder setOnCancelListener(Cancel c){back=c;return this;}
        public AlertDialog show(){return new AlertDialog();}
    }
}""",
    'org/projectjudas/runtime/PhotoHost': r"""
import android.app.*;
import android.content.Intent;
import android.graphics.Bitmap;
public class PhotoHost {
    static Activity a = new Activity();
    static JudasPhoto photo = new JudasPhoto(a);
    static String capture(){return photo.capture("granted",false);}
    static void check(String value,String state){
        if (!value.equals("{\"state\":\""+state+"\"}")) throw new AssertionError(value);
    }
    static void prompt(){
        int count=a.launches;
        check(capture(),"pending");
        a.queued.run();
        check(capture(),"busy");
        check(photo.read(),"pending");
        assert count==a.launches;
    }
    static void open(){
        prompt();
        int count=a.launches;
        AlertDialog.yes.click(null,0);
        assert a.launches==count+1;
        photo.foreground(false);
        check(photo.read(),"inactive");
    }
    static void deliver(Object pixels,String mime){
        open();
        Intent result=new Intent(null);
        result.type=mime;
        result.data=pixels;
        assert photo.result(a.code,Activity.RESULT_OK,result);
        photo.foreground(true);
    }
    public static void main(String[] args){
        check(capture(),"inactive");
        photo.foreground(true);
        for(String grant:new String[]{"denied","undeclared","revoked","notRequested"})
            check(photo.capture(grant,false),grant);
        check(photo.capture("granted",true),"busy");
        assert a.queued==null;
        prompt(); AlertDialog.no.click(null,0); check(photo.read(),"cancelled");
        prompt(); AlertDialog.back.cancel(null); check(photo.read(),"cancelled");
        prompt(); a.grant=-1; AlertDialog.yes.click(null,0); check(photo.read(),"revoked"); a.grant=0;
        prompt(); a.missing=true; AlertDialog.yes.click(null,0); check(photo.read(),"unavailable"); a.missing=false;
        check(capture(),"pending"); Runnable stale=a.queued;
        photo.foreground(false); photo.foreground(true); stale.run();
        check(photo.read(),"cancelled");
        check(capture(),"pending"); a.focus=false; a.queued.run(); a.focus=true;
        check(photo.read(),"cancelled");
        prompt(); photo.foreground(false); AlertDialog.yes.click(null,0); photo.foreground(true);
        check(photo.read(),"cancelled");
        assert a.launches==0;
        open();
        assert !photo.result(42,0,null);
        assert photo.result(a.code,Activity.RESULT_CANCELED,null);
        photo.foreground(true);
        check(photo.read(),"cancelled");
        deliver(null,null); check(photo.read(),"invalid");
        deliver("uri","image/jpeg"); check(photo.read(),"invalid");
        deliver(new Bitmap(),"video/mp4"); check(photo.read(),"invalid");
        Bitmap b=new Bitmap();
        b.width=513; deliver(b,null); check(photo.read(),"invalid");
        b.width=0; deliver(b,null); check(photo.read(),"invalid");
        b.width=64; b.bytes=1048577; deliver(b,null); check(photo.read(),"invalid");
        b.bytes=8192; b.broken=true; deliver(b,null); check(photo.read(),"invalid");
        b.broken=false; b.recycled=true; deliver(b,null); check(photo.read(),"invalid");
        b.recycled=false; b.config=Bitmap.Config.HARDWARE; deliver(b,null); check(photo.read(),"invalid");
        deliver(new Bitmap(),"image/png"); a.grant=-1; check(photo.read(),"revoked"); a.grant=0;
        deliver(new Bitmap(),"image/jpeg"); photo.foreground(false); photo.foreground(true);
        check(photo.read(),"cancelled");
        deliver(new Bitmap(),null); check(capture(),"busy");
        System.out.println(photo.read());
        check(photo.read(),"idle");
        open(); photo.destroy(); assert photo.result(a.code,Activity.RESULT_OK,new Intent(null));
        photo.foreground(true); check(photo.read(),"cancelled");
    }
}"""
}


class PhotoTest(unittest.TestCase):
    def test_capture_and_swatch(self):
        javac = (str(Path(os.environ['JAVA_HOME']) / 'bin/javac')
                 if os.environ.get('JAVA_HOME') else shutil.which('javac'))
        if not javac or not Path(javac).is_file():
            self.skipTest('JDK unavailable')
        if not shutil.which('node'):
            self.skipTest('Node unavailable')
        java = Path(javac).parent / 'java'
        with tempfile.TemporaryDirectory() as folder:
            base = Path(folder)
            sources = [JAVA]
            for name, src in STUBS.items():
                target = base / (name + '.java')
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_text('package ' + name.rsplit('/', 1)[0].replace('/', '.') + ';\n' + src)
                sources.append(target)
            subprocess.run([javac, '--release', '8', '-encoding', 'UTF-8', '-d', base, *sources], check=True, timeout=30)
            result = subprocess.check_output([java, '-ea', '-cp', base,
                                              'org.projectjudas.runtime.PhotoHost'], text=True, timeout=30)
            self.assertLess(len(result), 2400)
            self.assertEqual(json.loads(result), {
                'state': 'ready', 'width': 16, 'height': 16,
                'rgb': [((17 + 2*x) << 16) | ((1 + 2*y) << 8) | 128 for y in range(16) for x in range(16)]
            })
            # Use the actual wrappers and example, replacing only the native dispatcher.
            parts = json.loads((ROOT / 'src/scripting/Modules.json').read_text())['libraries']
            library = ''.join((ROOT / p['source']).read_text().split('R"JS(')[1].split(')JS"')[0] for p in parts)
            (base / 'library.mjs').write_text(library)
            example = (ROOT / 'tests/android/PhotoSwatch.js').read_text()
            (base / 'example.mjs').write_text(example.replace("from 'judas'", "from './library.mjs'"))
            subprocess.run(['node', '--input-type=module', '-e', """
import assert from 'node:assert/strict';
import Swatch from './example.mjs';
let calls = [], color;
globalThis.__judas = (op, ...args) => {
    calls.push(op);
    if (op === 'photoCapture') return {state:'pending'};
    if (op === 'photoRead') return JSON.parse(process.argv[1]);
    if (op === 'uiFind') return 1;
    if (op === 'uiControl') {
        assert.deepEqual(args.slice(0,3), [1,'swatch','configure']);
        color = JSON.parse(args[3]).background;
    }
};
const script = new Swatch();
script.onUI({document:'palette', type:'click', element:'enable'});
script.uiUpdate();
assert.deepEqual(calls, ['permissionRequest']);
script.onUI({document:'palette', type:'click', element:'capture'});
script.uiUpdate();
script.uiUpdate();
assert.deepEqual(calls, ['permissionRequest','photoCapture','photoRead','uiFind','uiGet','uiControl']);
assert.deepEqual(color, {r:33/255,g:17/255,b:128/255,a:1});
""", result], cwd=base, check=True, timeout=30)


if __name__ == '__main__':
    unittest.main()
