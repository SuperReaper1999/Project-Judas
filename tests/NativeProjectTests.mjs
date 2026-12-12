// Exercise the real exporter registry, including additions which aren't
// visible to a depfile from the previous build.
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = fileURLToPath(new URL('../', import.meta.url));
const build = path.resolve(process.argv[2]);
const dir = fs.mkdtempSync(path.join(build, 'project-test-'));
const game = path.join(dir, 'game');
const assets = path.join(game, 'Assets');
const cpp = path.join(dir, 'game.cpp');
function compile() {
    execFileSync(process.execPath, [path.join(root, 'scripts/compile_judasjs.mjs'),
        path.join(game, 'Delivery.judasproj'), cpp, '--project', path.join(build, 'judas_export')],
        {stdio: 'pipe'});
    return fs.readFileSync(cpp, 'utf8');
}
try {
    fs.cpSync(path.join(root, 'projects/native_delivery'), game, {recursive: true});
    const controls = path.join(assets,'controls.js');
    const originalControls = fs.readFileSync(path.join(root,'projects/2d_traversal_workshop/Assets/controls.js'),'utf8');
    fs.writeFileSync(controls, originalControls);
    fs.writeFileSync(controls+'.judasmeta', 'JudasAssetMeta 1\nid "823616ac3fbf8597e420788b0a9dbff8"\ntype script\nsource "Assets/controls.js"\n');
    const baseline = compile();
    assert.equal(baseline.match(/static double helper\d+\(/g)?.length, 1);
    assert.equal(baseline.match(/static const Program program\{/g)?.length, 6);
    // Run the actual generated contact callback, including exact thresholds
    // that are difficult to drive reliably with rigid bodies.
    function events(restores, options = false, clocks = false) {
        const driver = path.join(dir, 'event.cpp');
        const binary = path.join(dir, 'event');
        fs.writeFileSync(driver, `#include "game.cpp"
#include <cassert>
using namespace JudasFixed;
struct TestBody : Body { void setVelocity(float, float, float) override {} };
struct Menu : UIContext {
    void clearView() override { assert(false); }
    void renderVisible(bool) override { assert(false); }
    std::optional<ScriptSnapshot> scriptState(uint64_t,uint64_t) const override { return {}; }
    int64_t counter(std::string_view, int64_t fallback) const override { return fallback; }
    unsigned starts = 0, focusCount = 0, reloads = 0, quits = 0;
    bool open = false, edge = false;
    uint32_t find(std::string_view id) override {
        assert(id == "grove_pause");
        return ++starts;
    }
    bool flag(uint32_t, DocumentFlag) override { return open; }
    void set(uint32_t h, DocumentFlag key, bool value) override {
        assert(h == starts);
        if (key == DocumentFlag::Modal) open = value;
    }
    std::string changes;
    bool entityValid(uint64_t id) const override { return id == UINT64_MAX; }
    bool elementFlag(uint32_t h, std::string_view id, DocumentFlag key) override {
        assert(h == starts && id == "title" && key == DocumentFlag::Enabled);
        return true;
    }
    void setElement(uint32_t h, std::string_view id, DocumentFlag key, bool value) override {
        assert(h == starts && key == DocumentFlag::Visible);
        changes += std::string(id) + (value ? "+" : "-");
    }
    void focus(uint32_t h, std::string_view id) override {
        assert(h == starts && open && id == "resume");
        ++focusCount;
    }
    void label(uint32_t, std::string_view, std::string_view) override { assert(false); }
    bool pressed(std::string_view name) override { assert(name == "pause"); return edge; }
    void capture(bool value) override { assert(!value); }
    bool busy() const override { return false; }
    double request(std::string_view,std::string_view,std::string_view,std::string_view,bool) override {
        assert(false); return 0;
    }
    std::optional<SaveResult> status(double) override { assert(false); return {}; }
    void scene(std::string_view) override { assert(false); }
    void reload() override { ++reloads; }
    void quit() override { ++quits; }
};
struct Saves : Menu {
    std::string action, rendered;
    unsigned calls = 0, polls = 0;
    bool pending = false;
    bool pressed(std::string_view name) override { return name == action; }
    bool busy() const override { return pending; }
    uint32_t find(std::string_view name) override { assert(name == "sprite_help"); return 7; }
    void label(uint32_t h, std::string_view id, std::string_view value) override {
        assert(h == 7 && id == "help");
        rendered = value;
    }
    double request(std::string_view op,std::string_view slot,std::string_view name,
                   std::string_view metadata,bool migrate) override {
        assert(!pending && op == "save" && slot == "traversal" && !migrate);
        assert(name == "${options ? 'Motion Studio' : ''}");
        assert(metadata == R"json(${options ? '{"level":2,"flags":[true,null]}' : '{}'})json");
        ++calls;
        return 42;
    }
    std::optional<SaveResult> status(double token) override {
        assert(token == 42);
        if (++polls == 1) return SaveResult{"save","traversal","failed","disk full",""};
        return {};
    }
};
int main() {
    if (${clocks}) {
        Menu ui;
        Instance clocks(*entryFor("ced51f15a95c48b5b18914564372aa05"), 42);
        const auto &p = clocks.definition();
        Instance initialized(p,89);
        auto overrides = p.defaults();
        overrides.set(0,2.5);
        initialized.configure(overrides);
        assert(initialized.snapshot()[4] == 2.5);
        State loaded{};
        loaded.set(4,11.25);
        initialized.restore(loaded,19);
        initialized.configure(overrides);
        assert(initialized.snapshot()[4] == 11.25);
        assert(p.ui && p.frame && p.present && !p.frameUI && p.clearViewOnDestroy);
        clocks.dispatch(ui,UIPhase::Start);
        assert(ui.changes == "title-help-");
        State probe{};
        UIFields handles{};
        probe.references[0] = UINT64_MAX;
        p.ui(ui,UIPhase::Start,probe,handles);
        assert(!probe.references[0]);
        probe.references[0] = UINT64_MAX;
        p.ui(ui,UIPhase::Update,probe,handles);
        assert(ui.changes == "title-help-title-help-title+");
        probe.references[0] = 999;
        p.ui(ui,UIPhase::Update,probe,handles);
        assert(ui.changes == "title-help-title-help-title+");
        ui.starts = 1;
        clocks.dispatch(ui,UIPhase::Update);
        clocks.dispatch(ui,UIPhase::Frame);
        assert(clocks.snapshot()[0] == 1 && clocks.snapshot()[1] == 0);
        clocks.runFrame(p.frame,Motion{},.25);
        clocks.runFrame(p.present,Motion{},.5);
        assert(clocks.snapshot()[1] == .25 && clocks.snapshot()[2] == .5);
        assert(clocks.count() == 0 && p.width == 5);
        Instance other(p,43);
        Motion motion{};
        assert(clocks.tick(.25,0,0,0,nullptr,&motion));
        assert(clocks.tick(.25,0,0,0,nullptr,&motion));
        assert(other.tick(.25,0,0,0,nullptr,&motion));
        assert(clocks.snapshot()[3] == 2.5 && other.snapshot()[3] == 2.25);
        State saved{};
        saved.values = clocks.snapshot();
        saved.references[0] = UINT64_MAX;
        clocks.restore(saved,2);
        clocks.dispatch(ui,UIPhase::Update);
        assert(ui.changes == "title-help-title-help-title+");
        assert(clocks.tick(.25,0,0,0,nullptr,&motion));
        assert(clocks.snapshot()[3] == 2.25 && clocks.snapshot()[1] == .25);
        assert(roundedText(-2.5) == "-2" && roundedText(2.5) == "3");
    }
    Saves saves;
    Instance controller(*entryFor("823616ac3fbf8597e420788b0a9dbff8"), 4700);
    saves.pending = true;
    saves.action = "save_game";
    controller.dispatch(saves,UIPhase::Update);
    const auto plain = saves.rendered;
    assert(!plain.empty() && !saves.calls && !saves.polls);
    saves.pending = false;
    controller.dispatch(saves,UIPhase::Update);
    assert(saves.rendered.find("Save: failed disk full") != std::string::npos);
    saves.action.clear();
    controller.dispatch(saves,UIPhase::Update);
    assert(saves.calls == 1 && saves.polls == 2 && plain == saves.rendered);
    Menu menu;
    Instance pause(*entryFor("1836f61f931ca818f180a8ba241f4268"), 675);
    assert(pause.definition().uiOnly && !pause.definition().needsBody());
    pause.dispatch(menu, UIPhase::Start);
    pause.dispatch(menu, UIPhase::Start);
    assert(menu.starts == 1 && !menu.open);
    menu.edge = true;
    pause.dispatch(menu, UIPhase::Update);
    assert(menu.open && menu.focusCount == 1);
    menu.type = "click"; menu.element = "retry"; menu.document = "wrong";
    pause.dispatch(menu, UIPhase::Event);
    assert(menu.open && !menu.reloads);
    menu.document = "grove_pause";
    pause.dispatch(menu, UIPhase::Event);
    assert(!menu.open && menu.reloads == 1);
    pause.restore({}, 0);
    pause.dispatch(menu, UIPhase::Start);
    pause.dispatch(menu, UIPhase::Start);
    assert(menu.starts == 2 && !menu.open);
    pause.dispatch(menu, UIPhase::Update);
    menu.type = "back";
    pause.dispatch(menu, UIPhase::Event);
    assert(!menu.open && menu.reloads == 1);
    menu.type = "click"; menu.element = "quit";
    pause.dispatch(menu, UIPhase::Event);
    assert(menu.quits == 1);
    pause.dispatch(menu, UIPhase::Update);
    pause.dispatch(menu, UIPhase::Destroy);
    assert(!menu.open);

    Instance timer(*entryFor("cccc121abb234456a1733a90c113549b"), 4002);
    assert(!timer.definition().needsBody());
    ModuleState shared;
    Motion motion{};
    motion.shared = &shared;
    assert(timer.tick(0.01, 0, 0, 0, nullptr, &motion));
    assert(timer.snapshot()[0] == 1 && shared.size() == 1 && shared.begin()->second == 1);
    motion.shared = nullptr;
    assert(!timer.tick(0.01, 0, 0, 0, nullptr, &motion));
    assert(timer.count() == 1 && timer.snapshot()[0] == 1);
    const auto *producer = entryFor("584ea124530703bace66a0d8a04061ba");
    assert(producer && producer->collision && producer->target(4005) == 4005);
    Contact c{{0,0,1}, {0,0,-4}, {1,2,3}, false, 180};
    Signal msg;
    producer->collision(c, msg);
    assert(msg.name.empty());
    c.available = true;
    c.normalImpulse = 179.99;
    producer->collision(c, msg);
    assert(msg.name.empty());
    c.normalImpulse = 180;
    c.relativeVelocity = {50,0,-3.99};
    producer->collision(c, msg);
    assert(msg.name.empty());
    c.relativeVelocity.z = -4;
    producer->collision(c, msg);
    assert(msg.name == "yard.contact" && msg.number("closing") == 4);
    assert(msg.number("normalImpulse") == 180 && msg.vectors.at("v").x == 50);
    assert(msg.vectors.at("point").z == 3);
    TestBody body;
    Instance guide(*entryFor("502a82fa73d9473cab963e6a7aa0213c"), 4004);
    assert(guide.subscription().empty());
    guide.start(body);
    assert(guide.subscription() == msg.name);
    guide.deliver(4005, msg);
    const auto prior = guide.snapshot();
    assert(prior[2] == 4 && prior[3] == 4005);
    msg.numbers.clear();
    try { guide.deliver(4003, msg); assert(false); } catch (Retry &) {}
    assert(guide.snapshot() == prior);
    guide.restore({}, 86);
    guide.start(body);
    assert(guide.subscription() == "${restores ? 'yard.contact' : ''}");
}`);
        execFileSync(process.env.CXX || 'c++', ['-std=c++17','-I'+path.join(root,'src'),driver,'-o',binary]);
        execFileSync(binary);
    }
    events(true);
    const status = path.join(assets,'menu-status.js');
    const text = fs.readFileSync(status,'utf8');
    const mixed = text.replace("import {ui}", "import {ui,world}")
        .replace("export default class", "export const properties = {clock:{type:'number',default:0}}; export default class")
        .replace("constructor() {", "constructor({entity,properties}) { this.entity=entity; this.props=properties;")
        .replace("seconds: 0", "seconds: properties.clock")
        .replace("this.state =", "this.immersion = 2; this.dry = true; this.state =")
        .replace("this.state.fixed = this.state.fixed + 1;", "this.immersion += dt; this.dry = false; this.state.fixed = this.immersion;")
        .replace("fixedUpdate()", "fixedUpdate(dt)")
        .replace("uiUpdate(dt) {", `start() {
            this.held = null;
            this.hud = ui.get('grove_pause');
            for (const id of ['title','help']) this.hud.get(id).visible = false;
        }
        uiUpdate(dt) {
            if (this.held?.valid && this.hud.get('title').enabled) this.hud.get('title').visible = true;`)
        .replace("const doc = ui.get('grove_pause');", "const doc = this.hud;")
        .replace("'Delivery paused'", "`Swimming immersion: ${Math.round(this.immersion*100)}%`")
        .replace('    fixedUpdate(dt)', `
    update(dt) { this.state.paused += dt; }
    presentationUpdate(dt) { this.state.resumes += dt; }
    destroy() { world.clearView(); }
    fixedUpdate(dt)`);
    fs.writeFileSync(status,mixed);
    compile();
    events(true,false,true);
    fs.writeFileSync(status,mixed.replace('world.clearView()', 'world.clearView(1)'));
    assert.throws(compile,/expected destroy/);
    fs.writeFileSync(status,mixed.replace('this.state.paused += dt;', 'this.presentationUpdate(dt);'));
    assert.throws(compile,/menu-status.js:.*native-only:/);
    for (const bad of ['this.immersion = 2; this.immersion = 3;', 'this.update = 1;',
        'this.immersion = 2; this.dry = 1;', 'this.immersion = 2; ' +
        Array.from({length:10},(_,i) => 'this.v'+i+' = 0;').join(' ')]) {
        fs.writeFileSync(status,mixed.replace('this.immersion = 2;',bad));
        assert.throws(compile,/menu-status.js:.*native-only:/);
    }
    for (const [from,to] of [
        ["['title','help']", "['title',this.hud]"],
        ["get(id).visible", "get(id).modal"],
        ["this.held = null", "this.held = 1"],
        ["this.immersion += dt", "this.held = 1"],
        ["properties.clock", "properties.unknown"],
        ["this.state.paused += dt;", "this.entity.character.velocity={x:0,y:0,z:0};"],
        ["this.state.paused += dt;", "this.entity.character.accelerate({x:0,y:1,z:0});"],
        ["this.immersion += dt;", "this.immersion=world.fluidSample(1,2,3,4,5).immersion;"]
    ]) {
        assert.ok(mixed.includes(from));
        fs.writeFileSync(status,mixed.replace(from,to));
        assert.throws(compile,/menu-status.js:.*native-only:/);
    }
    fs.writeFileSync(status,text);
    fs.writeFileSync(controls,originalControls.replace("saves.save('traversal')",
        "saves.save('traversal',{name:'Motion Studio',metadata:{level:2,flags:[true,null]}})"));
    compile();
    events(true,true);
    for (const [from,to] of [
        ["saves.save('traversal')", "saves.save(this.state.request)"],
        ["saves.load('traversal')", "saves.load('x',{migrate:1})"],
        ["saves.save('traversal')", "saves.save('x',{metadata:{level:unknown()}})"],
        ['saves.status(this.state.request)', 'saves.status()'],
        ['s.error','s.missing'],['saves.busy','saves.unknown']
    ]) {
        assert.ok(originalControls.includes(from));
        fs.writeFileSync(controls,originalControls.replace(from,to));
        assert.throws(compile,/controls\.js:\d+:\d+: native-only:/);
    }
    fs.writeFileSync(controls, originalControls);
    console.log('PASS save busy guard, token polling, expired status and strict diagnostics');
    const pause = path.join(assets,'pause.js');
    const menu = fs.readFileSync(pause,'utf8');
    for (const [from,to] of [
        ["ui.get('grove_pause')","ui.get(this.state.open)"],
        ['event.element','event.value'], ['this.show(false);}', 'this.start();}'],
        ['this.doc.visible=open','this.doc.visible=42'], ['uiUpdate()', 'async uiUpdate()'],
        ['ui.quit()', 'ui.quit(42)'], ['this.doc.focus(', 'this.doc.unknown(']
    ]) {
        assert.ok(menu.includes(from));
        fs.writeFileSync(pause, menu.replace(from,to));
        assert.throws(compile, /pause\.js:\d+:\d+: native-only:/);
    }
    fs.writeFileSync(pause,menu);
    console.log('PASS menu restore, focus, back, quit, destroy and strict diagnostics');
    const guide = path.join(assets, 'guide.js');
    const original = fs.readFileSync(guide, 'utf8');
    fs.writeFileSync(guide, original.replace(/    restore\(\) \{[^}]*\}/, ''));
    assert.notEqual(compile(), baseline);
    events(false);
    fs.writeFileSync(guide, original.replace("world.entity('4003')", 'world.entity(dt)'));
    assert.throws(compile, /guide\.js:\d+:\d+: native-only: world.entity/);
    fs.writeFileSync(guide, original);
    const axles = path.join(assets, 'axles.js');
    const wheelSource = fs.readFileSync(axles, 'utf8');
    for (const predicate of ['child=>other.wheel', 'child=>child.wheel.enabled',
        'child=>child.unknown', 'child=>{return child.wheel;}', 'async child=>child.wheel']) {
        fs.writeFileSync(axles, wheelSource.replace('child=>child.wheel',predicate));
        assert.throws(compile, /axles\.js:\d+:\d+: native-only:/);
    }
    fs.writeFileSync(axles, wheelSource);
    for (const [from,to] of [['wheel?.settings','wheel.settings'],['??Infinity','??0'],
        ["world.entity('4010')", "world.entity('18446744073709551616')"]]) {
        assert.ok(original.includes(from));
        fs.writeFileSync(guide, original.replace(from,to));
        assert.throws(compile, /guide\.js:\d+:\d+: native-only:/);
    }
    fs.writeFileSync(guide, original);
    console.log('PASS strict child predicates, mount queries and invalid entity IDs');
    const contact = path.join(assets, 'contact.js');
    const source = fs.readFileSync(contact, 'utf8');
    for (const [from, to] of [
        ['normalImpulse==null||',''], ['onCollisionEnter','onCollisionStay'],
        ['signals.emit', 'signals.send'], ['{v,point,closing,normalImpulse}', '{...v}'],
        ['closing<4', 'closing<=4'], ['relativeVelocity:v', 'unknown:v']
    ]) {
        assert.ok(source.includes(from));
        fs.writeFileSync(contact, source.replace(from, to));
        assert.throws(compile, /contact\.js:\d+:\d+: native-only:/);
    }
    fs.writeFileSync(contact, source);
    console.log('PASS collision guards, payload, sender, restore subscriptions and strict event diagnostics');
    const extra = path.join(assets, 'extra.js');
    fs.writeFileSync(extra, 'export default class Extra { update() {} }');
    assert.equal(compile(), baseline); // no sidecar yet
    const meta = extra + '.judasmeta';
    fs.writeFileSync(meta, 'JudasAssetMeta 1\nid "0123456789abcdef0123456789abcdef"\ntype script\nsource "Assets/extra.js"\n');
    assert.throws(compile, /extra\.js:1:\d+: native-only:/);
    const star = fs.readFileSync(path.join(root,'projects/tilemap_workshop/Assets/star.js'),'utf8');
    fs.writeFileSync(extra,star);
    assert.match(compile(),/onTriggerEnterFrame/);
    for (const [from,to] of [
        ['onTriggerEnter','onTriggerStay'], ['event.other','event.self'],
        ['event.other?.body2D','event.other?.collider'], ['renderVisible','rendererVisible'],
        ["session.get('stars')","session.get(event)"], ['??0','??1.5'],
        ["session.set('stars',","session.set(event,"], ['session.set','session.delete']
    ]) {
        assert.ok(star.includes(from));
        fs.writeFileSync(extra,star.replace(from,to));
        assert.throws(compile,/extra\.js:\d+:\d+: native-only:/);
    }
    const queries = fs.readFileSync(path.join(root,'projects/native_delivery/Tests/queries.js'),'utf8');
    const patrol = fs.readFileSync(path.join(root,'projects/beacon_grove/Assets/patrol.js'),'utf8');
    for (const script of [queries,patrol]) {
        fs.writeFileSync(extra,script);
        compile();
    }
    for (const [from,to] of [
        ["ignored:[this.owner]","ignored:['1']"], ["includeSensors:true","includeSensors:1"],
        ["includeLayers:['Default']","includeLayers:[this.owner]"],
        ["requiredTags:['danger']","unsupported:['danger']"], ["ray.distance","ray.unknown"],
        ["y:30","x:30"], ["physics.raycast(","physics.unsupported("], ["this.state.tick += 1","t++"],
        ["this.entity.setKinematicVelocity","this.state.setKinematicVelocity"], ["y:0,z:0","y:0"]
    ]) {
        const script = queries.includes(from) ? queries : patrol;
        assert.ok(script.includes(from));
        fs.writeFileSync(extra,script.replace(from,to));
        assert.throws(compile,/extra\.js:\d+:\d+: native-only:/);
    }
    const platform = fs.readFileSync(path.join(root,'projects/sprite_animation_workshop/Assets/platform.js'),'utf8');
    fs.writeFileSync(extra, platform);
    assert.match(compile(), /"spin",0,true/);
    for (const [from,to] of [
        ['default:false', 'default:0'], ['default:false', 'default:"false"'],
        ['this.properties.spin?', 'this.properties.typo?'], ['this.state.time+=dt', 'this.state.time+=this.properties.spin'],
        ['body2D.normal','body2D.invalid'], ['transform.rotation','transform.invalid'],
        [',n=this.entity', ',q=this.entity'], [',n=this.entity', ',n=n']
    ]) {
        assert.ok(platform.includes(from));
        fs.writeFileSync(extra, platform.replace(from,to));
        assert.throws(compile, /extra\.js:\d+:\d+: native-only:/);
    }
    const audio = fs.readFileSync(path.join(root,'projects/audio_lab/Assets/scripts/math.js'),'utf8');
    fs.writeFileSync(extra, audio);
    compile();
    for (const spread of ['x:0,...v', 'w:0,...q']) {
        fs.writeFileSync(extra, audio.replace('w:0,...v',spread));
        assert.throws(compile, /extra\.js:\d+:\d+: native-only:/);
    }
    console.log('PASS boolean schema, declaration lists, body2D and quaternion spread diagnostics');
    const planar = fs.readFileSync(path.join(root,'projects/native_delivery/Tests/planar.js'),'utf8');
    fs.writeFileSync(extra,planar);
    assert.match(compile(), /Planar|body2D/);
    for (const [from,to] of [
        ['body.radius','body.typo'], ['vertices[1].y','vertices[1].z'],
        ['box.oneWay','box.invalid'], ['new Error','new TypeError'],
        ['body.lockRotation','body.radius'], ['box.vertices.length','box.vertices.size']
    ]) {
        assert.ok(planar.includes(from));
        fs.writeFileSync(extra,planar.replace(from,to));
        assert.throws(compile,/extra\.js:\d+:\d+: native-only:/);
    }
    const bench = path.join(root,'projects/developer_lab/Assets/scripts');
    const observer = fs.readFileSync(path.join(bench,'lab.js'),'utf8');
    fs.writeFileSync(extra,observer);
    assert.match(compile(), /ui.scriptState\(30ULL,1ULL\)/);
    for (const [from,to] of [
        ["entity('30')","entity('0')"], ["scriptState(1)","scriptState(1.5)"],
        ['toFixed(2)','toFixed(3)'],['this.opened = true','this.opened = 1']
    ]) {
        assert.ok(observer.includes(from));
        fs.writeFileSync(extra,observer.replace(from,to));
        assert.throws(compile,/extra\.js:.*native-only:/);
    }
    const spin = fs.readFileSync(path.join(root,'projects/native_delivery/Tests/spin.js'),'utf8');
    fs.writeFileSync(extra,spin);
    assert.match(compile(), /setAngularVelocity/);
    for (const [from,to] of [
        ['this.body.angularVelocity =', 'this.body.mass ='],
        ['this.body.angularVelocity =', 'this.body.sleeping ='],
        ['this.body.angularVelocity =', 'this.body.centerOfMass ='],
        ['{x:0,y:0,z:prior + rate * dt + center.y}', '12'],
        ['fixedUpdate(dt)', 'update(dt)'], ['this.body.mass / 100', 'this.body.sleeping / 100']
    ]) {
        assert.ok(spin.includes(from));
        fs.writeFileSync(extra, spin.replace(from,to));
        assert.throws(compile,/extra\.js:\d+:\d+: native-only:/);
    }
    const frames = fs.readFileSync(path.join(root,'projects/native_delivery/Tests/frames.js'),'utf8');
    const lab = fs.readFileSync(path.join(root,'projects/hair_fur_lab/Assets/scripts/showcase.js'),'utf8');
    for (const script of [frames,lab]) {
        fs.writeFileSync(extra,script);
        assert.match(compile(),/static void presentationUpdateFrame/);
    }
    for (const [from,to] of [
        ['this.state.frames += 1','this.entity.velocity = {x:0,y:1,z:0}'],
        ['this.state.frames += 1','this.state.reverse += 1'],
        ['this.state.frames += 1','this.state.reverse = 1'],
        ['this.state.frames += 1','this.state.frames += this.state.reverse'],
        ['this.state.draws += 1','this.entity.setKinematicVelocity({x:0,y:0,z:0})'],
        ['rotation:pose.rotation','rotation:pose.position'], ['far:5000','unsupported:5000'],
        ["projection:'orthographic'","projection:'fisheye'"], ['world.clearView()', 'world.clearView(1)'],
        ['human?.valid','human?.bogus'], ['human.transform =','human.presentedTransform ='],
        ['position: vec(2.1','unknown: vec(2.1'], ['Math.exp(-8*dt)','Math.exp(dt,8)']
    ]) {
        const script = frames.includes(from) ? frames : lab;
        assert.ok(script.includes(from));
        fs.writeFileSync(extra,script.replace(from,to));
        assert.throws(compile,/extra\.js:\d+:\d+: native-only:/);
    }
    console.log('PASS variable and presentation callbacks, phase restrictions and strict camera diagnostics');
    const workshop = path.join(root,'projects/sprite_animation_workshop/Assets');
    const player = fs.readFileSync(path.join(workshop,'game.js'),'utf8');
    const base = path.join(assets,'player-motion.js');
    for (const ext of ['','.judasmeta']) fs.copyFileSync(path.join(workshop,'player-motion.js'+ext),base+ext);
    fs.writeFileSync(extra,player);
    assert.match(compile(),/castCircle2D/);
    for (const [from,to] of [
        ['super(context)','super(other)'], ['super.fixedUpdate(dt)','super.fixedUpdate(0)'],
        ['extends Motion','extends Missing'], ['this.state.strikes=0','this.state.grounded=0'],
        ['event.name','event.unknown'], ['a.events','a.triggers'], ['a.ready','a.unknown'],
        ['radius:.2','radius:.2,halfHeight:.1'], ['time:0','speed:0'],
        ['this.entity.sprite.flipX','this.entity.sprite.flipY']
    ]) {
        assert.ok(player.includes(from));
        fs.writeFileSync(extra,player.replace(from,to));
        assert.throws(compile,/extra\.js:\d+:\d+: native-only:/);
    }
    fs.unlinkSync(base+'.judasmeta');
    fs.writeFileSync(extra,player);
    assert.throws(compile,/expected registered non-derived base/);
    console.log('PASS class resolution, super forwarding, state, animation and circle diagnostics');
    fs.copyFileSync(path.join(assets, 'guide.js'), extra); // same class name, different asset ID
    const expanded = compile();
    assert.equal(expanded.match(/static const Program program\{/g)?.length, 7);
    assert.equal(expanded.match(/static double helper\d+\(/g)?.length, 1);
    fs.unlinkSync(meta);
    assert.equal(compile(), baseline);
    const steering = path.join(assets, 'steering.js');
    fs.appendFileSync(steering, '\n// Revised helper\n');
    assert.notEqual(compile(), baseline);
    fs.unlinkSync(steering + '.judasmeta');
    assert.throws(compile, /expected registered scalar helper/);
    console.log('PASS registry additions, removals, strict diagnostics and shared dependency identity');
} finally {
    fs.rmSync(dir, {recursive: true, force: true});
}
