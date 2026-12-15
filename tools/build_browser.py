#!/usr/bin/env python3
"""Experimental native-WASM game export. Explicit per-invocation opt-in required."""
import argparse
import ast
import hashlib
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[1]

def run(command,**kwargs):
    print('+',subprocess.list2cmdline(list(map(str,command))),flush=True)
    subprocess.run(list(map(str,command)),check=True,**kwargs)

def probe(path):
    return json.loads(subprocess.check_output([str(path),'--build-info-json'],text=True,timeout=10))

def parse_args(argv=None):
    p=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    p.add_argument('-ExpBrowserSupport',choices=['0','1'],default='0')
    p.add_argument('--project',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True)
    p.add_argument('--emsdk',type=Path,default=Path(os.environ.get('EMSDK',ROOT/'.cache/browser-sdk/emsdk')))
    p.add_argument('--build',type=Path,default=ROOT/'.cache/browser-build')
    p.add_argument('--exporter',type=Path,default=ROOT/'build/judas_export')
    p.add_argument('--desktop-runtime',type=Path,default=ROOT/'build/judas')
    p.add_argument('--native-js',action='store_true',default=True,help='Compatibility flag. JudasJS is always compiled to C++.')
    p.add_argument('--icu-host',type=Path)
    p.add_argument('--prepare-native',action='store_true',help='Refresh matching tools in their existing native Release build before exporting; --check only validates this setup')
    p.add_argument('--check',action='store_true',help='Report prerequisites as JSON without compiling, downloading or creating output/cache directories')
    p.add_argument('--jobs',type=int,choices=range(1,9),default=2)
    words=list(sys.argv[1:] if argv is None else argv)
    # Match the editor's documented separated spelling, while refusing duplicate
    # switches rather than letting argparse's last value silently win.
    if sum(word=='-ExpBrowserSupport' or word.startswith('-ExpBrowserSupport=') for word in words)>1:
        p.error('Specify -ExpBrowserSupport once')
    for i in range(len(words)-2):
        if words[i:i+2]==['-ExpBrowserSupport','=']:
            words[i:i+3]=['-ExpBrowserSupport='+words[i+2]]
            break
    a=p.parse_args(words)
    exact=any(word=='-ExpBrowserSupport=1' or (word=='-ExpBrowserSupport' and i+1<len(words) and words[i+1]=='1') for i,word in enumerate(words))
    if a.ExpBrowserSupport=='1' and not exact:p.error('Spell the explicit opt-in -ExpBrowserSupport=1 in full')
    if a.ExpBrowserSupport!='1':p.error('Browser export is hidden/disabled; explicitly pass -ExpBrowserSupport=1 to opt in')
    if sys.platform!='linux':p.error('The initial experimental browser compiler workflow requires a Linux host')
    return a

def require_supported_project(project_text):
    if project_text.lstrip().startswith('{'):
        document=json.loads(project_text)
        if not isinstance(document,dict) or not isinstance(document.get('data'),dict):
            raise ValueError('Expected a named project data object')
        policy=document['data']
        unsupported=policy.get('advancedFluidDynamics',False)
    else:
        import shlex
        fields={line[0]:line[1:] for raw in project_text.splitlines() if (line:=shlex.split(raw))}
        unsupported=fields.get('advanced-fluid-dynamics',['false'])!=['false']
    if unsupported:
        raise ValueError('Browser projects require Advanced Fluid Dynamics disabled')

def copy_browser_licenses(sdk,output):
    destination=output/'licenses'
    destination.mkdir()
    shutil.copy2(ROOT/'LICENSE',destination/'Judas-LICENSE.txt')
    shutil.copy2(ROOT/'third_party/RUNTIME_NOTICES.txt',destination/'ENGINE_NOTICES.txt')
    for name in ['SDL-LICENSE.txt','GLM-COPYING.txt']:
        shutil.copy2(ROOT/'third_party/android'/name,destination/name)
    runtime={
        'emscripten-LICENSE.txt':'LICENSE',
        'musl-COPYRIGHT.txt':'system/lib/libc/musl/COPYRIGHT',
        'compiler-rt-LICENSE.txt':'system/lib/compiler-rt/LICENSE.TXT',
        'libcxx-LICENSE.txt':'system/lib/libcxx/LICENSE.TXT',
        'libcxxabi-LICENSE.txt':'system/lib/libcxxabi/LICENSE.TXT',
        'libunwind-LICENSE.txt':'system/lib/libunwind/LICENSE.TXT',
    }
    for name,relative in runtime.items():
        if not (sdk/relative).is_file():
            raise ValueError('Emscripten runtime redistribution notice missing: '+relative)
        shutil.copy2(sdk/relative,destination/name)




