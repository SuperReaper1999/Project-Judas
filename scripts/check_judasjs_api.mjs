#!/usr/bin/env node
// Developer-only AST/typing/drift verification. No engine/runtime dependencies.
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {loadTypeScript} from './typescript_tooling.mjs';
const args=process.argv.slice(2);
const option=n=>{const i=args.indexOf(n);return i<0?undefined:args[i+1];};
if(args.includes('--help')){
 console.log('Usage: node scripts/check_judasjs_api.mjs [--typescript MODULE] [--runtime SURFACE.json] [--write-inventory]\nOptional checker: npm ci --prefix tools/verification (no runtime dependency).');
 process.exit(0);
}
const ts=loadTypeScript(option('--typescript'));
const root=path.resolve(path.dirname(fileURLToPath(import.meta.url)),'..');
const cataloguePath='src/scripting/Modules.json';
const catalogue=JSON.parse(fs.readFileSync(path.join(root,cataloguePath),'utf8'));
if(catalogue.schema!==1||!Array.isArray(catalogue.modules)||!Array.isArray(catalogue.libraries)||!Array.isArray(catalogue.valueSources))throw Error('Invalid scripting module catalogue');
const safeSource=file=>{
 if(typeof file!=='string'||path.isAbsolute(file)||file.split(/[\\/]/).includes('..'))throw Error('Unsafe scripting source '+file);
 return fs.readFileSync(path.join(root,file),'utf8');
};
const sourceFiles=[...new Set([...catalogue.modules.map(m=>m.source),...catalogue.valueSources])];
const nativeSources=new Map(sourceFiles.map(file=>[file,safeSource(file)]));
const nativeSource=[...nativeSources.values()].join('\n');
const library=catalogue.libraries.map(part=>{
 const source=safeSource(part.source);
 const raw=[...source.matchAll(/R"JS\(([\s\S]*?)\)JS"/g)];
 if(raw.length!==1)throw Error('Each scripting library part must contain one raw JS string: '+part.source);
 return raw[0][1];
}).join('');
if(!library)throw Error('No registered public library parts');
const parse=(name,text,kind)=>ts.createSourceFile(name,text,ts.ScriptTarget.ES2020,true,kind);
const rt=parse('judas-runtime.js',library,ts.ScriptKind.JS);
const dtsPath=path.join(root,'docs/judas.d.ts');
const decl=parse(dtsPath,fs.readFileSync(dtsPath,'utf8'),ts.ScriptKind.TS);
const runtime=new Map(),types=new Map();
const name=n=>n?.text??n?.getText();
// Compare callable boundaries as well as member names. This detects a wrapper
// dropping/adding forwarded arguments; native value validation still needs tests.
const signature = (node, map) => {
 if (node && (ts.isVariableDeclaration(node) || ts.isPropertyAssignment(node))) node = node.initializer;
 if (node && ts.isShorthandPropertyAssignment(node)) return map.get(name(node.name))?.signatures?.[0];
 if (node?.type && ts.isTypeQueryNode(node.type)) return map.get(name(node.type.exprName))?.signatures?.[0];
 if (!node?.parameters) return null;
 return {
  minimum: node.parameters.filter(p => !p.initializer && !p.questionToken && !p.dotDotDotToken).length,
  maximum: node.parameters.some(p => p.dotDotDotToken) ? null : node.parameters.length
 };
};
const insert=(map,key,kind,ops=[],loc=null)=>{
 const v=map.get(key)||{symbol:key,kinds:[],native:[],line:loc?loc.getSourceFile().getLineAndCharacterOfPosition(loc.getStart()).line+1:0};
 if(!v.kinds.includes(kind))v.kinds.push(kind);
 v.native=[...new Set([...v.native,...ops])].sort();
 if (kind === 'call' || kind === 'function') {
  const current = signature(loc, map);
  if (current) {
   v.signatures ??= [];
   if (!v.signatures.some(s => s.minimum === current.minimum && s.maximum === current.maximum)) v.signatures.push(current);
  }
 }
 map.set(key,v);
};
const ops=n=>[...n.getText().matchAll(/call\(['"]([^'"]+)['"]/g)].map(m=>m[1]);
function runtimeMembers(parent,members){for(const m of members){
 if(m.name&&ts.isPrivateIdentifier(m.name))continue;
 let key=name(m.name);
 if(ts.isConstructorDeclaration(m)){
  insert(runtime,parent+'.constructor','call',ops(m),m);
  const visit=n=>{if(ts.isBinaryExpression(n)&&n.operatorToken.kind===ts.SyntaxKind.EqualsToken&&ts.isPropertyAccessExpression(n.left)&&n.left.expression.kind===ts.SyntaxKind.ThisKeyword&&!ts.isPrivateIdentifier(n.left.name))insert(runtime,parent+'.'+n.left.name.text,'field',[],n);ts.forEachChild(n,visit);};visit(m);continue;
 }
 if(!key)throw Error('Unknown runtime member');
 insert(runtime,parent+'.'+key,ts.isGetAccessor(m)?'get':ts.isSetAccessor(m)?'set':(ts.isMethodDeclaration(m)||(ts.isPropertyAssignment(m)&&ts.isArrowFunction(m.initializer))||ts.isShorthandPropertyAssignment(m))?'call':'field',ops(m),m);
}}
for(const n of rt.statements){
 if(ts.isExpressionStatement(n)&&ts.isCallExpression(n.expression)&&ts.isIdentifier(n.expression.expression)){
  const extension=n.expression.expression.text;
  if(extension==='extendEntity'||extension==='extendWorld'){
   const members=n.expression.arguments[0];
   if(!members||!ts.isObjectLiteralExpression(members))throw Error('Binding extension requires an explicit member object');
   runtimeMembers(extension==='extendEntity'?'Entity':'world',members.properties);
   continue;
  }
 }
 if(!n.modifiers?.some(m=>m.kind===ts.SyntaxKind.ExportKeyword))continue;
 if(ts.isClassDeclaration(n)){insert(runtime,name(n.name),'class',[],n);runtimeMembers(name(n.name),n.members);}
 else if(ts.isVariableStatement(n))for(const d of n.declarationList.declarations){
 const k=name(d.name);if(ts.isObjectLiteralExpression(d.initializer)){insert(runtime,k,'namespace',[],d);runtimeMembers(k,d.initializer.properties);}
 else {insert(runtime,k,'function',ops(d),d);}
 }else throw Error('New export form needs inventory extractor review');
}
function declarations(nodes){for(const n of nodes){
 if(ts.isModuleDeclaration(n)&&n.body&&ts.isModuleBlock(n.body)){declarations(n.body.statements);continue;}
 if(ts.isClassDeclaration(n)){const parent=name(n.name);insert(types,parent,'class',[],n);
 for(const m of n.members){const key=ts.isConstructorDeclaration(m)?'constructor':name(m.name);let kind;
 if(ts.isConstructorDeclaration(m)||ts.isMethodDeclaration(m))kind='call';else if(ts.isGetAccessor(m))kind='get';else if(ts.isSetAccessor(m))kind='set';else if(ts.isPropertyDeclaration(m))kind=m.modifiers?.some(x=>x.kind===ts.SyntaxKind.ReadonlyKeyword)?'get':'field';else throw Error('Unhandled declaration');insert(types,parent+'.'+key,kind,[],m);}}
 else if(ts.isFunctionDeclaration(n))insert(types,name(n.name),'function',[],n);
 else if(ts.isVariableStatement(n))for(const d of n.declarationList.declarations){const parent=name(d.name);if(!ts.isTypeLiteralNode(d.type))throw Error('Namespace needs explicit type literal: '+parent);insert(types,parent,'namespace',[],d);for(const m of d.type.members)insert(types,parent+'.'+name(m.name),(ts.isMethodSignature(m)||ts.isTypeQueryNode(m.type))?'call':m.modifiers?.some(x=>x.kind===ts.SyntaxKind.ReadonlyKeyword)?'get':'field',[],m);}
}}
// Ambient functions live on the native global, outside the judas module.
// Match them against the separate compiled standard-library reflection test.
const globals=JSON.parse(fs.readFileSync(path.join(root,'tests/compiled_language/standard_library.json'),'utf8'));
declarations(decl.statements.filter(n=>{
 if(ts.isModuleDeclaration(n)&&name(n.name)==='queueAsyncTask'){
  for(const member of n.body.statements){
   const label=name(member.name), call=signature(member);
   if(!ts.isFunctionDeclaration(member)||!globals.some(([id,kind,,fn,arity])=>
      id==='queueAsyncTask.'+label&&kind==='function'&&fn===label&&arity===call.minimum&&arity===call.maximum))
    throw Error('Unknown or mismatched queueAsyncTask member: '+label);
  }
  return false;
 }
 if(!ts.isFunctionDeclaration(n))return true;
 const key=name(n.name), call=signature(n);
 if(key==='eval'||!globals.some(([id,kind,,label,arity])=>id===key&&kind==='function'&&label===key&&
    arity===call.minimum&&arity===call.maximum))throw Error('Unknown or mismatched ambient function: '+key);
 return false;
}));
const pages={microphone:'input.md',photo:'input.md',documents:'input.md',notifications:'input.md',permissions:'input.md',gps:'input.md',AISenses:'ai.md',AITargetReservations:'ai.md',UtilityAgent:'ai.md',scripts:'scripting-diagnostics.md',NetworkEntity:'network.md',network:'network.md',Terrain:'terrain.md',LocalPlayer:'local-multiplayer.md',PlayerInput:'local-multiplayer.md',players:'local-multiplayer.md',Weather:'weather.md',weather:'weather.md',mods:'mods.md',signals:'signals.md',Fracture:'fracture.md',Deformable:'deformables.md',saves:'saves.md',settings:'settings.md',audio:'audio.md',localization:"localization.md",Material:"materials.md",profiler:"profiling.md",LiquidVolume:'liquid.md',liquid:'liquid.md',NavigationAgent:'navigation.md',navigation:'navigation.md',Entity:'entities.md',entity:'entities.md',world:'entities.md',EntityGravity:'physics.md',Character:'character.md',Wheel:'wheels.md',Powertrain:'powertrains.md',Ragdoll:'animation-ragdolls.md',Animation:'animation-ragdolls.md',Joint:'physics.md',physics:'physics.md',scenes:'scenes-state.md',session:'scenes-state.md',input:'input.md',time:'input.md',console:'input.md',WorldMap:'ui.md',UIElement:'ui.md',UIDocument:'ui.md',ui:'ui.md'};
// Component accessors and cross-cutting world operations belong at the page
// documenting their actual contract, rather than all pointing to Entity's index.
const referenceOverrides = {
 'Entity.burst':'effects-camera.md', 'Entity.particles':'effects-camera.md',
 'Entity.setParticles':'effects-camera.md', 'Entity.particleStats':'effects-camera.md',
 'Entity.takeParticleImpacts':'effects-camera.md', 'Entity.controlParticles':'effects-camera.md',
 'Entity.setTile': 'tilemaps-2d.md',
 'Entity.setNavigationObstacle': 'navigation.md', 'Entity.setNavigationLink': 'navigation.md',
 'Entity.animation': 'animation-ragdolls.md', 'Entity.ragdoll': 'animation-ragdolls.md',
 'Entity.character': 'character.md', 'Entity.deformable': 'deformables.md',
 'Entity.fracture': 'fracture.md', 'Entity.gravity': 'physics.md',
 'Entity.liquid': 'liquid.md', 'Entity.material': 'materials.md',
 'Entity.navigation': 'navigation.md', 'Entity.navigationLink': 'navigation.md',
 'Entity.navigationObstacle': 'navigation.md', 'Entity.setNavigationEnabled': 'navigation.md',
 'Entity.powertrain': 'powertrains.md', 'Entity.terrain': 'terrain.md', 'Entity.basicWater': 'effects-camera.md', 'Entity.setBasicWater': 'effects-camera.md',
 'Entity.createBasicWater': 'effects-camera.md', 'Entity.removeBasicWater': 'effects-camera.md',
 'Entity.weather': 'weather.md', 'Entity.wheel': 'wheels.md',
 'Entity.spriteAnimation':'sprite-animation.md', 'Entity.setSpriteAnimation':'sprite-animation.md', 'Entity.body2D':'physics-2d.md', 'physics.cast2D':'physics-2d.md', 'Entity.sprite':'sprites-2d.md', 'Entity.setSprite':'sprites-2d.md', 'world.unproject':'sprites-2d.md',
 'Entity.camera': 'effects-camera.md', 'Entity.setCameraTargetSize': 'effects-camera.md', 'Entity.setCameraPresentation': 'effects-camera.md', 'Entity.setCameraProjection': 'effects-camera.md',
 'world.lightExposure': 'lighting.md',
 'world.appearance': 'materials.md', 'world.setAppearance': 'materials.md',
 'world.resetAppearance': 'materials.md', 'world.setView': 'effects-camera.md',
 'world.clearView': 'effects-camera.md', 'world.viewRay': 'effects-camera.md',
 'world.fluidSample': 'effects-camera.md', 'world.project': 'effects-camera.md',
 'world.viewport': 'effects-camera.md', 'world.origin': 'planetary-terrain.md',
 'world.originState': 'planetary-terrain.md', 'world.toAbsolute': 'planetary-terrain.md',
 'world.toLocal': 'planetary-terrain.md', 'world.requestOrigin': 'planetary-terrain.md',
 'Entity.planetState': 'planetary-terrain.md', 'Entity.planetSample': 'planetary-terrain.md',
 'Entity.preparePlanetCollision': 'planetary-terrain.md', 'Entity.clearPlanetCollision': 'planetary-terrain.md'
};
function referencePage(symbol) {
 if (symbol.startsWith('GridWater') || symbol === 'Entity.gridWater' || symbol === 'world.gridWaterRegions') return 'water.md';
 if (symbol === 'engine' || symbol.startsWith('engine.')) return 'engine.md';
 if (referenceOverrides[symbol]) return referenceOverrides[symbol];
 if (symbol.startsWith('Entity.') && (symbol.includes('Audio') || symbol === 'Entity.audio')) return 'audio.md';
 if (symbol.startsWith('scenes.') && !['scenes.current', 'scenes.registered', 'scenes.load', 'scenes.reload'].includes(symbol)) return 'streaming.md';
 const page = pages[symbol.split('.')[0]];
 if (!page) throw Error('Missing reference owner: ' + symbol);
 return page;
}
const abilities=k=>k.includes('field')?['get','set']:k.slice().sort();
const symbols=[...runtime.keys()].sort();
const nativeOps=[...new Set([...library.matchAll(/call\(['"]([^'"]+)['"]/g)].map(m=>m[1]))].sort();
for(const op of nativeOps)if(!nativeSource.match(new RegExp('op\\s*(?:==|!=)\\s*"'+op+'"')))throw Error('Unimplemented native operation '+op);
// The compiled catalogue, rather than a matching implementation string alone,
// must register every operation forwarded by the public JavaScript facade.
function registeredOperations(modules, sources) {
 const registered = new Map();
 const registrations = new Set();
 for (const module of modules) {
  const registration = module.registration;
  if (!/^[A-Za-z_][A-Za-z_0-9]*$/.test(registration) || registrations.has(registration))
   throw Error('Invalid or duplicate module registration: ' + registration);
  registrations.add(registration);
  const source = sources.get(module.source);
  const definitions = [...source.matchAll(new RegExp('\\bvoid\\s+' + registration + '\\s*\\(\\s*BindingRegistry\\s*&\\s*(\\w+)\\s*\\)\\s*\\{', 'g'))];
  if (definitions.length !== 1) throw Error('Expected one module registration definition: ' + registration);
  const definition = definitions[0];
  const start = definition.index + definition[0].length - 1;
  // Skip quoted strings and comments while finding the registration body. This
  // intentionally accepts the small explicit Add-list form used by modules.
  const tokens = /\/\/[^\n]*|\/\*[\s\S]*?\*\/|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|[{}]/g;
  tokens.lastIndex = start;
  let depth = 0, end = -1;
  for (let token; (token = tokens.exec(source));) {
   if (token[0] === '{') ++depth;
   else if (token[0] === '}' && --depth === 0) { end = token.index; break; }
  }
  if (end < 0) throw Error('Unclosed module registration: ' + registration);
  const body = source.slice(start + 1, end).replace(/\/\/[^\n]*|\/\*[\s\S]*?\*\//g, '');
  const adds = [...body.matchAll(new RegExp('\\b' + definition[1] + '\\.Add\\s*\\(\\s*"([^"\\\\]+)"\\s*,\\s*\\{([^}]*)\\}', 'g'))];
  if (!adds.length) throw Error('Module must explicitly register its operations: ' + registration);
  for (const add of adds) {
   const list = add[2];
   if (!/^\s*(?:"[A-Za-z_][A-Za-z_0-9]*"\s*,\s*)*"[A-Za-z_][A-Za-z_0-9]*"\s*,?\s*$/.test(list))
    throw Error('Operation registration requires literal names: ' + registration);
   for (const [, operation] of list.matchAll(/"([A-Za-z_][A-Za-z_0-9]*)"/g)) {
    if (registered.has(operation)) throw Error('Duplicate registered operation: ' + operation);
    registered.set(operation, add[1]);
   }
  }
 }
 return registered;
}
const registeredOps = registeredOperations(catalogue.modules, nativeSources);
function checkRegistrations(registered) {
 for (const operation of nativeOps)
  if (!registered.has(operation)) throw Error('Unregistered native operation: ' + operation);
}
checkRegistrations(registeredOps);
const missingRegistration = new Map(registeredOps);
missingRegistration.delete(nativeOps[0]);
let rejectedRegistration = false;
try { checkRegistrations(missingRegistration); } catch { rejectedRegistration = true; }
if (!rejectedRegistration) throw Error('Missing native registration negative control accepted');
const mapPath=path.join(root,'docs/judasjs/api-inventory.json');
const resultShapes=[
 {binding:'GridWater.state',declaration:'GridWaterState',fields:['quantity','initialQuantity','addedQuantity','removedQuantity','storedDisplacement','airMass','density','cellSize','cells','simulationMs','solverMs','preparationMs','couplingMs','geometryBakes','pressureMs','pressureResidual','pressureIterations','bytes','paused','error','seaLevel','seaLevelMaximum','seaLevelControlled'],nativeFile:'src/scripting/modules/Water.cpp',needles:['"quantity"','"initialQuantity"','"addedQuantity"','"removedQuantity"','"storedDisplacement"','"airMass"','"density"','"cellSize"','"cells"','"simulationMs"','"solverMs"','"preparationMs"','"couplingMs"','"geometryBakes"','"pressureMs"','"pressureResidual"','"pressureIterations"','"bytes"','"paused"','"error"','"seaLevel"','"seaLevelMaximum"','"seaLevelControlled"'],reference:'docs/judasjs/water.md'},
 {binding:'Entity.particleStats',declaration:'ParticleRuntimeStats',fields:['requested','active','live','simulated','contacts','queryFailures','queuedImpacts','deliveredImpacts','cosmeticDropped','snapshotBodies','snapshotColliders','snapshotTriangles','gpuBytes','geometryUploads','stateTransferBytes','paused','backpressure','pendingStep','simulationMs','snapshotMs','diagnostic'],nativeFile:'src/scripting/modules/Particles.cpp',needles:['JS_SetPropertyStr(c,out,"requested"','JS_SetPropertyStr(c,out,"active"','{"live",stats.live}','{"simulated",stats.simulated}','{"contacts",stats.contacts}','{"queryFailures",stats.queryFailures}','{"queuedImpacts",stats.queuedImpacts}','{"deliveredImpacts",stats.deliveredImpacts}','{"cosmeticDropped",stats.cosmeticDropped}','{"snapshotBodies",stats.snapshotBodies}','{"snapshotColliders",stats.snapshotColliders}','{"snapshotTriangles",stats.snapshotTriangles}','{"gpuBytes",stats.gpuBytes}','{"geometryUploads",stats.geometryUploads}','{"stateTransferBytes",stats.stateTransferBytes}','{"paused",stats.paused}','{"backpressure",stats.backpressure}','{"pendingStep",stats.pendingStep}','JS_SetPropertyStr(c,out,"simulationMs"','JS_SetPropertyStr(c,out,"snapshotMs"','JS_SetPropertyStr(c,out,"diagnostic"'],reference:'docs/judasjs/effects-camera.md'},
 {binding:'Entity.takeParticleImpacts',declaration:'ParticleImpact',fields:['sequence','tick','receiver','geometryRevision','childKey','feature','position','localPosition','normal','localNormal','velocity','surfaceVelocity','color','size','age','count','weight'],nativeFile:'src/scripting/modules/Particles.cpp',needles:['{"sequence",impact.sequence}','{"tick",impact.tick}','{"receiver",impact.receiver}','{"geometryRevision",impact.geometryRevision}','set("childKey"','set("feature"','set("position"','set("localPosition"','set("normal"','set("localNormal"','set("velocity"','set("surfaceVelocity"','set("color"','set("size"','set("age"','set("count"','set("weight"'],reference:'docs/judasjs/effects-camera.md'},
 {binding:'scripts.faults',declaration:'ScriptFault',fields:['entity','slot','asset','callback','message','truncated'],nativeFile:'src/ScriptSystem.cpp',needles:['JS_SetPropertyStr(c,v,"entity"','JS_SetPropertyStr(c,v,"slot"','{"asset",d.asset}','{"callback",d.callback}','{"message",d.message}','JS_SetPropertyStr(c,v,"truncated"'],reference:'docs/judasjs/scripting-diagnostics.md'},
 {binding:'Entity.spriteAnimation',declaration:'SpriteAnimationInfo',fields:['ready','sampledFrame','events','finished','overflow','error'],nativeFile:'src/scripting/modules/Rendering.cpp',needles:['JS_SetPropertyStr(c,out,"ready"','JS_SetPropertyStr(c,out,"sampledFrame"','JS_SetPropertyStr(c,out,"events"','JS_SetPropertyStr(c,out,"finished"','JS_SetPropertyStr(c,out,"overflow"','JS_SetPropertyStr(c,out,"error"'],reference:'docs/judasjs/sprite-animation.md'},
 {binding:'Entity.spriteAnimation.playback',declaration:'SpritePlaybackSettings',fields:['sheet','clip','frame','time','speed','playing','loop'],nativeFile:'src/scripting/modules/Rendering.cpp',needles:['{"sheet",p.sheet}','{"clip",p.clip}','{"frame",p.frame}','JS_SetPropertyStr(c,out,"time"','JS_SetPropertyStr(c,out,"speed"','JS_SetPropertyStr(c,out,"playing"','JS_SetPropertyStr(c,out,"loop"'],reference:'docs/judasjs/sprite-animation.md'},
 {binding:'Entity.spriteAnimation.events',declaration:'SpriteFrameEvent',fields:['id','name','data','time','reverse'],nativeFile:'src/scripting/modules/Rendering.cpp',needles:['JS_SetPropertyStr(c,e,"id"','JS_SetPropertyStr(c,e,"name"','JS_SetPropertyStr(c,e,"data"','JS_SetPropertyStr(c,e,"time"','JS_SetPropertyStr(c,e,"reverse"'],reference:'docs/judasjs/sprite-animation.md'},
 {binding:'Entity.sprite',declaration:'SpriteSettings',fields:['size','pivot','rect','tint','flipX','flipY','nearest','pixelSnap','alphaPick','ySort','sortingLayer','order'],nativeFile:'src/scripting/SpriteValues.cpp',needles:['vector("size"','vector("pivot"','vector("rect"','vector("tint"','{"flipX",sprite.flipX}','{"flipY",sprite.flipY}','{"nearest",sprite.nearest}','{"pixelSnap",sprite.pixelSnap}','{"alphaPick",sprite.alphaPick}','{"ySort",sprite.ySort}','JS_SetPropertyStr(c,out,"sortingLayer"','JS_SetPropertyStr(c,out,"order"'],reference:'docs/judasjs/sprites-2d.md'},
 {binding:'Entity.physicalMaterial',declaration:'PhysicalMaterialInfo',fields:['asset','friction','restitution'],nativeFile:'src/scripting/modules/PhysicsBodies.cpp',needles:['JS_SetPropertyStr(c,o,"asset",asset.empty()?JS_NULL:JS_NewString(c,asset.c_str()))','JS_SetPropertyStr(c,o,"friction",JS_NewFloat64(c,friction))','JS_SetPropertyStr(c,o,"restitution",JS_NewFloat64(c,restitution))'],reference:'docs/judasjs/physics.md'},
 {binding:'network.stats',declaration:'NetworkStats',fields:['bytesSent','bytesReceived','framesSent','framesReceived','backpressure','coalesced','rejected','snapshots','snapshotAge','entities','peers'],nativeFile:'src/scripting/modules/Network.cpp',needles:['{"bytesSent",t.bytesSent}','{"bytesReceived",t.bytesReceived}','{"framesSent",t.framesSent}','{"framesReceived",t.framesReceived}','{"backpressure",t.backpressure}','{"coalesced",t.dropped}','{"rejected",stats.rejected+t.rejected}','{"snapshots",stats.snapshots}','{"snapshotAge",stats.snapshotAge}','{"entities",stats.entities}','{"peers",stats.peers}'],reference:'docs/judasjs/network.md'},
 {binding:'network.launch',declaration:'NetworkLaunch',fields:['mode','address','port','dedicated'],nativeFile:'src/scripting/modules/Network.cpp',needles:['{"mode",launch.mode}','{"address",launch.address}','{"port",launch.port}','{"dedicated",launch.dedicated}'],reference:'docs/judasjs/network.md'},
 {binding:'network.peers',declaration:'NetworkPeer',fields:['id','name','connected','player'],nativeFile:'src/scripting/modules/Network.cpp',needles:['{"id",p.id}','{"name",p.name}','{"connected",p.connected}','{"player",p.player?std::to_string(p.player):std::string()}'],reference:'docs/judasjs/network.md'},
 {binding:'saves.status',declaration:'SaveRequest',fields:['id','operation','slot','state','error','recovered','captureMs','workerMs','restoreMs','bytes','migrated','migrationMs','migrationReport','waitingFor','queuedMs','identityMs','workerQueueMs','elapsedMs','progress','progressVersion'],nativeFile:'src/scripting/modules/World.cpp',needles:['JS_SetPropertyStr(c,o,"progress",','JS_SetPropertyStr(c,o,"progressVersion",','JS_SetPropertyStr(c,o,"migrated",JS_NewBool(c,status->migrated))','{"migrationMs",status->migrationMs}','{"migrationReport",&status->migrationReport}','{"waitingFor",&status->waitingFor}','{"elapsedMs",status->elapsedMs}','{"queuedMs",status->queuedMs}','{"identityMs",status->identityMs}','{"workerQueueMs",status->workerQueueMs}'],reference:'docs/judasjs/saves.md'},
 {binding:'saves.list',declaration:'SaveSlot',fields:['id','name','scene','timestamp','metadata','status','error','recovered','modContext','content','compatibility','contentVersion'],nativeFile:'src/scripting/modules/World.cpp',needles:['{"content",&slot.content}','{"compatibility",&slot.compatibility}','JS_SetPropertyStr(c,o,"contentVersion",JS_NewUint32(c,slot.contentVersion))'],reference:'docs/judasjs/saves.md'},
 {binding:'Terrain.state',declaration:'TerrainStatus',fields:['ready','busy','navigation','revision','samples','triangles','bytes','prepareMs','publishMs','error'],nativeFile:'src/scripting/modules/Terrain.cpp',needles:['{"ready",state->ready}','{"revision",double(state->revision)}','JS_SetPropertyStr(c,result,"error",JS_NewString(c,state->error.c_str()))'],reference:'docs/judasjs/terrain.md'},
 {binding:'Animation.advance',declaration:'AnimationSample',fields:['motion','events','overflow'],nativeFile:'src/scripting/modules/Animation.cpp',needles:['JS_SetPropertyStr(c,result,"motion",motion)','JS_SetPropertyStr(c,result,"events",events)','JS_SetPropertyStr(c,result,"overflow",JS_NewBool(c,step.overflow))'],reference:'docs/judasjs/animation-ragdolls.md'},
 {binding:'Animation.clips',declaration:'ClipInfo',fields:['name','duration','events'],nativeFile:'src/scripting/modules/Animation.cpp',needles:['JS_SetPropertyStr(c,value,"events",markers)','JS_SetPropertyStr(c,value,"duration",JS_NewFloat64(c,clip.duration))'],reference:'docs/judasjs/animation-ragdolls.md'},
 {binding:'Entity.light',declaration:'LightSettings',fields:['kind','color','enabled','castsShadow','intensity','range','innerConeDegrees','outerConeDegrees','shadowPriority'],nativeFile:'src/scripting/modules/Rendering.cpp',needles:['JS_SetPropertyStr(c,out,"kind"','JS_SetPropertyStr(c,out,"color"','JS_SetPropertyStr(c,out,"enabled"','JS_SetPropertyStr(c,out,"castsShadow"','{"intensity",l.intensity}','{"range",l.range}','{"innerConeDegrees",l.innerConeDegrees}','{"outerConeDegrees",l.outerConeDegrees}','{"shadowPriority",l.shadowPriority}'],reference:'docs/judasjs/entities.md'},
 {binding:'Weather.state',declaration:'WeatherState',fields:['current','target','time','transitionElapsed','transitionDuration','tornadoPosition','lightningSequence','lightningPosition','lightningFlash'],nativeFile:'src/scripting/modules/Environment.cpp',needles:['JS_SetPropertyStr(c,result,"current",weatherProfileValue(field->Current()))','JS_SetPropertyStr(c,result,"target",weatherProfileValue(state.to))','JS_SetPropertyStr(c,result,"time",JS_NewFloat64(c,state.time))','JS_SetPropertyStr(c,result,"transitionElapsed",JS_NewFloat64(c,state.transitionElapsed))','JS_SetPropertyStr(c,result,"transitionDuration",JS_NewFloat64(c,state.transitionDuration))','JS_SetPropertyStr(c,result,"lightningSequence",JS_NewString(c,std::to_string(state.lightning.sequence).c_str()))','JS_SetPropertyStr(c,result,"lightningPosition",preciseVector(state.lightning.position-world.Settings().worldOrigin))','JS_SetPropertyStr(c,result,"tornadoPosition",preciseVector(sample.tornadoPosition-world.Settings().worldOrigin))','JS_SetPropertyStr(c,result,"lightningFlash",JS_NewFloat64(c,sample.lightningFlash))'],reference:'docs/judasjs/weather.md'},
 {binding:'weather.sample',declaration:'WeatherQuery',fields:['wind','up','altitude','airDensity','rain','snow','fog','cloudCoverage','tornadoPosition','lightningFlash'],nativeFile:'src/scripting/modules/Environment.cpp',needles:['JS_SetPropertyStr(c,result,"wind",preciseVector(sample.wind))','JS_SetPropertyStr(c,result,"up",preciseVector(sample.up))','JS_SetPropertyStr(c,result,"tornadoPosition",preciseVector(sample.tornadoPosition-world.Settings().worldOrigin))','{"altitude",sample.altitude}','{"airDensity",sample.airDensity}','{"rain",sample.profile.rain}','{"snow",sample.profile.snow}','{"fog",sample.profile.fog}','{"cloudCoverage",sample.profile.cloudCoverage}','{"lightningFlash",sample.lightningFlash}'],reference:'docs/judasjs/weather.md'},
 {binding:'Entity.camera',declaration:'CameraInfo',fields:['near','far','enabled','width','height','frustum','clipPlane','targetWidth','targetHeight','targetError','fov','updateEveryFrames','renderLayers'],nativeFile:'src/scripting/modules/Rendering.cpp',needles:['JS_SetPropertyStr(c,o,"frustum"','JS_SetPropertyStr(c,o,"clipPlane"'],reference:'docs/judasjs/effects-camera.md'},
 {binding:'Entity.planetSample',declaration:'PlanetSample',fields:['position','normal','height','distance'],nativeFile:'src/scripting/modules/Terrain.cpp',needles:['JS_SetPropertyStr(c,o,"position",preciseVector(sample.point))','JS_SetPropertyStr(c,o,"normal",preciseVector(sample.normal))','JS_SetPropertyStr(c,o,"height",JS_NewFloat64(c,sample.height))','JS_SetPropertyStr(c,o,"distance",JS_NewFloat64(c,sample.distance))'],reference:'docs/judasjs/planetary-terrain.md'},
 {binding:'Fracture.state.interfaces',declaration:'FractureInterfaceState',fields:['material','plasticTranslation','plasticRotation','plasticWork'],nativeFile:'src/scripting/modules/Mechanics.cpp',needles:['JS_SetPropertyStr(c,v,"material"','JS_SetPropertyStr(c,v,"plasticTranslation"','JS_SetPropertyStr(c,v,"plasticRotation"','JS_SetPropertyStr(c,v,"plasticWork"'],reference:'docs/judasjs/fracture.md'},
 {binding:'Wheel.settings',declaration:'WheelSettings',fields:['part'],nativeFile:'src/scripting/modules/Mechanics.cpp',needles:['JS_SetPropertyStr(c,result,"part"'],reference:'docs/judasjs/wheels.md'},
 {binding:'Powertrain.settings.links[].connection',declaration:'PowertrainConnection',fields:['groups'],nativeFile:'src/PowertrainAuthoring.cpp',needles:['connection["groups"]'],reference:'docs/judasjs/powertrains.md'}
];
resultShapes.push({"binding": "world.lightExposure", "declaration": "LightExposure", "fields": ["unit", "color", "relativeIlluminance", "upperBound", "complete", "stale", "sampledAtSeconds", "ageSeconds", "sourcesExamined", "occlusionQueries", "unresolvedSources", "contributors"], "nativeFile": "src/scripting/modules/Rendering.cpp", "needles": ["JS_SetPropertyStr(c,result,\"unit\"", "JS_SetPropertyStr(c,result,\"color\"", "JS_SetPropertyStr(c,result,\"relativeIlluminance\"", "JS_SetPropertyStr(c,result,\"upperBound\"", "JS_SetPropertyStr(c,result,\"complete\"", "JS_SetPropertyStr(c,result,\"stale\"", "JS_SetPropertyStr(c,result,\"sampledAtSeconds\"", "JS_SetPropertyStr(c,result,\"ageSeconds\"", "JS_SetPropertyStr(c,result,\"sourcesExamined\"", "JS_SetPropertyStr(c,result,\"occlusionQueries\"", "JS_SetPropertyStr(c,result,\"unresolvedSources\"", "JS_SetPropertyStr(c,result,\"contributors\""], "reference": "docs/judasjs/lighting.md"});
// Compare C++ tokens rather than formatting; keep literal contents intact so a
// renamed/removed result key still fails after ordinary source formatting.
const compactCpp = source => source.replace(/"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|\/\/[^\n]*|\/\*[\s\S]*?\*\/|\s+/g,
 token => token.startsWith('"') || token.startsWith("'") ? token : '');
const containsShape = (source, row) => {
 const compact = compactCpp(source);
 return row.needles.every(needle => compact.includes(compactCpp(needle)));
};
// Follow the unchanged shape proof to its owning module/helper after extraction.
for(const row of resultShapes){
 const original=nativeSources.get(row.nativeFile);
 if(original&&containsShape(original,row))continue;
 const owners=[...nativeSources].filter(([,text])=>containsShape(text,row));
 if(owners.length!==1)throw Error('Structured result needs one owning source: '+row.binding);
 row.nativeFile=owners[0][0];
}
function checkResultShapes(shapes){for(const row of shapes){let members=null;const visit=n=>{if(ts.isInterfaceDeclaration(n)&&name(n.name)===row.declaration)members=new Set(n.members.map(m=>name(m.name)));ts.forEachChild(n,visit);};visit(decl);if(!members||row.fields.some(k=>!members.has(k)))throw Error('Structured declaration drift: '+row.binding);const native=fs.readFileSync(path.join(root,row.nativeFile),'utf8');if(!containsShape(native,row))throw Error('Structured native field drift: '+row.binding);}}
checkResultShapes(resultShapes);
let rejectedShape=false;try{checkResultShapes([{...resultShapes[0],fields:['inventedMaterialField']}]);}catch{rejectedShape=true;}if(!rejectedShape)throw Error('Structured field negative control accepted');
const callableExceptions = {
 'Entity.setSocket': {minimum: 1, reason: 'A null/undefined target clears the socket before the joint argument is read.'},
 'Weather.strike': {minimum: 0, reason: 'The wrapper forwards undefined; weatherStrike accepts omission and uses the field ground anchor.'}
};
const callableBounds = signatures => ({
 minimum: Math.min(...signatures.map(s => s.minimum)),
 maximum: signatures.some(s => s.maximum === null) ? null : Math.max(...signatures.map(s => s.maximum))
});
const callables = symbols.filter(k => runtime.get(k).signatures).map(symbol => ({
 symbol, ...callableBounds(runtime.get(symbol).signatures),
 ...(callableExceptions[symbol] ? {nativeOptional: callableExceptions[symbol]} : {})
}));
function checkCallables(declarations) {
 for (const row of callables) {
  const declared = declarations.get(row.symbol)?.signatures;
  if (!declared) throw Error('Missing callable signature: ' + row.symbol);
  const actual = callableBounds(declared);
  const minimum = row.nativeOptional?.minimum ?? row.minimum;
  if (actual.minimum !== minimum || actual.maximum !== row.maximum) throw Error('Callable argument drift: ' + row.symbol);
 }
}
checkCallables(types);
const schema={checkpoint:'Current public module including Utility AI sensing/reservations and authoring, native 2D and consumer lifecycle diagnostics; source version in engine-version.json',authority:'src/scripting/Modules.json: compiled native modules, library fragments and shared value sources',resultShapes,callables,symbols:symbols.map(k=>{
 const v=runtime.get(k);let native=v.native;
 if(['physics.raycastMany','physics.sphereCastMany','physics.capsuleCastMany'].includes(k))native=['castMany'];
 else if(k==='physics.cast2D')native=['cast2D'];
 else if(k.startsWith('physics.')&&!['physics.makeDynamic','physics.joint','physics.closestPoint','physics.gravity','physics.createJoint','physics.overlapShape'].includes(k))native=['cast'];
 const page=referencePage(k);
 return {symbol:k,kinds:v.kinds.slice().sort(),native,type:'docs/judas.d.ts:'+k,reference:'docs/judasjs/'+page};}),nativeOperations:nativeOps,
 callbacks:['onOriginShift','onSignal','onFracture','onAttachmentFailure','start','restore','update','fixedUpdate','uiUpdate','presentationUpdate','destroy','onUI','onCollisionEnter','onCollisionStay','onCollisionExit','onTriggerEnter','onTriggerStay','onTriggerExit'],
 exceptions:{'globalThis.__judas':'Internal native dispatcher; unsupported, not a public API declaration.','globalThis.console':'Alias of exported console; no extra API.','result objects / config / property schema':'Native structured fields (including JointConfiguration.rotationalResistance, M83 DeformableAttachmentOptions/observations and PowertrainConnection/connected) and value validation reviewed manually; representative runtime/type examples cover shapes, not every invalid value.','types-only exports':'Interfaces/type aliases are tooling only; runtime export comparison excludes them.','setter-only accessors':'TypeScript cannot prohibit reads; docs state these return undefined.','callback ordering / phases':'Implementation traced manually; no AST checker proves temporal semantics.','callable argument counts':'Wrapper/declaration minimum and maximum counts (including aliases, rest arguments and overload bounds) are checked. Entity.setSocket has a null-target branch and Weather.strike explicitly accepts native undefined. Parameter types, overload gaps and native validation still require source/behavioural review.'}};
if(args.includes('--write-inventory')){
 fs.writeFileSync(mapPath,JSON.stringify(schema,null,2)+'\n');
 const rows=schema.symbols.map(s=>`| \`${s.symbol}\` | ${s.native.map(n=>'`'+n+'`').join(', ')||'JS wrapper/data'} | [declaration](../judas.d.ts) | [reference](${path.basename(s.reference)}) |`);
 fs.writeFileSync(path.join(root,'docs/judasjs/API_INVENTORY.md'),'# Current public JudasJS inventory\n\nCurrent public surface identity: `'+schema.checkpoint+'`. Includes optional network sessions and NetworkEntity handles; see [networking](network.md). Human/platform acceptance is recorded separately in [the current documentation](../JUDASJS.md), not inferred from API coverage.\nEach row is a runtime export/member (constructors and plain handle fields included).\nNative dispatcher operations are implementation details, not additional JS APIs.\n\n| Runtime symbol | Native bridge operation | Type | Reference |\n|---|---|---|---|\n'+rows.join('\n')+'\n\n## Lifecycle and dynamic exceptions\n\n'+schema.callbacks.map(n=>'`'+n+'`').join(', ')+' are structural ScriptBehaviour callbacks, not module exports.\n\n'+Object.entries(schema.exceptions).map(([k,v])=>'- **'+k+'**: '+v).join('\n')+'\n\nThe machine check fails missing/phantom exports/members, getter/setter drift, callable argument-count drift and inventory drift.\nThe manifest also records callable bounds and explicit argument-count exceptions. Structured return/configuration types and behavioural semantics require source review; it is not full semantic certification.\n');
}
function checkSurface(declarations){
 const missing=symbols.filter(k=>!declarations.has(k)),phantom=[...declarations.keys()].filter(k=>!runtime.has(k));
 if(missing.length||phantom.length)throw Error(JSON.stringify({missing,phantom}));
 for(const k of symbols){const r=abilities(runtime.get(k).kinds),t=abilities(declarations.get(k).kinds);if(JSON.stringify(r)!==JSON.stringify(t))throw Error(k+' access kind mismatch '+r+' vs '+t);}
}
checkSurface(types);
let negativeChecks=0;
for(const mutation of ['missing','phantom','accessor']){
 const altered=new Map(types);
 if(mutation==='missing')altered.delete('Entity.destroy');
 if(mutation==='phantom')altered.set('world.inventedFeature',{kinds:['call']});
 if(mutation==='accessor')altered.set('Entity.transform',{kinds:['get']});
 let rejected=false;try{checkSurface(altered);}catch{rejected=true;}if(!rejected)throw Error('Drift negative control accepted '+mutation);negativeChecks++;
}
for (const mutation of ['missing-signature', 'required-argument', 'extra-argument']) {
 const altered = new Map(types);
 const target = {...altered.get('physics.raycast')};
 target.signatures = mutation === 'missing-signature' ? [] : [{minimum: mutation === 'required-argument' ? 2 : 3, maximum: mutation === 'extra-argument' ? 5 : 4}];
 if (mutation === 'missing-signature') delete target.signatures;
 altered.set('physics.raycast', target);
 let rejected = false;
 try { checkCallables(altered); } catch { rejected = true; }
 if (!rejected) throw Error('Callable negative control accepted: ' + mutation);
 negativeChecks++;
}
const stored=JSON.parse(fs.readFileSync(mapPath,'utf8'));
if(JSON.stringify(stored)!==JSON.stringify(schema))throw Error('Inventory drift; review actual runtime/type/reference before updating');
for(const row of stored.symbols)if(!fs.existsSync(path.join(root,row.reference)))throw Error('Missing reference '+row.reference);
const callbackInterface=decl.statements.flatMap(n=>ts.isModuleDeclaration(n)?n.body.statements:[]).find(n=>ts.isInterfaceDeclaration(n)&&name(n.name)==='ScriptBehaviour');
const declaredCallbacks=callbackInterface?.members.filter(ts.isMethodSignature).map(m=>name(m.name)).sort();
if(JSON.stringify(declaredCallbacks)!==JSON.stringify([...stored.callbacks].sort()))
 throw Error('ScriptBehaviour callback inventory drift: '+JSON.stringify(declaredCallbacks));
const runtimeFile=option('--runtime');if(runtimeFile){const state=JSON.parse(fs.readFileSync(runtimeFile,'utf8')),rows=state.surface||state;if(JSON.stringify(rows.slice().sort())!==JSON.stringify(symbols))throw Error('Actual VM export/prototype/field enumeration differs from source inventory');}
const examples=fs.readdirSync(path.join(root,'docs/judasjs/examples')).filter(n=>n.endsWith('.js')).map(n=>path.join(root,'docs/judasjs/examples',n));
const typeContracts=path.join(root,'docs/judasjs/type-contracts.ts');
const program=ts.createProgram([dtsPath,typeContracts,...examples],{allowJs:true,checkJs:true,noEmit:true,strict:true,target:ts.ScriptTarget.ES2020,lib:['lib.es2020.d.ts'],module:ts.ModuleKind.ESNext,moduleResolution:ts.ModuleResolutionKind.Bundler,skipLibCheck:false});
const diagnostics=ts.getPreEmitDiagnostics(program);
if(diagnostics.length){console.error(ts.formatDiagnosticsWithColorAndContext(diagnostics,{getCanonicalFileName:n=>n,getCurrentDirectory:()=>root,getNewLine:()=> '\n'}));process.exit(1);}
console.log(JSON.stringify({publicSymbols:symbols.length,topLevelExports:rt.statements.filter(n=>n.modifiers?.some(m=>m.kind===ts.SyntaxKind.ExportKeyword)).length,nativeOperations:nativeOps.length,registeredNativeOperations:registeredOps.size,callbacks:stored.callbacks.length,typeChecker:ts.version,examples:examples.length,negativeDriftChecks:negativeChecks+2,structuredResultShapes:resultShapes.length,callableSignatures:callables.length,typeContractFixture:true,runtimeEnumeration:!!runtimeFile,pass:true},null,2));
