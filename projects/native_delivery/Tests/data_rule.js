// Meal affordability, as in Willow Town. Both formulas come from scene data.
import {scripts, console} from 'judas';

export const properties = {
    price: {type:'string', default:''},
    eligible: {type:'string', default:''}
};

export default class MealCounter {
    constructor({properties}) {
        this.rules = properties;
        this.state = {coins:5, stock:3, meals:0};
    }
    start() {
        const s = this.state;
        const price = scripts.rule(this.rules.price, 3, 1);
        const decisions = [];
        for (const open of [false, true, true, true]) {
            const allowed = scripts.rule(this.rules.eligible, open, s.stock, s.coins, price);
            decisions.push(allowed);
            if (allowed === true && typeof price === 'number' && price > 0) {
                s.coins -= price;
                s.stock--;
                s.meals++;
            }
        }
        let touched = false;
        const trap = {valueOf() { touched = true; return 1; },
                      toString() { touched = true; return 'true'; }};
        const errors = [scripts.rule('globalThis'), scripts.rule('true || (1/0 > 0)'),
            scripts.rule('$1', 1), scripts.rule('$0', trap), scripts.rule(trap),
            scripts.rule('$0', Infinity), scripts.rule('1'.repeat(513)),
            scripts.rule('1' + String.fromCharCode(0) + '2')];
        console.log('MEALS ' + JSON.stringify({price, decisions, state:s, errors, touched,
            recovered:scripts.rule('!$0 && $1 == 1', false, s.coins), faults:scripts.faults().length}));
    }
}