def resolve_node(emsdk):
    """Use the activated SDK's Node without depending on a terminal PATH.

    Read only literal NODE_JS configuration; never execute the configuration
    just to discover a command. Keep optional Node flags as separate arguments.
    """
    config=emsdk.resolve()/'.emscripten'
    if config.is_file():
        try:document=ast.parse(config.read_text(encoding='utf-8'))
        except SyntaxError as error:
            raise ValueError('Invalid Emscripten configuration; reactivate its SDK') from error
        for statement in document.body:
            if not isinstance(statement,ast.Assign) or not any(isinstance(target,ast.Name) and target.id=='NODE_JS' for target in statement.targets):
                continue
            try:value=ast.literal_eval(statement.value)
            except (ValueError,TypeError):
                raise ValueError('Cannot read the SDK Node command; reactivate Emscripten 6.0.13')
            command=[value] if isinstance(value,str) else value
            if not isinstance(command,list) or not command or not all(isinstance(word,str) and word for word in command):
                raise ValueError('Invalid NODE_JS in the Emscripten configuration')
            executable=command[0].replace('$CFGDIR',str(config.parent))
            if not Path(executable).is_absolute():executable=shutil.which(executable)
            if not executable or not Path(executable).is_file() or not os.access(executable,os.X_OK):
                raise ValueError('Emscripten has a missing/unusable Node executable; reactivate its SDK')
            return [str(executable),*command[1:]]
    system=shutil.which('node')
    if system:return [system]
    raise ValueError('No Node executable found in the activated Emscripten SDK or PATH')

def validate_native_build(a):
    """Only refresh an existing, same-source native Release cache, never a guess."""
    root=a.exporter.resolve().parent
    if a.desktop_runtime.resolve()!=root/'judas' or a.exporter.resolve()!=root/'judas_export':
        raise ValueError('Choose judas and judas_export from the same native build folder')
    file=root/'CMakeCache.txt'
    if not file.is_file():
        raise ValueError('The selected tools need an existing native Release build; see the browser setup guide')
    fields={}
    for line in file.read_text(encoding='utf-8').splitlines():
        if '=' in line and ':' in line and not line.startswith(('//','#')):
            key,value=line.split('=',1);fields[key.split(':',1)[0]]=value
    if Path(fields.get('CMAKE_HOME_DIRECTORY','')).resolve()!=ROOT:
        raise ValueError('Build tools belong to a different source folder; they will not be modified')
    if (fields.get('CMAKE_BUILD_TYPE')!='Release' or fields.get('CMAKE_TOOLCHAIN_FILE')
            or fields.get('CMAKE_SYSTEM_NAME','Linux')!='Linux'
            or fields.get('CMAKE_CROSSCOMPILING','FALSE').upper() in ('TRUE','ON','1')):
        raise ValueError('Automatic preparation requires a native Release cache, not a Debug or cross-platform build')
    return str(root)


def prepare_native(a,environment):
    root=Path(validate_native_build(a))
    lock=root/'.browser-native.lock'
    try:fd=os.open(lock,os.O_CREAT|os.O_EXCL|os.O_WRONLY,0o600)
    except FileExistsError:raise ValueError('Game build tools are in use; inspect the recorded PID before removing a stale lock')
    try:
        os.write(fd,str(os.getpid()).encode())
        print('Preparing game build tools...',flush=True)
        # Preserve the existing cache/channel. Never rebuild or replace the editor.
        run(['cmake','-S',ROOT,'-B',root],env=environment)
        run(['cmake','--build',root,'--target','judas','judas_export','--parallel',a.jobs],env=environment)
    finally:
        os.close(fd)
        lock.unlink(missing_ok=True)

def check_compiler(node):
    # Use the emitter's actual resolution rules, including JUDAS_TYPESCRIPT.
    tooling=(ROOT/'scripts/typescript_tooling.mjs').as_uri()
    program=f'import {{typeScriptPath}} from {json.dumps(tooling)}; console.log(typeScriptPath())'
    probe=subprocess.run([*node,'--input-type=module','--eval',program],
                         capture_output=True,text=True,timeout=10)
    if probe.returncode or not probe.stdout.strip():
        raise ValueError('JudasJS needs TypeScript. Run npm ci --prefix tools/verification or set JUDAS_TYPESCRIPT to the compiler module.')
    return probe.stdout.strip()


