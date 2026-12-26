import {entity,input,ui} from 'judas';
import FieldGate from './gate.js';
import {capacity} from './harvest.js';
import {speed} from './schedule.js';
import {goods,restore as restoreSettlement} from './settlement.js';
import {market,settle,restore as restoreLot} from './barter.js';
import {createPlan,advancePlan,completeStep} from './goals.js';
import {createMemory,advanceMemory,deliver,trustFor} from './memory.js';
import {option} from './routine.js';

const west='301',central='1301',lotId='west-central',berths=['8101','8102'],due=1800;
const terms=[{id:lotId,recipient:central,priority:.95,steps:1,due}];
const valid=ok=>{if(!ok)throw Error('Inconsistent mill exchange');};

export default class MillExchange extends FieldGate {
    start() {
        this.state.follow=true;
        this.state.order={lot:market(lotId,west,central,due),departure:null,dispute:null};
        super.start();
    }
    restore() {
        const s=this.state,o=s.order;
        o.lot=restoreLot(o.lot,lotId,west,central,due);
        const p=o.lot;
        valid(typeof s.follow==='boolean'&&p.tick===s.tick&&!p.spent&&!p.relief);
        valid(o.departure===null||(Number.isSafeInteger(o.departure)&&o.departure>=600&&
            o.departure<due&&o.departure<=p.tick&&[0,1].every(i=>{
                const first=s.rows[i].town.lots[0].receipt;
                return first!==null&&first<=o.departure;
            })));
        valid(o.dispute===null||(Number.isSafeInteger(o.dispute)&&o.dispute>=0&&o.dispute<due&&
            o.dispute<=p.tick&&p.accepted===null));
        valid(p.accepted===null||(o.departure!==null&&p.accepted>o.departure));
        super.restore();
    }
    restoreTown(i,data) {
        const paid=this.state.order.lot.receipt!==null;
        return restoreSettlement(data,Number(paid&&i===0),Number(paid&&i===1));
    }
    bind(loading) {
        super.bind(loading);
        const o=this.state.order;
        for(let i=0;i<2;i++) {
            const r=this.state.rows[i];
            if(loading)valid(r.near&&r.requiresDetail===true);
            r.requiresDetail=true;
            this.targets[i][berths[i]]=entity(berths[i]).transform.position;
        }
        // The dated events are authoritative. Rebuild derived trust and commitment
        // without replaying the grain transfer when opening a disk slot.
        this.plan=createPlan(west,terms);
        this.book=createMemory(central,1,36000);
        deliver(this.book,1,west,'helped',.50);
        if(o.dispute!==null){
            advanceMemory(this.book,o.dispute);
            deliver(this.book,2,west,'missed',-.8);
        }
        if(o.lot.receipt!==null)this.acknowledge(o.lot.receipt);
        advanceMemory(this.book,o.lot.tick);
        advancePlan(this.plan,o.lot.tick);
    }
    acknowledge(tick) {
        advancePlan(this.plan,tick);
        valid(completeStep(this.plan,lotId,0));
        advanceMemory(this.book,tick);
        deliver(this.book,3,west,'traded',.2);
    }
    timber(i) {
        // Each local grain receipt paid one timber to that grower.
        const local=goods(this.state.rows[i].town).sent;
        const swap=Number(this.state.order.lot.receipt!==null);
        return local+(i===0?swap:-swap);
    }
    funded() {
        const [seller,buyer]=this.state.rows;
        return seller.town.vale.stock>1 && buyer.town.vale.stock<capacity && this.timber(1)>0;
    }
    atBerth(i) {
        const person=this.people[i][0],p=person.body.transform.position,b=this.targets[i][berths[i]];
        return person.motor.supported&&Math.abs(p.y-b.y-.74)<.15&&Math.hypot(p.x-b.x,p.z-b.z)<.12;
    }
    options(i,j,town) {
        const {lot,departure}=this.state.order;
        if(j!==0||i>1||departure===null||lot.receipt!==null||lot.tick+1>=due)
            return super.options(i,j,town);
        const list=[option('wait',i===0?west:central,.40)];
        if(!this.atBerth(i))list.push(option('travel',berths[i],.85));
        else if(this.atBerth(1-i)&&this.funded())list.push(option('trade',lotId,i===0?this.plan.goals[0].priority:
            Math.max(0,.20+trustFor(this.book,west))));
        return list;
    }
    updateCamera() {
        if(!this.state.follow){super.updateCamera();return;}
        const x=Math.max(0,this.people[0][0].body.transform.position.x);
        this.state.x+=Math.max(-speed,Math.min(speed,x-this.state.x));
    }
    fixedUpdate() {
        const s=this.state,o=s.order,p=o.lot;
        if(o.departure===null&&p.tick>=600&&p.tick+1<due&&this.funded()&&
            s.rows[0].town.lots[0].receipt!==null)o.departure=p.tick;
        super.fixedUpdate();
        const t=s.tick;
        advanceMemory(this.book,t);
        advancePlan(this.plan,t);
        const arrived=[this.atBerth(0),this.atBerth(1)];
        const together=arrived.every(Boolean);
        const agree=[0,1].map(i=>{
            const choice=s.rows[i].choices[0];
            return together&&o.departure!==null&&this.funded()&&choice?.action==='trade'&&
                choice.target===lotId&&(i===0||trustFor(this.book,west)>.20);
        });
        const previous=p.accepted;
        if(settle(p,lotId,t,agree,arrived)){
            s.rows[0].town.vale.stock--;
            s.rows[1].town.vale.stock++;
            this.acknowledge(t);
            this.logMeeting('MILL_EXCHANGED');
        } else if(previous!==p.accepted)this.logMeeting('MILL_AGREED');
    }
    logMeeting(event) {
        console.log(event+' '+JSON.stringify({tick:this.state.tick,
            participants:[0,1].map(i=>({id:this.state.rows[i].id,choice:this.state.rows[i].choices[0],
                pos:this.people[i][0].body.transform.position,supported:this.people[i][0].motor.supported,
                grain:this.state.rows[i].town.vale.stock,timber:this.timber(i)}))}));
    }
    report() {
        super.report();
        console.log('EXCHANGE '+JSON.stringify({order:this.state.order,plan:this.plan,book:this.book,
            timber:[this.timber(0),this.timber(1)],arrived:[this.atBerth(0),this.atBerth(1)]}));
    }
    uiUpdate() {
        const o=this.state.order,p=o.lot;
        if(input.pressed('follow_delivery'))this.state.follow=!this.state.follow;
        if(input.pressed('autopilot'))this.state.follow=false;
        if(input.pressed('dispute_terms')&&o.dispute===null&&p.accepted===null&&p.tick<due){
            o.dispute=p.tick;
            deliver(this.book,2,west,'missed',-.8);
        }
        super.uiUpdate();
        const hud=ui.get('ai_workshop');
        if(!hud)return;
        const status=p.receipt!==null?'Exchanged':p.tick>=due?'Expired':
            o.dispute!==null?(this.atBerth(0)&&this.atBerth(1)?'Central declines':'Disputed terms'):p.accepted!==null?'Agreed':
            o.departure!==null?'Meeting at Central':'Awaiting surplus';
        const [w,c]=this.state.rows;
        hud.get('title').text='MILL EXCHANGE   |   '+status+'   |   Grain / timber   West '+
            w.town.vale.stock+'/'+this.timber(0)+'   Central '+c.town.vale.stock+'/'+this.timber(1)+
            '\nSpace follow   H dispute   A tour   C detail   T frost   D gate   F inspect   K/L save/load   R restart';
    }
}
