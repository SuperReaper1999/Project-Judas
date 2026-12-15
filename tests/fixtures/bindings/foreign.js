export default class {
    constructor() { this.state = {rejected: 0, retirements: 0}; }
    start() {
        for (const op of ['aiInspect', 'aiSnapshot', 'aiDispose', 'aiDue', 'aiTick', 'aiRestore', 'aiFinish']) {
            try {
                globalThis.__judas(op, globalThis.testAI, op === 'aiFinish' ? 'success' : .1, '[]');
            } catch (error) {
                if (error.name !== 'TypeError' || error.message !== 'AI: stale or foreign AI agent') throw error;
                this.state.rejected++;
            }
        }
    }
    fixedUpdate() { this.state.retirements = globalThis.retirements; }
}