def preflight(a):
    """Read-only checks. CMake remains authoritative for final source fingerprints."""
    checks=[]
    def check(name, action):
        try:
            detail=action()
            checks.append({'name':name,'ok':True,'detail':str(detail or 'Ready')})
        except (OSError,ValueError,subprocess.SubprocessError) as error:
            checks.append({'name':name,'ok':False,'detail':str(error)})
    def need(condition, message):
        if not condition:raise ValueError(message)
    def project():
        need(a.project.is_file(),'Choose an existing .judasproj file')
        require_supported_project(a.project.read_text(encoding='utf-8'))
        return 'Saved project policy is browser-compatible; asset closure is validated during export'
    def output():
        need(not a.output.exists() and not a.output.is_symlink(),'Choose a fresh output directory; existing content is never replaced')
        destination=a.output.resolve();project_root=a.project.resolve().parent
        need(destination!=project_root and project_root not in destination.parents,'Output must be outside the project')
        need(destination!=a.build.resolve() and a.build.resolve() not in destination.parents and destination not in a.build.resolve().parents,'Output and build cache must be separate')
        return str(destination)
    sdk=a.emsdk.resolve()/'upstream/emscripten'
    def toolchain():
        need((sdk/'emcmake').is_file() and (sdk/'emcc').is_file() and (a.emsdk/'.emscripten').is_file(),'Install and activate Emscripten SDK 6.0.13; select the emsdk root')
        version=json.loads((sdk/'emscripten-version.txt').read_text(encoding='utf-8'))
        need(version=='6.0.13','This experimental pipeline is qualified with Emscripten 6.0.13, not '+str(version))
        return 'Emscripten '+version+' (no SDK installation/download performed)'
    check('Saved project',project);check('Output folder',output);check('Emscripten SDK',toolchain)
    check('Node runtime',lambda:' '.join(resolve_node(a.emsdk)))
    check('JudasJS compiler',lambda:check_compiler(resolve_node(a.emsdk)))
    for name in ['cmake','make']:
        check(name,lambda name=name:shutil.which(name) or (_ for _ in ()).throw(ValueError('Install '+name+' and put it on PATH')))
    if a.prepare_native:
        check('Game build tools',lambda:validate_native_build(a))
    else:
        identities={}
        for name,path in [('Native exporter',a.exporter),('Native runtime',a.desktop_runtime)]:
            def identity(name=name,path=path):
                need(path.is_file(),'Choose the matching Release '+name.lower()+' executable')
                value=probe(path.resolve())
                need(isinstance(value,dict) and all(value.get(f) for f in ['version','source_revision','source_fingerprint','source_untracked_fingerprint','channel']),'Tool returned incomplete build provenance')
                need(value.get('configuration')=='Release','Build the native tools in Release configuration')
                identities[name]=value
                return value.get('build_id',value['source_revision'])
            check(name,identity)
        if len(identities)==2:
            def matched():
                fields=['version','source_revision','source_fingerprint','source_untracked_fingerprint','channel']
                need(all(identities['Native exporter'][f]==identities['Native runtime'][f] for f in fields),'Exporter/runtime identities differ; rebuild both from this checkout')
                return 'Native tools agree; exact current-source fingerprints are checked by CMake before compilation'
            check('Tool identity',matched)
    if a.icu_host:
        check('Native ICU tools',lambda:need((a.icu_host/'config/icucross.mk').is_file(),'Choose the native ICU build containing config/icucross.mk'))
    return {'schema':1,'kind':'judas-browser-preflight','ready':all(c['ok'] for c in checks),'checks':checks}

def prepare_scripts(a,package,node,environment):
    # Use the frozen content snapshot, even if the author edits during linking.
    run([a.exporter,'--stage-content',a.project,package,a.desktop_runtime])
    unit=a.build/'JudasBrowserProject.cpp'
    run([*node,ROOT/'scripts/native_objects.mjs',package/'game.judasproj',unit,a.exporter],env=environment)
    return unit

