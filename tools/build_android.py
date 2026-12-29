#!/usr/bin/env python3
"""Offline-after-SDK-setup native Judas Android builder (APK or unsigned AAB). Compiles JudasJS for every ABI.
Uses the ordinary validated M38 content export and the Android-only CMake target.
Signing credentials stay outside source control. Default signing is DEVELOPMENT ONLY.
"""
import argparse, datetime, hashlib, json, os, re, shutil, subprocess, sys, tempfile, zipfile
try:
    import fcntl
except ImportError:
    fcntl=None
from pathlib import Path
from xml.sax.saxutils import escape

# Imports must not add untracked inputs before native build provenance is read.
sys.dont_write_bytecode = True

from package_sdk import identity, probe_identity
from verify_android import verify_apk, ANDROID_SYSTEM_LIBRARIES

ROOT = Path(__file__).resolve().parents[1]
NDK = '28.2.13676358'
BUILD_TOOLS = '36.0.0'

def run(args, **kw):
    print('+', ' '.join(map(str,args)), flush=True)
    return subprocess.run(list(map(str,args)), check=True, **kw)

def digest(path):
    with path.open('rb') as stream:return hashlib.file_digest(stream, 'sha256').hexdigest()

def zip_file(archive,path,name,compress_type=zipfile.ZIP_DEFLATED):
    """Stable generated entries; full native reproducibility still requires a fixed toolchain."""
    epoch=int(os.environ.get('SOURCE_DATE_EPOCH','315532800'))
    if not 315532800<=epoch<=4354819199:raise ValueError('SOURCE_DATE_EPOCH must be in the ZIP 1980..2107 range')
    stamp=datetime.datetime.fromtimestamp(epoch,datetime.timezone.utc)
    entry=zipfile.ZipInfo(name,(stamp.year,stamp.month,stamp.day,stamp.hour,stamp.minute,stamp.second))
    entry.create_system=3;entry.external_attr=0o100644<<16;entry.compress_type=compress_type
    archive.writestr(entry,path.read_bytes())

def identity_differences(info, reference):
    fields = ('version', 'channel', 'source_revision', 'source_tree', 'source_dirty',
              'source_fingerprint', 'source_origin')
    if info.get('source_origin') == 'git' and reference.get('source_origin') == 'git':
        fields += ('source_untracked_count', 'source_untracked_fingerprint')
    return [field for field in fields
            if field not in info or field not in reference or info[field] != reference[field]]


def matching_identity(info, reference):
    return not identity_differences(info, reference)


def identity_mismatch_message(name, info, reference):
    differences = identity_differences(info, reference)
    details = '; '.join(f'{field}: desktop={info.get(field, "<missing>")!r}, '
                        f'Android={reference.get(field, "<missing>")!r}' for field in differences)
    message = f'{name} does not match configured Android identity ({details}). '
    channels = {'Alpha', 'Beta', 'Experimental', 'Stable', 'Local'}
    if differences == ['channel'] and info.get('channel') in channels and reference.get('channel') in channels:
        message += (f'Rerun with --channel {info["channel"]} to match these desktop tools, '
                    'or deliberately build desktop tools for the requested Android channel.')
    else:
        if 'channel' in differences and info.get('channel') in channels:
            message += f'Use --channel {info.get("channel")} to match the desktop channel. '
        message += 'Use desktop and Android builds from one unchanged source/version candidate; rebuild mismatched tools.'
    return message


