export default class {
    constructor() { this.state = {}; }
    start() {
        globalThis.retirements = 0;
        globalThis.testAI = globalThis.__judas('aiCreate', JSON.stringify({actions: [{id: 'idle'}]}),
                                              'ownership control', () => globalThis.retirements++);
    }
}