def main(argv=None):
    a=parse_args(argv)
    if a.check:
        report=preflight(a)
        print(json.dumps(report,indent=2))
        return 0 if report["ready"] else 2
    if a.output.is_symlink():raise ValueError('Browser output must not be a symlink')
    for name in ['project','output','emsdk','build','exporter','desktop_runtime']:
        setattr(a,name,getattr(a,name).resolve())
    if not a.project.is_file():raise ValueError('Project file does not exist')
    if a.output.exists():raise ValueError('Browser output must be a fresh directory; existing projects/packages are never replaced')
    if a.output==a.project.parent or a.project.parent in a.output.parents:
        raise ValueError('Browser output must be outside the project')
    sdk=a.emsdk/'upstream/emscripten'
    emcmake=sdk/'emcmake'
    if not emcmake.is_file():raise ValueError('Install/activate the documented Emscripten SDK; --emsdk must name its root')
    environment=dict(os.environ,EM_CONFIG=str(a.emsdk/'.emscripten'))
    node=resolve_node(a.emsdk)
    environment['PATH']=str(sdk)+os.pathsep+str(Path(node[0]).parent)+os.pathsep+environment.get('PATH','')
    report=preflight(a)
    if not report['ready']:
        raise ValueError('Setup needs attention:\n'+'\n'.join(c['name']+': '+c['detail'] for c in report['checks'] if not c['ok']))
    if a.prepare_native:prepare_native(a,environment)
    native={name:probe(path) for name,path in [('exporter',a.exporter),('runtime',a.desktop_runtime)]}
    identity_fields=['version','source_revision','source_fingerprint','source_untracked_fingerprint','channel']
    if any(native['exporter'].get(f)!=native['runtime'].get(f) for f in identity_fields):
        raise ValueError('Native exporter and runtime identities differ; rebuild both from this source')
    a.build.mkdir(parents=True,exist_ok=True)
    lock=a.build/'.browser-export.lock'
    try:fd=os.open(lock,os.O_CREAT|os.O_EXCL|os.O_WRONLY,0o600)
    except FileExistsError:raise ValueError('Browser build is in use; inspect the recorded PID before removing a stale lock')
    os.write(fd,str(os.getpid()).encode());os.close(fd)
    stage=None
    try:
        stage=Path(tempfile.mkdtemp(prefix='export-',dir=a.build))
        # Keep large compiler temporaries on the selected build filesystem, not
        # a small RAM-backed /tmp. Each invocation owns its own temporary folder.
        temporary=stage/'temporary';temporary.mkdir()
        environment['TMPDIR']=str(temporary)
        project_text=a.project.read_text(encoding='utf-8')
        require_supported_project(project_text)
        command=[emcmake,'cmake','-S',ROOT,'-B',a.build,'-DCMAKE_BUILD_TYPE=Release','-DJUDAS_BUILD_CHANNEL='+native['runtime']['channel']]
        package=stage/'native-content'
        unit=prepare_scripts(a,package,node,environment)
        unit_hash=hashlib.sha256(unit.read_bytes()).hexdigest()
        command.append('-DJUDAS_BROWSER_NATIVE_UNIT:FILEPATH='+str(unit))
        if a.icu_host:command+=['-DJUDAS_BROWSER_ICU_HOST_TOOLS='+str(a.icu_host.resolve())]
        run(command,env=environment)
        planned=json.loads((a.build/'judas-build-info-Release.json').read_text(encoding='utf-8'))
        if any(planned.get(f)!=native['runtime'].get(f) for f in identity_fields):
            raise ValueError('Current source and native tools differ; rebuild matching native tools before browser compilation')
        run(['cmake','--build',a.build,'--target','judas_browser','--parallel',a.jobs],env=environment)
        # Query the actual compiled WASM, not just its CMake sidecar. This main
        # path exits before any canvas or game initialization, and runs in Node.
        wasm=json.loads(subprocess.check_output([*node,str(a.build/'judas_browser.js'),'--build-info-json'],text=True,env=environment))
        run(command,env=environment)
        current=json.loads((a.build/'judas-build-info-Release.json').read_text(encoding='utf-8'))
        if any(wasm.get(f)!=current.get(f) for f in identity_fields):
            raise ValueError('Source changed during browser compilation; refusing a mixed-source package')
        if any(wasm.get(f)!=native['runtime'].get(f) for f in identity_fields):
            raise ValueError('Browser engine and native tools differ in source/version/channel; rebuild matching native tools before export')
        for name,path in [('exporter',a.exporter),('runtime',a.desktop_runtime)]:
            if probe(path)!=native[name]:raise ValueError('Native tools changed during browser compilation')
        from native_player import audit_native_link
        link_hash=audit_native_link(a.build/'browser-native-player.map',unit,unit_hash)
        content=stage/'content';content.mkdir()
        ignored={'judas','judas.exe','judas-runtime.txt','BUILD_PROVENANCE.json','BUILD_INFO.json'}
        for path in sorted(package.rglob('*')):
            if not path.is_file():continue
            rel=path.relative_to(package)
            if rel.parts[0] in ignored:continue
            if len(rel.parts)==1 and (path.suffix in ('.so','.dll','.exe') or '.so.' in path.name):continue
            target=content/rel;target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(path,target)
        output=stage/'web';output.mkdir()
        for path in a.build.glob('judas_browser.*'):
            if path.suffix in ('.js','.wasm'):shutil.copy2(path,output/path.name)
        shutil.copy2(a.build/'judas_browser.html',output/'index.html')
        run([sys.executable,sdk/'tools/file_packager.py',output/'game.data','--preload',str(content)+'@/game','--js-output='+str(output/'game.data.js')],env=environment)
        marker=(content/'judas-package.txt')
        if not marker.exists():
            # Use the public launch marker name declared by the engine, not a
            # guessed save identity from project-directory paths.
            markers=[p for p in content.iterdir() if p.is_file() and p.read_bytes().startswith(b'JudasPackage 1\n')]
            if len(markers)!=1:raise ValueError('Exported content has no unique public game launch marker')
            marker=markers[0]
        import shlex
        launch=shlex.split(marker.read_text(encoding='utf-8'))
        save_id=launch[launch.index('save-id')+1]
        (output/'game-config.js').write_text('const JUDAS_GAME='+json.dumps({'saveIdentity':save_id,'controls':'Click the canvas to focus. Use your game controls; reload this page to restart.'},ensure_ascii=True)+';\n',encoding='utf-8')
        copy_browser_licenses(sdk,output)
        # Preserve the native export's exact redistribution inventory in a
        # readable web directory as well as the virtual game filesystem.
        if (content/'engine/licenses').is_dir():
            shutil.copytree(content/'engine/licenses',output/'engine/licenses')
        shutil.copy2(ROOT/'tools/serve_browser.py',output/'serve.py')
        shutil.copy2(ROOT/'tools/browser_package.py',output/'browser_package.py')
        (output/'README.txt').write_text(
            'Judas experimental browser game. Requires WebGL2, SharedArrayBuffer, IndexedDB and Web Locks.\n'
            'Serve on HTTP localhost or HTTPS with COOP same-origin and COEP require-corp.\n'
            'Preview: python3 serve.py --port 8080 (or --port 0 for a free port). Requires Python 3.\n'
            'Verify without starting a server: python3 serve.py --verify-only.\n'
            'Do not open index.html via file://. Keep every file/directory together.\n'
            'The preview handles optional gzip sidecars and validates cached files on repeat visits.\n'
            'Other hosts must negotiate Content-Encoding: gzip with the original MIME type and Vary: Accept-Encoding.\n'
            'Original files remain available when gzip is not supported. Compression does not reduce runtime RAM.\n'
            'This is not universal browser/device qualification. Saves belong to this origin/profile.\n'
            'Engine and web runtime redistribution notices: licenses/; exported game/font notices: engine/licenses/.\n'
            'This WASM build statically links pinned SDL2/GLM. Native-platform remarks in ENGINE_NOTICES describe native packages.\n',encoding='utf-8')
        from browser_package import compress_payloads
        encodings = compress_payloads(output)
        receipt={'schema':1,'kind':'judas-browser-experimental','engine':wasm,'nativeTools':native,'experimentalOptIn':True,'requires':['WebAssembly','WebGL2','cross-origin isolation','SharedArrayBuffer','IndexedDB','Web Locks'],'hosting':'HTTP localhost or HTTPS with COOP same-origin and COEP require-corp','encodings':encodings,'files':{p.relative_to(output).as_posix():hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(output.rglob('*')) if p.is_file()}}
        receipt.update(scripting='native',generatedUnitSha256=unit_hash,linkMapSha256=link_hash)
        (output/'BROWSER_BUILD.json').write_text(json.dumps(receipt,indent=2)+'\n',encoding='utf-8')
        from browser_package import verify_package
        verify_package(output)
        a.output.parent.mkdir(parents=True,exist_ok=True)
        if a.output.exists():raise ValueError('Output appeared during build; refusing replacement')
        shutil.copytree(output,a.output)
        print('Experimental browser package:',a.output)
        print('Serve with: python3 tools/serve_browser.py',a.output)
    finally:
        if stage is not None:shutil.rmtree(stage,ignore_errors=True)
        lock.unlink(missing_ok=True)

if __name__=='__main__':
    def interrupted(_signal, _frame):raise KeyboardInterrupt
    signal.signal(signal.SIGTERM, interrupted)
    try:sys.exit(main() or 0)
    except KeyboardInterrupt:
        print("Browser export cancelled; staging and logs retained",file=sys.stderr);sys.exit(130)
    except (OSError,ValueError,subprocess.SubprocessError) as error:
        print('Browser export failed:',error,file=sys.stderr);sys.exit(1)
