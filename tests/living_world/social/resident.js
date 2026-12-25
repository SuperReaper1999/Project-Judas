import {AISenses,UtilityAgent,entity,input,signals,world,ui,saves} from 'judas';
import definition from './community.ai.js';
import {walk} from './walk.js';
import {createMemory,advanceMemory,trustFor,deliver} from './memory.js';
import {restoreWitnessMemory,witnessEvent,reportFor} from './evidence.js';
import {accept,emptyAccounts,opinion,restoreAccounts} from './accounts.js';

const stand='101', channel='haven.accounts', slot='conversation';
const names={'301':'Mara','302':'Eli','303':'Jo','304':'Ada'};
const listeners=['302','304'], speakers=['301','303'];
const zero={x:0,y:0,z:0};
const lifetime=1800, talkRadius=9, kind='market';
const isSpeaker=id=>speakers.includes(id);
const live=id=>!!entity(id)?.valid;

export default class {
    constructor({entity}) {
        this.actor=entity;
        this.id=String(entity.id);
        this.state={book:null,brain:null,accounts:emptyAccounts(),sent:null,
                    drive:3,when:30,preferAda:false,policy:0};
        this.request=null;
    }
    start() {
        const book=createMemory(this.id,3,36000);
        const peers=isSpeaker(this.id)?listeners:speakers;
        // Authored prior relationships. Receiving a story never rewards a speaker.
        deliver(book,1,peers[0],'familiar',.9);
        deliver(book,2,peers[1],'familiar',.3);
        this.state.book=book;
        this.setup(false);
    }
    restore() {
        const s=this.state;
        s.book=restoreWitnessMemory(s.book,this.id,3,36000);
        s.accounts=restoreAccounts(s.accounts,this.id,s.book.tick);
        if (!Number.isSafeInteger(s.drive) || s.drive<3 || !Number.isSafeInteger(s.when) ||
            s.when<0 || typeof s.preferAda!=='boolean' || ![0,1,2].includes(s.policy) ||
            !(s.sent===null || listeners.includes(s.sent)) ||
            s.accounts.reports.some(r=>!isSpeaker(r.sender)) ||
            (s.accounts.sequence && (s.accounts.sequence>s.drive || s.accounts.kind!==kind ||
             s.accounts.target!==stand || s.accounts.tick>s.when))) throw Error('Invalid market state');
        this.setup(true);
        console.log('RESUMED '+this.id);
    }
    setup(restoring) {
        const stop=()=>this.actor.setKinematicVelocity(zero,zero);
        const move=id=>({update:dt=>{
            if (live(stand) && live(id) && this.score()*(id===stand?1:-1)>.1)
                walk(this.actor,entity(id),dt);
            else stop();
        },stop});
        this.agent=new UtilityAgent(definition,{
            tell:{start:(_,choice)=>this.tell(choice.target)},
            approach:move(stand),leave:move('204'),wait:{update:stop}
        },names[this.id]);
        if (restoring) this.agent.restore(this.state.brain);
        this.state.brain=this.agent.snapshot();
        this.sensor=new AISenses({interval:0,maxRaycasts:12,maxResults:12,maxCandidates:24});
        signals.subscribe(channel);
    }
    sense(radius) {
        return this.sensor.sample(this.actor.transform.position,radius,{visibility:true,planar:true});
    }
    neighbours() {
        const sample=this.sense(talkRadius);
        if (sample.stale || sample.cached || sample.age!==0) return [];
        return sample.targets.filter(t=>t.visible===true && t.distance<=talkRadius &&
            listeners.includes(t.entityId) && live(t.entityId));
    }
    tell(to) {
        const s=this.state;
        const proof=reportFor(s.book,stand);
        if (!proof || proof.witness!==this.id || proof.sequence!==s.drive ||
            s.sent || !live(stand) || s.book.tick-proof.tick>=lifetime ||
            !this.neighbours().some(t=>t.entityId===to)) return;
        // Two game-authored interpretations of the same visible event.
        const claim=this.id==='301'?1:-1;
        const result=signals.send(entity(to),channel,{...proof,claim});
        if (result.recipients) {
            s.sent=to;
            console.log('TOLD '+this.id+' '+to+' '+s.drive);
        }
    }
    onSignal({name,senderId,payload}) {
        const s=this.state;
        if (name!==channel || !listeners.includes(this.id) || !isSpeaker(senderId) ||
            !live(senderId) || !live(stand) || payload?.target!==stand || payload.kind!==kind ||
            payload.sequence!==s.drive || payload.tick!==s.when) return;
        if (accept(s.accounts,this.id,senderId,payload,s.book.tick,lifetime))
            console.log('HEARD '+this.id+' '+senderId+' '+s.drive);
    }
    score() {
        const s=this.state;
        if (s.accounts.sequence!==s.drive || !live(stand)) return 0;
        return opinion(s.accounts,s.book.tick,lifetime,source=>{
            if (s.policy===2) return .5;
            const other=source==='301'?'303':'301';
            return trustFor(s.book,s.policy===1?other:source);
        });
    }
    candidates() {
        const s=this.state;
        const out=[{action:'wait',target:this.id,facts:{score:1}}];
        if (!live(stand)) return out;
        if (isSpeaker(this.id)) {
            const proof=reportFor(s.book,stand);
            const age=s.book.tick-s.when;
            if (s.sent || proof?.sequence!==s.drive || age<(this.id==='301'?10:45) || age>=lifetime)
                return out;
            for (const t of this.neighbours()) {
                const other=t.entityId==='302'?'304':'302';
                const affinity=trustFor(s.book,s.preferAda?other:t.entityId);
                out.push({action:'tell',target:t.entityId,
                    facts:{score:.8*affinity+.2*(1-t.distance/talkRadius)}});
            }
        } else {
            const value=this.score();
            out.push({action:'approach',target:stand,facts:{score:Math.max(0,value)}});
            if (live('204')) out.push({action:'leave',target:'204',facts:{score:Math.max(0,-value)}});
        }
        return out;
    }
    fixedUpdate(dt) {
        const s=this.state, book=s.book;
        advanceMemory(book,book.tick+1);
        if (isSpeaker(this.id) && book.tick===s.when && live(stand)) {
            const seen=witnessEvent(book,{target:stand,sequence:s.drive,tick:s.when,kind},
                                    this.sense(4.5),4.5,0);
            console.log('OBSERVED '+this.id+' '+seen);
        }
        this.agent.tick(dt,()=>this.candidates(),this);
        s.brain=this.agent.snapshot();
        if (book.tick%15===0) console.log('SOCIAL '+JSON.stringify({
            id:this.id,tick:book.tick,drive:s.drive,sent:s.sent,reports:s.accounts.reports,
            choice:this.agent.inspection.selected?.action,score:this.score(),position:this.actor.transform.position
        }));
    }
    uiUpdate() {
        const s=this.state;
        if (input.pressed('raise_hunger')) s.policy=(s.policy+1)%3;
        if (input.pressed('raise_fatigue')) {
            s.preferAda=!s.preferAda;
            s.drive++;
            s.when=s.book.tick+2;
            s.sent=null;
        }
        const hud=ui.get('ai_workshop');
        if (this.id==='301') {
            if (input.pressed('hurt_guard') && live(stand)) entity(stand).destroy();
            if (!saves.busy) {
                if (input.pressed('save_game')) this.request=saves.save(slot);
                else if (input.pressed('load_game')) this.request=saves.load(slot);
            }
            if (hud) hud.get('title').text='MARKET   |   H trust: '+['Mara','Jo','equal'][s.policy]+
                '   T new event / swap friend   D remove stall   K save   L load\n'+
                'Mara says open. Jo says closed.   '+(this.request?saves.status(this.request)?.state??'':'');
        }
        if (!hud) return;
        const reports=s.accounts.sequence===s.drive?s.accounts.reports.length:0;
        const note=isSpeaker(this.id)?(s.sent?'told '+names[s.sent]:'no delivery'):
            reports+' accounts   |   confidence balance '+this.score().toFixed(2);
        hud.get('npc'+this.id).text=names[this.id]+'   |   '+note+'   |   '+
            (this.agent.inspection.selected?.action??'choosing');
    }
    presentationUpdate() {
        if (this.id==='301')
            world.setView({position:{x:0,y:0,z:25},rotation:{w:1,x:0,y:0,z:0}},60,
                          {projection:'orthographic',height:17,near:.01,far:100});
    }
    destroy() {
        this.agent?.dispose();
        this.sensor?.dispose();
        if (this.id==='301') world.clearView();
    }
}
