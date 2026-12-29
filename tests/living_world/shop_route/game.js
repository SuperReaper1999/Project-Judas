import {entity,input,saves,ui,world} from 'judas';
import {schedule,spacing} from './schedule.js';

const counter={x:0,y:0,z:-5};
export default class ShopRoute {
    constructor() {
        this.state={tick:0,near:true,last:0,keepClosed:false,bread:1,sold:0};
    }
    bind() {
        this.body=entity('301');
        this.agent=this.body.navigation;
        this.gate=entity('8000');
    }
    start() {
        this.bind();
        this.gate.renderVisible=false;
        if(!this.agent.setDestination(counter)) throw Error('Missing courier destination');
    }
    restore() {
        this.bind();
        const s=this.state,a=this.agent.state;
        if(a.stopped===s.near||!a.hasDestination||a.destination.x!==0||a.destination.z!==-5||
           s.bread+s.sold!==1) throw Error('Invalid courier continuation');
        this.gate.renderVisible=s.tick>=10;
        console.log('SHOP_RESTORE '+s.tick);
    }
    cameraX() {
        return this.state.tick>=28&&this.state.tick<52?spacing:0;
    }
    fixedUpdate() {
        const s=this.state,t=++s.tick;
        if(t===10) {
            if(!this.gate.setNavigationObstacle({enabled:true})) throw Error('Gate closure failed');
            this.gate.renderVisible=true;
        }
        // Slide the enabled obstacle off the lane. No settings edit, destination
        // refresh or synchronous path query is allowed to wake the courier.
        if(t===66&&!s.keepClosed)this.gate.transform={position:{x:-3.5,y:.8,z:3}};
        const slot=schedule(0,t,this.cameraX(),s.near,false,s.last);
        s.last+=slot.steps;
        if(slot.near!==s.near) {
            s.near=slot.near;
            this.agent.stopped=!s.near;
            this.body.character.enabled=s.near;
        }
        const a=this.agent.state,p=this.body.transform.position;
        const closed=t>=10&&(t<66||s.keepClosed);
        if(s.near&&!closed&&s.bread&&a.path.status==='complete'&&this.body.character.supported) {
            if(a.reached&&Math.hypot(p.x-counter.x,p.z-counter.z)<.22) {
                s.bread--;
                s.sold++;
            } else if(!this.body.character.displace({x:a.steering.x/60,y:0,z:a.steering.z/60})) {
                throw Error('Courier motor rejected movement');
            }
        }
        if([8,25,39,48,60,65,80,150,160].includes(t))
            console.log('SHOP '+JSON.stringify({...s,stopped:a.stopped,x:p.x,z:p.z,
                gateZ:this.gate.transform.position.z,status:a.path.status,revision:a.path.revision}));
    }
    uiUpdate() {
        if(input.pressed('raise_social'))this.state.keepClosed=true;
        if(!saves.busy) {
            if(input.pressed('save_game'))saves.save('shop');
            else if(input.pressed('load_game'))saves.load('shop');
        }
        const hud=ui.get('ai_workshop');
        if(!hud)return;
        hud.get('title').text='SHOP ROUTE   |   C keep gate closed   K save   L load';
        hud.get('status').text='Bread on cart '+this.state.bread+'   Delivered '+this.state.sold;
    }
    presentationUpdate() {
        world.setView({position:{x:this.cameraX()-3,y:10,z:15},rotation:{w:.973249,x:-.229753,y:0,z:0}},
            50,{projection:'orthographic',height:12,near:.1,far:90});
    }
}
