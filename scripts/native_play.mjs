// Linux authoring helper. Only the editor creates the private request directory
// and holds the cache lock until all of the resulting modules have been loaded.
import {execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {typeScriptPath} from './typescript_tooling.mjs';

const root=fileURLToPath(new URL('../',import.meta.url));
const digest=data=>createHash('sha256').update(data).digest('hex');
const hashFile=file=>digest(fs.readFileSync(file));
const imageStamp=(key,file)=>digest(key+hashFile(file));
const graphStamp=(graph,keys,warnings)=>digest(graph+JSON.stringify([keys,warnings]));
const keyPattern=/^[0-9a-f]{64}$/;
const limit=256*1024*1024;

function profile(request) {
    // Refuse to combine a running host with incompatible headers. Engine
    // rebuilds update this signature. No project controls include paths or flags.
    const actual=digest(request.inputs.map(file=>hashFile(path.join(root,file))).join(''));
    if (request.stamp!==actual)
        throw Error('Native Play compiler or ABI changed. Rebuild judas_editor and restart it.');
    const flags=[...request.flags,'-std=c++17','-O0','-g0','-fPIC','-shared','-fvisibility=hidden',
        '-fvisibility-inlines-hidden','-fno-fast-math','-ffp-contract=off','-I'+path.join(root,'src')];
    const tool=fs.realpathSync(request.compiler);
    const signature=digest(JSON.stringify([actual,process.version,hashFile(typeScriptPath()),
        tool,hashFile(tool),request.toolchain,flags]));
    return {flags,signature};
}

function validObject(cache,key) {
    if (!keyPattern.test(key)) return false;
    const file=path.join(cache,key+'.so');
    try {
        const stat=fs.lstatSync(file);
        return stat.isFile()&&stat.size>0&&stat.size<=limit&&stat.uid===process.getuid()&&
            (stat.mode&0o022)===0&&imageStamp(key,file)===fs.readFileSync(file+'.sha256','utf8');
    } catch { return false; }
}

function build(compiler,flags,source,output,asset) {
    try {
        execFileSync(compiler,[...flags,'-x','c++','-','-o',output],{cwd:root,input:source,
            stdio:['pipe','ignore','pipe'],maxBuffer:1024*1024,timeout:180000});
    } catch (error) {
        throw Error(asset.path+': C++ compilation failed\n'+(error.stderr?.toString().slice(0,8192)||error.message));
    }
}

async function prepare(stage) {
    const cache=path.dirname(stage), bytes=fs.readFileSync(path.join(stage,'request.json'));
    const request=JSON.parse(bytes), {assets}=request;
    if (request.installed) process.env.JUDAS_TYPESCRIPT=path.join(root,'parser/typescript.js');
    const {flags,signature}=profile(request);
    const graph=digest(signature+digest(bytes)), manifest=path.join(cache,graph+'.json');
    let keys, restoreWarnings=[];
    try {
        const recent=JSON.parse(fs.readFileSync(manifest,'utf8'));
        if (Array.isArray(recent.keys)&&recent.keys.length===assets.length&&
            Array.isArray(recent.restoreWarnings)&&recent.restoreWarnings.every(w=>typeof w==='string')&&
            recent.stamp===graphStamp(graph,recent.keys,recent.restoreWarnings)&&
            recent.keys.every(key=>typeof key==='string'&&validObject(cache,key))) {
            keys=recent.keys;
            restoreWarnings=recent.restoreWarnings;
        }
    } catch { /* A damaged or absent manifest is a cold graph. */ }
    let sources;
    if (!keys) {
        const {compilePlay}=await import('./native_objects.mjs');
        sources=compilePlay(assets,request.standaloneMod===true,restoreWarnings);
        keys=sources.map(source=>digest(signature+source));
    }
    const result={warm:!sources,built:[],reused:[],transient:[],restoreWarnings};
    let used=0;
    if (sources) {
        for (const name of fs.readdirSync(cache))
            if (/^[0-9a-f]{64}\.(so(\.sha256)?|json)$/.test(name))
                used+=fs.lstatSync(path.join(cache,name)).blocks*512;
    }
    for (const [i,key] of keys.entries()) {
        const object=path.join(cache,key+'.so'), dest=path.join(stage,i+'.so');
        const asset=assets[i];
        if (!sources||validObject(cache,key)) {
            fs.linkSync(object,dest);
            result.reused.push(asset.path);
            continue;
        }
        process.stdout.write('\nCompiling '+(i+1)+' of '+keys.length+'  '+asset.path);
        build(request.compiler,flags,sources[i],dest,asset);
        result.built.push(asset.path);
        const size=fs.statSync(dest).blocks*512+4096;
        // Keep the cache bounded without evicting anyone's evidence. A full
        // cache can still Play using just the current request's staging files.
        if (used+size>limit) {
            result.transient.push(asset.path);
            continue;
        }
        used+=size;
        fs.chmodSync(dest,0o500);
        fs.writeFileSync(dest+'.sha256',imageStamp(key,dest));
        fs.linkSync(dest,dest+'.publish');
        fs.renameSync(dest+'.publish',object);
        fs.renameSync(dest+'.sha256',object+'.sha256');
    }
    if (sources&&!result.transient.length) {
        const temp=path.join(stage,'graph.json');
        fs.writeFileSync(temp,JSON.stringify({stamp:graphStamp(graph,keys,restoreWarnings),keys,restoreWarnings}));
        if (used+fs.statSync(temp).blocks*512<=limit) fs.renameSync(temp,manifest);
    }
    fs.writeFileSync(path.join(stage,'result.json'),JSON.stringify(result));
}

try {
    process.umask(0o077);
    await prepare(path.resolve(process.argv[2]));
} catch (error) {
    console.log('\nFailed: '+error.message);
    process.exitCode=1;
}