def jdk_tools(environment=None):
    """Use one complete JDK; never mix a JRE's java with a different javac."""
    env=dict(os.environ if environment is None else environment)
    home=env.get('JAVA_HOME')
    compiler=Path(home)/'bin/javac' if home else shutil.which('javac',path=env.get('PATH'))
    if not compiler or not Path(compiler).is_file():
        raise ValueError('A complete JDK is required; set JAVA_HOME/PATH to JDK 17+ (a JRE is insufficient)')
    home=Path(compiler).resolve().parent.parent
    result={name:home/'bin'/name for name in ('java','javac','keytool')}
    if any(not path.is_file() for path in result.values()):
        raise ValueError(f'Incomplete JDK at {home}; java, javac and keytool must come from one JDK 17+')
    check=subprocess.run([result['javac'],'-version'],capture_output=True,text=True,timeout=10)
    label=(check.stdout+check.stderr).strip()
    found=re.search(r'javac (\d+)(?:\.|\s|$)',label)
    if check.returncode or not found or int(found[1])<17:
        raise ValueError(f'JDK 17+ is required; detected {label or "unknown javac"}')
    env['JAVA_HOME']=str(home);env['PATH']=str(home/'bin')+os.pathsep+env.get('PATH','')
    return result,env,label

def publish_apk(signed,output,report):
    """Prepare the APK and both receipts, with rollback on ordinary I/O failure.

    Three renames are not power-loss atomic. A reader must verify the checksum
    pair and must not consume a destination while another process publishes it.
    """
    if output.suffix.lower()!='.apk':raise ValueError('Android output must end in .apk')
    targets=[output,output.with_suffix('.build.json'),output.with_suffix('.sha256')]
    if any(path.is_symlink() or (path.exists() and not path.is_file()) for path in targets):
        raise ValueError('APK outputs/receipts must be ordinary files, not symlinks or directories')
    output.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=output.stem+'.publish-',dir=output.parent) as folder:
        folder=Path(folder);prepared=[folder/path.name for path in targets]
        shutil.copyfile(signed,prepared[0])
        report=dict(report,apk=str(output),sha256=digest(prepared[0]))
        prepared[1].write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
        prepared[2].write_text(f'{report["sha256"]}  {output.name}\n{digest(prepared[1])}  {targets[1].name}\n',encoding='utf-8')
        backups={};published=[]
        try:
            for index,target in enumerate(targets):
                if target.exists():
                    backup=folder/('previous-'+str(index));os.replace(target,backup);backups[target]=backup
                os.replace(prepared[index],target);published.append(target)
        except BaseException:
            for target in reversed(published):target.unlink()
            for target,backup in backups.items():os.replace(backup,target)
            raise
    return report

# Only these manifest entries may come from a project. The game's scripts
# have a matching runtime allowlist and can never extend the installed set.
ANDROID_PERMISSIONS = {
    'internet': ('INTERNET',), 'vibrate': ('VIBRATE',),
    'location': ('ACCESS_COARSE_LOCATION',),
    'preciseLocation': ('ACCESS_COARSE_LOCATION', 'ACCESS_FINE_LOCATION'),
    'camera': ('CAMERA',), 'microphone': ('RECORD_AUDIO',),
    'notifications': ('POST_NOTIFICATIONS',),
}
LEGACY_PERMISSIONS = ('internet', 'vibrate')


def package_permissions(project):
    """Read only the canonical text emitted by --stage-content, never the live editor file."""
    lines = project.read_text(encoding='utf-8').split('\n')
    if lines[0] != 'JudasProject 1':
        raise ValueError('Expected the staged game.judasproj format')
    entries = [line for line in lines if line.startswith('android-permissions')]
    if not entries:
        return LEGACY_PERMISSIONS
    match = re.fullmatch(r'android-permissions "([a-zA-Z ]*)"', entries[0])
    if len(entries) != 1 or not match:
        raise ValueError('Invalid Android permissions in staged project')
    return tuple(match[1].split())


def manifest_permissions(permissions):
    selected = set(permissions)
    if (len(selected) != len(permissions) or not selected <= ANDROID_PERMISSIONS.keys()
            or {'location', 'preciseLocation'} <= selected):
        raise ValueError('Invalid, duplicate or conflicting Android permissions')
    return [item for name, items in ANDROID_PERMISSIONS.items() if name in selected for item in items]


def check_apk_permissions(dump, declared):
    """Check the compiled manifest, including a touch-only game's empty list."""
    entries = [line.strip() for line in dump.splitlines() if line.strip().startswith('uses-permission')]
    expected = ['android.permission.' + name for name in declared]
    if sorted(entries) != sorted(f"uses-permission: name='{name}'" for name in expected):
        raise ValueError(f'Final APK permissions differ from project settings: {entries!r}, expected {expected!r}')
    return expected


