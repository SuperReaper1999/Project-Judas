// The inventory describes JS access, not body authority. Only reviewed operations
// enter this table. C++ identifiers always come from here, never project input.
import fs from 'node:fs';
import {fileURLToPath} from 'node:url';
import path from 'node:path';
import {loadTypeScript} from './typescript_tooling.mjs';

const policies = [
    ['mass','GetMass','dynamic'],
    ['centerOfMass','GetCenterOfMass','dynamic'],
    ['sleeping','IsSleeping','live'],
    ['angularVelocity','GetAngularVelocity','moving','SetAngularVelocity']
];
const root = new URL('../',import.meta.url);
const read = name => fs.readFileSync(new URL(name,root),'utf8');

export function generate(api,types,registration) {
    const ts = loadTypeScript();
    const file = ts.createSourceFile('judas.d.ts',types,ts.ScriptTarget.Latest,true);
    let entity, planar;
    function visit(n) {
        if (ts.isClassDeclaration(n) && n.name?.text === 'Entity') entity = n;
        if (ts.isInterfaceDeclaration(n) && n.name.text === 'Body2DInfo') planar = n;
        ts.forEachChild(n,visit);
    }
    visit(file);
    const header = [], body = [], descriptors = [];
    const registry = registration.split('registry.Add("PhysicsBodies",')[1]?.split('},')[0];
    for (const [name,get,access,set] of policies) {
        const field = entity?.members.find(m => m.name?.text === name);
        const symbol = api.symbols.find(s => s.symbol === 'Entity.'+name);
        const writable = field && !field.modifiers?.some(m => m.kind === ts.SyntaxKind.ReadonlyKeyword);
        const type = new Map([['Vec3','Vector'],['boolean','bool'],['number','double']]).get(field?.type?.getText(file));
        const ops = set ? [name,'set'+name[0].toUpperCase()+name.slice(1)] : [name];
        if (!type || !field || field.questionToken || !ts.isPropertyDeclaration(field) ||
            writable !== !!set || (set && type !== 'Vector') ||
            symbol?.kinds.slice().sort().join() !== (set ? 'get,set' : 'get') ||
            symbol.native.slice().sort().join() !== ops.slice().sort().join() ||
            !ops.every(op => api.nativeOperations.includes(op) && registry?.includes('"'+op+'"')))
            throw Error('Native binding drift for Entity.'+name);
        descriptors.push([name,{type,writable}]);
        const signature = type+' '+name+'(uint64_t id) const';
        header.push('    virtual '+signature+' = 0;');
        const call = 'world.Physics().'+get+'(body)';
        body.push('    '+signature+' override {',
            '        const auto body = checkedBody(id, Access::'+access+');',
            '        return '+(type === 'Vector' ? 'widen('+call+')' : call)+';', '    }');
        if (set) {
            const setter = 'void '+ops[1]+'(uint64_t id, Vector value) const';
            header.push('    virtual '+setter+' = 0;');
            body.push('    '+setter+' override {',
                '        if (world.NetworkClient()) throw JudasFixed::Retry{};',
                '        world.Physics().'+set+'(checkedBody(id, Access::dynamic), narrow(value));','    }');
        }
    }
    const slot = entity?.members.find(m => m.name?.text === 'body2D');
    const info = api.symbols.find(s => s.symbol === 'Entity.body2D');
    if (slot?.type?.getText(file) !== 'Body2DInfo|null' || slot.questionToken ||
        !slot.modifiers?.some(m => m.kind === ts.SyntaxKind.ReadonlyKeyword) ||
        info?.kinds.join() !== 'get' || info.native.join() !== 'body2DInfo' ||
        !api.nativeOperations.includes('body2DInfo') || !registry?.includes('"body2DInfo"'))
        throw Error('Native binding drift for Entity.body2D');
    const schema = new Map([
        ['kind',['"circle"|"box"|"capsule"|"convex"|"chain"','PlanarKind']],
        ['vertices',['{x:number;y:number}[]','PlanarVertices']],
        ['normal',['Vec3','Vector']], ['radius',['number','double']],
        ['lockRotation',['boolean','bool']], ['oneWay',['boolean','bool']]
    ]);
    const fields = {};
    for (const field of planar?.members ?? []) {
        const key = field.name.text, spec = schema.get(key);
        if (!spec || field.questionToken || field.type?.getText(file).replace(/\s/g,'') !== spec[0])
            throw Error('Native binding drift for Body2DInfo.' + key);
        fields[key] = spec[1];
    }
    if (Object.keys(fields).length !== schema.size) throw Error('Incomplete Body2DInfo schema');
    descriptors.push(['body2D',{type:'PlanarSnapshot',writable:false,fields}]);
    header.push('    virtual PlanarSnapshot body2D(uint64_t id) const = 0;');
    body.push('    PlanarSnapshot body2D(uint64_t id) const override {',
        '        const auto body = checkedBody(id, Access::live);',
        '        Shape shape;',
        '        BodyTransform pose;',
        '        if (!world.Physics().GetBodyShape(body, shape, pose) || shape.type != ShapeType::Planar) return {};',
        '        const auto &source = *shape.planar;',
        '        PlanarSnapshot result;',
        '        result.present = true;',
        '        result.kind = planarKindName(source.kind);',
        '        result.normal = widen(world.Physics().GetPlanarNormal(body));',
        ...Object.keys(fields).filter(k => ['radius','oneWay','lockRotation'].includes(k))
            .map(k => '        result.' + k + ' = source.' + k + ';'),
        '        result.vertices.points.reserve(source.vertices.size());',
        '        for (auto p : source.vertices) result.vertices.points.push_back({p.x, p.y});',
        '        return result;', '    }');
    const banner = '// Generated by node scripts/native_bindings.mjs. Do not edit.\n';
    return new Map([
        ['src/scripting/NativeBodyAccess.inc',banner+['#ifdef JUDAS_BODY_IMPLEMENTATION',...body,
            '#else',...header,'#endif',''].join('\n')],
        ['scripts/native_body_access.mjs',banner+'export const bodyAccess = new Map([\n'+
            descriptors.map(row=>'    '+JSON.stringify(row)).join(',\n')+'\n]);\n']
    ]);
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    const files = generate(JSON.parse(read('docs/judasjs/api-inventory.json')),read('docs/judas.d.ts'),
        read('src/scripting/modules/PhysicsBodies.cpp'));
    for (const [name,text] of files) {
        if (process.argv.includes('--check')) {
            if (read(name) !== text) throw Error('Stale '+name+' — run node scripts/native_bindings.mjs');
        } else fs.writeFileSync(new URL(name,root),text);
    }
}
