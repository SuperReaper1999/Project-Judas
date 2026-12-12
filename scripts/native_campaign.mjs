// Run from the repository root. Only engine-owned identifiers enter fixtures.
import fs from 'node:fs';
import path from 'node:path';
import {randomBytes} from 'node:crypto';
import {execFileSync} from 'node:child_process';
import {generate} from './native_bindings.mjs';

const read = file => fs.readFileSync(file,'utf8');
const [action, directory, ...players] = process.argv.slice(2);
if (action === '--all' && directory && players.length === 2) {
    const build = fs.realpathSync(players[0]);
    const launcher = fs.realpathSync(players[1]);
    const cache = read(build+'/CMakeCache.txt');
    if (!cache.split('\n').includes('CMAKE_HOME_DIRECTORY:INTERNAL='+process.cwd()) ||
        !/^JUDAS_NATIVE_JS:FILEPATH=$/m.test(cache) || /^JUDAS_NATIVE_PACKAGE:/m.test(cache))
        throw Error('Use an ordinary mixed build with no native package override');
    const output = path.resolve(directory);
    fs.mkdirSync(output);
    const run = (program,...args) => execFileSync(program,args,{stdio:'inherit'});
    const campaign = (...args) => run(process.execPath,process.argv[1],...args);
    campaign('--generate',output);
    const project = output+'/game/Delivery.judasproj';
    const mixed = output+'/mixed', native = output+'/native';
    for (const dir of [mixed,native]) {
        fs.mkdirSync(dir);
        fs.copyFileSync(launcher,dir+'/PlayVulkan.sh');
    }
    const make = (...targets) => run('cmake','--build',build,'--parallel','2','--target',...targets);
    const configure = (...options) => run('cmake','-S','.','-B',build,...options);
    make('judas','judas_export');
    run(build+'/judas_export',project,mixed+'/Impact',build+'/judas');
    run(process.execPath,'scripts/compile_judasjs.mjs',project,output+'/probe.cpp','--project',build+'/judas_export');
    try {
        configure('-DJUDAS_NATIVE_JS='+project,'-DJUDAS_NATIVE_PACKAGE='+native+'/Impact');
        make('judas_native_export');
        run('python3','projects/native_delivery/Tests/audit_link.py',build,native+'/Impact/judas');
        campaign('--verify',output,native+'/PlayVulkan.sh',mixed+'/PlayVulkan.sh');
    } finally {
        configure('-DJUDAS_NATIVE_JS=','-UJUDAS_NATIVE_PACKAGE');
        make('judas','judas_export');
    }
    process.exit(0);
}
if (!directory || !['--generate','--verify'].includes(action) ||
    players.length !== (action === '--verify' ? 2 : 0))
    throw Error('Use --all NEW_OUTPUT BUILD LAUNCHER, --generate OUTPUT or --verify OUTPUT NATIVE_LAUNCHER MIXED_LAUNCHER');
const output = path.resolve(directory);
const api = JSON.parse(read('docs/judasjs/api-inventory.json'));
const files = generate(api,read('docs/judas.d.ts'),read('src/scripting/modules/PhysicsBodies.cpp'));
for (const [name,source] of files) {
    if (read(name) === source) continue;
    if (action !== '--generate') throw Error('Stale '+name);
    fs.writeFileSync(name,source);
}
const {bodyCommands} = await import('./native_body_access.mjs');
const fixtures = [...bodyCommands,{name:'flow',target:'control flow and default data imports'}];
if (action === '--verify') {
    execFileSync('python3',['projects/native_delivery/Tests/prove_commands.py',output,...players,
        ...fixtures.map(c => c.name)],{stdio:'inherit'});
} else {
    const candidates = api.symbols.filter(s => /^Entity\.apply[A-Z]/.test(s.symbol)).map(s => {
        const command = bodyCommands.find(c => 'Entity.'+c.name === s.symbol);
        return command ?? {name:s.symbol.slice(7), skipped:'outside reviewed single-vector dispatch'};
    });
    const base = 'projects/native_delivery/';
    const game = output+'/game/';
    fs.mkdirSync(output,{recursive:true});
    fs.mkdirSync(game);
    fs.writeFileSync(output+'/discovery.json',JSON.stringify(candidates,null,2)+'\n');
    fs.mkdirSync(game+'Assets');
    fs.mkdirSync(game+'Scenes');
    fs.writeFileSync(game+'Delivery.judasproj',read(base+'Delivery.judasproj')
        .replace(/save-identity ".*"/,'save-identity "'+randomBytes(32).toString('hex')+'"'));
    const scene = read(base+'Scenes/Delivery.judas');
    const parcel = scene.match(/object 4003 "Parcel"[\s\S]*?(?=  scripts )/)[0];
    let text = scene.split('\nend\n')[0]+'\nend\n';
    function script(name,source) {
        const key = randomBytes(16).toString('hex');
        const asset = 'Assets/'+name+'.js';
        fs.writeFileSync(game+asset,source);
        fs.writeFileSync(game+asset+'.judasmeta',`JudasAssetMeta 1
id "${key}"
type script
source "${asset}"
`);
        return key;
    }
    for (const [name,file] of Object.entries({
        calibration:'developer_lab/Assets/scripts/calibration.js',
        citizen:'ai_workshop/Assets/citizen.ai.js', guard:'ai_workshop/Assets/guard.ai.js',
        resident:'willow_town/Assets/citizen.ai.js', layout:'willow_town/Assets/layout.js',
        geography:'terrain_v2_planet_workshop/Assets/scripts/geography.js'
    })) script(name,read('projects/'+file));
    for (const [i,{name,target}] of fixtures.entries()) {
        const key = script(name,name === 'flow' ? read(base+'Tests/flow.js') : `export default class {
    constructor({entity}) {
        this.entity = entity;
        this.state = {ticks:0};
    }
    fixedUpdate(dt) {
        this.state.ticks += 1;
        const value = this.state.ticks < 10 ? 100 : -50;
        this.entity.${name}({x:value,y:0,z:value});
    }
}
`);
        text += '\n'+parcel.replace('4003 "Parcel"',(4003+i)+' "'+name+'"')+`  scripts 1
  script.0.id 1
  script.0.asset "${key}"
  script.0.enabled true
  script.0.properties "{}"
  position ${i*20} 0 0
  rotation 1 0 0 0
  scale 1 1 1
end
`;
        console.log(name,'->',target);
    }
    fs.writeFileSync(game+'Scenes/Delivery.judas',text);
}