def android_manifest(a, engine_version, permissions=LEGACY_PERMISSIONS):
    # Native activity policy is authoritative; no per-frame orientation workaround.
    if a.orientation not in ('any', 'landscape', 'portrait', 'sensorLandscape', 'sensorPortrait'):
        raise ValueError('Unsupported Android orientation')
    # System overlays (including display cutout changes) can replace Android's
    # resource paths. Let SDL keep its native window through that change.
    # Game files come from the immutable export and use no themed views.
    orientation = '' if a.orientation == 'any' else f' android:screenOrientation="{a.orientation}"'
    declarations = [f'<uses-permission android:name="android.permission.{name}"/>'
                    for name in manifest_permissions(permissions)]
    # Do not exclude touch-only devices through implied Play Store features.
    optional = {'location': ('location', 'location.network'),
                'preciseLocation': ('location', 'location.network', 'location.gps'),
                'camera': ('camera', 'camera.autofocus'), 'microphone': ('microphone',)}
    for key, features in optional.items():
        if key in permissions:
            declarations.extend(f'<uses-feature android:name="android.hardware.{feature}" android:required="false"/>'
                                for feature in features)
    policy = '\n'.join(declarations)
    return f'''<manifest xmlns:android="http://schemas.android.com/apk/res/android" package="{a.id}" android:versionCode="{a.version_code}" android:versionName="{escape(a.version_name,{chr(34):"&quot;"})}">
{policy}
<uses-sdk android:minSdkVersion="26" android:targetSdkVersion="36"/>
<uses-feature android:glEsVersion="0x00030000" android:required="true"/>
<uses-feature android:name="android.hardware.touchscreen" android:required="false"/>
<uses-feature android:name="android.hardware.gamepad" android:required="false"/>
<application android:appCategory="game" android:label="{escape(a.name,{'"':'&quot;'})}" android:icon="@drawable/judas_icon" android:theme="@android:style/Theme.Material.NoActionBar.Fullscreen" android:allowBackup="false" android:debuggable="{'false' if a.keystore else 'true'}" android:extractNativeLibs="false" android:hasCode="true">
<meta-data android:name="judas.shadows" android:value="{str(a.shadows=='on').lower()}"/>
<meta-data android:name="judas.engineVersion" android:value="{escape(engine_version,{chr(34):'&quot;'})}"/>
<meta-data android:name="judas.buildChannel" android:value="{a.channel}"/>
<meta-data android:name="judas.benchmark" android:value="{str(a.benchmark).lower()}"/>
<meta-data android:name="judas.benchmark.key" android:value="{escape(a.benchmark_key,{chr(34):'&quot;'})}"/>
<meta-data android:name="judas.benchmark.seconds" android:value="{a.benchmark_seconds}"/>
<meta-data android:name="judas.benchmark.warmup" android:value="{a.benchmark_warmup}"/>
<activity{orientation} android:name="org.projectjudas.runtime.JudasActivity" android:exported="true" android:configChanges="keyboard|keyboardHidden|orientation|screenLayout|screenSize|smallestScreenSize|uiMode|layoutDirection|density|navigation|assetsPaths" android:resizeableActivity="true">
<intent-filter><action android:name="android.intent.action.MAIN"/><category android:name="android.intent.category.LAUNCHER"/></intent-filter>
</activity></application></manifest>'''

def parse_args(argv=None):
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('project', type=Path)
    p.add_argument('--output',required=True,type=Path)
    p.add_argument('--sdk',type=Path,default=Path(os.environ.get('ANDROID_HOME',Path.home()/'Android/Sdk')))
    p.add_argument('--cache',type=Path,help='Isolated native/staging cache; default .cache/android/<channel>')
    p.add_argument('--preset',choices=['development','release'],default='development',help='Release requires explicit app version and private signing credentials')
    p.add_argument('--channel',choices=['Alpha','Beta','Experimental','Stable','Local'],default='Experimental',help='Engine build channel, independent of Android app version/signing')
    p.add_argument('--engine-version',help='Override checked-in engine version; does not change the game save/content identity')
    p.add_argument('--native-js',action='store_true',default=True,help='Compatibility flag. JudasJS is always compiled to C++.')
    p.add_argument('--format', choices=['apk', 'aab'], default='apk',
                   help='Default signed APK, or unsigned arm64 development AAB')
    p.add_argument('--bundletool', type=Path, help='Local bundletool-all JAR for --format aab')
    p.add_argument('--abis', help='APK defaults to arm64-v8a,x86_64. AAB requires arm64-v8a')
    p.add_argument('--orientation', choices=['any','landscape','portrait','sensorLandscape','sensorPortrait'], default='any', help='Android activity orientation; any preserves device rotation. Android may override restrictions in large-screen or multi-window modes.')
    p.add_argument('--shadows',choices=['off','on'],default='off',help='Mobile graphics profile; physics is unchanged')
    p.add_argument('--benchmark',action='store_true',help='Enable developer-only normal-application performance logging')
    p.add_argument('--benchmark-key',default='',help='Optional launch control held after benchmark warmup (at most 64 characters)')
    p.add_argument('--benchmark-seconds',type=int,default=20,help='Measured benchmark duration, 2..120 seconds')
    p.add_argument('--benchmark-warmup',type=int,default=10,help='Benchmark warmup, 0..30 seconds')
    p.add_argument('--jobs',type=int,default=4)
    p.add_argument('--icu-host-tools',type=Path,help='Reuse a matching ICU 76.1 host build without rebuilding its tools')
    p.add_argument('--id')
    p.add_argument('--name')
    p.add_argument('--version-code',type=int)
    p.add_argument('--version-name')
    p.add_argument('--exporter',type=Path,default=ROOT/'build/judas_export')
    p.add_argument('--desktop-runtime',type=Path,default=ROOT/'build/judas')
    p.add_argument('--keystore',type=Path)
    p.add_argument('--key-alias')
    p.add_argument('--password-env')
    a=p.parse_args(argv)
    if a.format == 'aab':
        if a.preset != 'development' or any(x is not None for x in (a.keystore, a.key_alias, a.password_env)):
            p.error('AAB export is unsigned development only. Omit signing options and --preset release')
        if a.abis not in (None, 'arm64-v8a'):
            p.error('AAB export supports only arm64-v8a')
        a.abis = 'arm64-v8a'
        if not a.bundletool or not a.bundletool.is_file():
            p.error('AAB export requires --bundletool /path/to/bundletool-all.jar')
        if os.path.lexists(a.output):
            p.error('Choose a new .aab output path')
        if a.output.resolve().is_relative_to(a.project.resolve().parent):
            p.error('Choose an AAB output outside the project')
    elif a.bundletool is not None:
        p.error('--bundletool requires --format aab')
    elif a.abis is None:
        a.abis = 'arm64-v8a,x86_64'
    if a.format == 'apk' and a.password_env is None:
        a.password_env = 'JUDAS_SIGNING_PASSWORD'
    if a.benchmark and (a.preset=='release' or a.keystore):
        p.error('Benchmark mode requires a debuggable development APK without a private keystore')
    if not 2<=a.benchmark_seconds<=120:p.error('benchmark-seconds must be 2..120')
    if not 0<=a.benchmark_warmup<=30:p.error('benchmark-warmup must be 0..30')
    if len(a.benchmark_key)>64 or any(ord(c)<32 for c in a.benchmark_key):
        p.error('benchmark-key must contain at most 64 characters and no control characters')
    if a.preset=='release':
        missing=[name for name in ('id','name','version_code','version_name','keystore','key_alias') if getattr(a,name) is None]
        if missing:p.error('Release preset requires explicit '+', '.join('--'+name.replace('_','-') for name in missing))
    stem=re.sub(r'[^a-z0-9_]', '_', a.project.stem.lower())
    if not stem or not stem[0].isalpha():stem='game_'+stem
    a.id=a.id or 'org.projectjudas.'+stem
    a.name=a.name or a.project.stem.replace('_',' ').title()
    a.version_code=a.version_code if a.version_code is not None else 1
    a.version_name=a.version_name or 'development'
    if a.format == 'apk':a.key_alias=a.key_alias or 'judas-development'
    a.cache=a.cache or ROOT/'.cache/android'/a.channel
    if not re.fullmatch(r'[A-Za-z][A-Za-z0-9_]*(\.[A-Za-z][A-Za-z0-9_]*)+',a.id):p.error('Invalid Android application ID')
    if not 1<=a.version_code<=2100000000:p.error('version-code must be 1..2100000000')
    if not a.version_name.strip() or not a.name.strip():p.error('Application name/version-name cannot be blank')
    abis=a.abis.split(',')
    if not abis or len(set(abis))!=len(abis) or any(x not in ('arm64-v8a','x86_64') for x in abis):p.error('Use unique arm64-v8a and/or x86_64 ABIs')
    if not 1<=a.jobs<=32:p.error('jobs must be 1..32')
    if a.output.suffix.lower() != '.' + a.format:
        p.error('Android output must end in .' + a.format)
    if a.format == 'apk' and any(path.is_symlink() or (path.exists() and not path.is_file()) for path in (a.output,a.output.with_suffix('.build.json'),a.output.with_suffix('.sha256'))):p.error('APK outputs/receipts must be ordinary files, not symlinks or directories')
    if a.keystore:
        if not a.keystore.is_file():p.error('Signing keystore does not exist')
        if not os.environ.get(a.password_env):p.error('Signing password environment variable is missing')
    return a,p

def main():
    a,p=parse_args()
    if sys.platform!='linux' or fcntl is None:p.error('APK packaging currently requires a Linux host; see docs/ANDROID.md')
    try:jdk,jdk_env,jdk_version=jdk_tools()
    except (ValueError,subprocess.SubprocessError) as error:p.error(str(error))
    os.environ.update({key:jdk_env[key] for key in ('JAVA_HOME','PATH')})
    sdk=a.sdk.resolve();cache=a.cache.resolve();cache.mkdir(parents=True,exist_ok=True)
    # One coherent native/staging/signing transaction per cache. Never race an
    # existing build or remove its staging tree during another export.
    with (cache/'.android-build.lock').open('a') as cache_lock:
        try:fcntl.flock(cache_lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        except BlockingIOError:p.error('Another Android build owns this cache; wait or use --cache elsewhere')
        build_apk(a,p,jdk,jdk_version,sdk,cache)


def prepare_native_scripts(a, cache, package):
    # Compile the validated, frozen package so edits to the authoring project
    # during a multi-ABI build cannot change the scripts shipped as assets.
    run([a.exporter.resolve(), '--stage-content', a.project.resolve(), package, a.desktop_runtime.resolve()])
    unit = cache / 'JudasAndroidProject.cpp'
    run(['node', ROOT / 'scripts/native_objects.mjs', package / 'game.judasproj',
         unit, a.exporter.resolve()])
    return unit


def build_apk(a,p,jdk,jdk_version,sdk,cache):
    with tempfile.TemporaryDirectory(prefix='snapshot-',dir=cache) as folder:
        _build_apk(a,p,jdk,jdk_version,sdk,cache,Path(folder)/'content')


def check_system_stubs(verified, ndk):
    for name,binary in verified['native'].items():
        abi=name.split('/')[1];triple='aarch64-linux-android' if abi=='arm64-v8a' else 'x86_64-linux-android'
        for library in set(binary['needed']) & ANDROID_SYSTEM_LIBRARIES:
            stub=ndk/f'toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/{triple}/26/{library}'
            if not stub.is_file():raise ValueError(f'Android system dependency has no API-26 NDK stub: {stub}')


def _build_apk(a,p,jdk,jdk_version,sdk,cache,package):
    from native_player import audit_native_link
    abis=a.abis.split(',')
    tools=sdk/'build-tools'/BUILD_TOOLS;android=sdk/'platforms/android-36/android.jar'
    ndk=sdk/'ndk'/NDK
    for f in [tools/'aapt2',tools/'d8',tools/'apksigner',tools/'zipalign',android,ndk/'build/cmake/android.toolchain.cmake']:
        if not f.is_file():p.error(f'Missing {f}; see docs/ANDROID.md SDK setup')
    desktop_info={name:probe_identity(executable.resolve()) for name,executable in [('exporter',a.exporter),('desktopRuntime',a.desktop_runtime)]}
    if not matching_identity(desktop_info['exporter'],desktop_info['desktopRuntime']):p.error('Desktop exporter/runtime identities differ; rebuild both before compiling Android')
    unit=prepare_native_scripts(a,cache,package)
    permissions=package_permissions(package/'game.judasproj')
    declared=manifest_permissions(permissions)
    unit_hash=digest(unit)
    link_hashes={}
    script_option=f'-DJUDAS_ANDROID_NATIVE_UNIT:FILEPATH={unit}'
    native={};build_identities={}
    known=sorted(cache.glob('android-*/unicode/host/src/judas_icu_host-build/config/icucross.mk'))
    host_tools=a.icu_host_tools.resolve() if a.icu_host_tools else known[0].parent.parent if known else None
    for abi in abis:
        b=cache/('android-'+abi)
        cross_host=[f'-DJUDAS_ICU_HOST_TOOLS={host_tools}'] if host_tools else []
        version=[f'-DJUDAS_ENGINE_VERSION={a.engine_version or ""}']
        run(['cmake','-S',ROOT,'-B',b,f'-DCMAKE_TOOLCHAIN_FILE={ndk}/build/cmake/android.toolchain.cmake',f'-DANDROID_ABI={abi}',
             '-DANDROID_PLATFORM=android-26','-DANDROID_STL=c++_shared','-DCMAKE_BUILD_TYPE=Release',
             f'-DJUDAS_BUILD_CHANNEL={a.channel}',script_option]+version+cross_host)
        build_identities[abi]=identity(b/'judas-build-info-Release.json',release=a.preset=='release')
        for name,info in desktop_info.items():
            if not matching_identity(info,build_identities[abi]):p.error(identity_mismatch_message(name, info, build_identities[abi]))
        run(['cmake','--build',b,'--target','main','-j',a.jobs]);native[abi]=b
        completed=identity(b/'judas-build-info-Release.json',release=a.preset=='release')
        if completed!=build_identities[abi]:p.error(f'{abi} identity changed during native compilation; freeze one candidate and rebuild desktop/native tools before packaging')
        link_hashes[abi]=audit_native_link(b/'android-native-player.map',unit,unit_hash)
        build_identities[abi]=completed
        own_host=b/'unicode/host/src/judas_icu_host-build'
        if (own_host/'config/icucross.mk').exists():host_tools=own_host
    identities=list(build_identities.values())
    if any(not matching_identity(info,identities[0]) for info in identities):
        p.error('Native ABI builds have different source/version/channel identities; rebuild from one unchanged candidate')
    for name,executable in [('exporter',a.exporter),('desktopRuntime',a.desktop_runtime)]:
        if probe_identity(executable.resolve())!=desktop_info[name]:p.error(f'{name} changed during native compilation; use an unchanged desktop/native candidate')
    stage=cache/'apk-staging'
    if stage.exists():shutil.rmtree(stage)
    stage.mkdir()
    assets=stage/'assets';content=assets/'content';content.mkdir(parents=True)
    (assets/'judas-build-info.json').write_text(json.dumps({'schema':1,'kind':'judas-android','abis':build_identities,
        'scripting':'native','generatedUnitSha256':unit_hash},sort_keys=True,indent=2)+'\n')
    # Never package a host binary or host provenance as Android assets.
    ignored={'judas','judas.exe','judas-runtime.txt','libSDL2-2.0.so.0','BUILD_PROVENANCE.json'}
    for path in sorted(package.rglob('*')):
        if not path.is_file() or path.relative_to(package).parts[0] in ignored:continue
        rel=path.relative_to(package)
        if len(rel.parts)==1 and (path.suffix in ('.so','.dll','.exe') or '.so.' in path.name):continue
        out=content/rel;out.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(path,out)
    licences=content/'engine/licenses';licences.mkdir(parents=True,exist_ok=True)
    for notice in ['SDL-LICENSE.txt','GLM-COPYING.txt']:shutil.copyfile(ROOT/'third_party/android'/notice,licences/notice)
    records=[{'path':f.relative_to(content).as_posix(),'bytes':f.stat().st_size,'sha256':digest(f)} for f in sorted(content.rglob('*')) if f.is_file()]
    (assets/'judas-content.json').write_text(json.dumps({'schema':1,'files':records},sort_keys=True,separators=(',',':')))
    res=stage/'res/drawable';res.mkdir(parents=True)
    shutil.copyfile(ROOT/'assets/branding/judas-icon.png',res/'judas_icon.png')
    manifest=stage/'AndroidManifest.xml'
    manifest.write_text(android_manifest(a, identities[0]['version'], permissions), encoding='utf-8')
    java=stage/'java';java.mkdir();classes=stage/'classes';classes.mkdir()
    first=next(iter(native.values()))
    # SDL 2.32's receivers predate target-36 export flags. Patch only the
    # staged Java copy; the pinned upstream archive and its hash stay intact.
    sdl_java=stage/'sdl-java';shutil.copytree(first/'_deps/judas_sdl-src/android-project/app/src/main/java',sdl_java)
    hid=sdl_java/'org/libsdl/app/HIDDeviceManager.java';text=hid.read_text()
    for receiver,flag in [('mUsbBroadcast','RECEIVER_NOT_EXPORTED'),('mBluetoothBroadcast','RECEIVER_EXPORTED')]:
        old=f'mContext.registerReceiver({receiver}, filter);'
        if text.count(old)!=1:raise RuntimeError('Pinned SDL receiver patch no longer applies')
        text=text.replace(old,f'if (Build.VERSION.SDK_INT >= 33) mContext.registerReceiver({receiver}, filter, Context.{flag}); else '+old)
    hid.write_text(text)
    sources=list(sdl_java.rglob('*.java'))
    sources+=list((ROOT/'platform/android/java').rglob('*.java'))
    run([tools/'aapt2','compile','--dir',stage/'res','-o',stage/'resources.zip'])
    run([tools/'aapt2','link','-o',stage/'resources.apk','--manifest',manifest,'-I',android,'--java',java,'-A',assets,stage/'resources.zip'])
    sources+=list(java.rglob('*.java'))
    args=stage/'javac.args';args.write_text('\n'.join('"'+str(x)+'"' for x in sources))
    run([jdk['javac'],'-encoding','UTF-8','--release','8','-classpath',android,'-d',classes,'@'+str(args)])
    # d8 accepts a jar of classes, avoiding command-line length limits on Windows.
    jar=stage/'classes.jar'
    with zipfile.ZipFile(jar,'w') as z:
        for f in sorted(classes.rglob('*.class')):zip_file(z,f,f.relative_to(classes).as_posix())
    dex=stage/'dex';dex.mkdir()
    run([tools/'d8','--release','--min-api','26','--lib',android,'--output',dex,jar])
    unsigned=stage/'unsigned.apk';shutil.copyfile(stage/'resources.apk',unsigned)
    shipped_native=[]
    with zipfile.ZipFile(unsigned,'a') as z:
        zip_file(z,dex/'classes.dex','classes.dex')
        for abi,b in native.items():
            triple='aarch64-linux-android' if abi=='arm64-v8a' else 'x86_64-linux-android'
            shared=ndk/f'toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/{triple}/libc++_shared.so'
            for f in [b/'libmain.so',b/'_deps/judas_sdl-build/libSDL2.so',shared]:
                stripped=stage/'native'/abi/f.name;stripped.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(f,stripped)
                run([ndk/'toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip','--strip-unneeded',stripped])
                name=f'lib/{abi}/{f.name}'
                shipped_native.append({'path':name,'bytes':stripped.stat().st_size,'sha256':digest(stripped)})
                zip_file(z,stripped,name,compress_type=zipfile.ZIP_STORED)
        native_manifest=stage/'judas-native.json'
        native_manifest.write_text(json.dumps({'schema':1,'files':shipped_native},sort_keys=True,separators=(',',':')))
        zip_file(z,native_manifest,'assets/judas-native.json')
    if a.format == 'aab':
        # This private intermediate is built under the cache lock from the same
        # staged project. Finish before creating, opening or using signing keys.
        from build_android_bundle import assemble_verified
        verified = verify_apk(unsigned, expected_identities=build_identities)
        check_system_stubs(verified, ndk)
        a.output.parent.mkdir(parents=True, exist_ok=True)
        report = assemble_verified(unsigned, a.output, tools, a.bundletool, verified)
        report.update(generatedUnitSha256=unit_hash, linkMapSha256=link_hashes,
                      engine=build_identities, desktopTools=desktop_info, preset=a.preset)
        print(json.dumps(report, sort_keys=True))
        print(f'Unsigned development AAB: {a.output}\nSHA256: {report["sha256"]}')
        return
    aligned=stage/'aligned.apk'
    run([tools/'zipalign','-P','16','-f','4',unsigned,aligned])
    keystore=a.keystore
    env=os.environ.copy()
    if keystore is None:
        keystore=cache/'development-signing.p12';env['JUDAS_DEVELOPMENT_PASSWORD']='android'
        if not keystore.exists():run([jdk['keytool'],'-genkeypair','-keystore',keystore,'-storepass:env','JUDAS_DEVELOPMENT_PASSWORD','-keypass:env','JUDAS_DEVELOPMENT_PASSWORD','-alias',a.key_alias,'-keyalg','RSA','-keysize','2048','-validity','3650','-dname','CN=Judas Development, O=Local Development, C=GB'],env=env)
        password='JUDAS_DEVELOPMENT_PASSWORD'
    else:
        password=a.password_env
        if not env.get(password):p.error('Signing password environment variable is missing')
    output=a.output.resolve();output.parent.mkdir(parents=True,exist_ok=True)
    signed=stage/'signed.apk'
    run([tools/'apksigner','sign','--ks',keystore,'--ks-key-alias',a.key_alias,'--ks-pass','env:'+password,'--out',signed,aligned],env=env)
    run([tools/'apksigner','verify','--verbose',signed]);run([tools/'zipalign','-c','-P','16','4',signed])
    permissions_dump=run([tools/'aapt2','dump','permissions',signed],stdout=subprocess.PIPE,text=True).stdout
    installed_permissions=check_apk_permissions(permissions_dump,declared)
    verified=verify_apk(signed,expected_identities=build_identities)
    check_system_stubs(verified, ndk)
    report={'schema':1,'kind':'judas-android-apk','application':{'id':a.id,'name':a.name,'versionCode':a.version_code,'versionName':a.version_name},'preset':a.preset,'engine':build_identities,'desktopTools':desktop_info,'abis':abis,'targetSdk':36,'minSdk':26,'ndk':NDK,'buildTools':BUILD_TOOLS,'jdk':jdk_version,'developmentSigning':a.keystore is None,'shadows':a.shadows,'orientation':a.orientation,'contentFiles':len(records),'contentBytes':sum(r['bytes'] for r in records),'native':{abi:{str(f.relative_to(b)):digest(f) for f in [b/'libmain.so',b/'_deps/judas_sdl-build/libSDL2.so']} for abi,b in native.items()},'shippedNative':verified['shippedNative']}
    report.update(scripting='native',generatedUnitSha256=unit_hash,linkMapSha256=link_hashes,
                  permissions=installed_permissions)
    report=publish_apk(signed,output,report)
    print(f'APK: {output}\nSHA256: {report["sha256"]}')
if __name__=='__main__':main()
