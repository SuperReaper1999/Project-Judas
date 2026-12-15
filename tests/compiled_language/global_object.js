// Shared script state belongs to the current global object, including when
// the read happens via an alias or a second function.
function advance() {
    globalThis.nativeCounter += 1;
}
export function sharedGlobals() {
    const self = globalThis;
    const descriptor = Object.getOwnPropertyDescriptor(self, 'globalThis');
    try {
        self.nativeCounter = 41;
        advance();
        const key = 'nativeCounter';
        return [self === self.globalThis, self.Array === Array,
                descriptor.value === self, descriptor.enumerable, descriptor.writable,
                descriptor.configurable, Object.keys(self).includes('Array'),
                Object.keys(self).includes(key), globalThis[key], delete self[key], key in self];
    } finally {
        delete self.nativeCounter;
    }
}
export function shadowedGlobal() {
    const globalThis = { local: 4 };
    return globalThis.local;
}

// Reading the global receiver can itself run script. A forwarding fast path
// must never repeat that read when the method lives on a prototype.
export function forwardedReceiver() {
    const root = globalThis;
    const descriptor = Object.getOwnPropertyDescriptor(root, 'globalThis');
    let reads = 0;
    const receiver = Object.create({total(base, ...args) { return this.bias + base + args.length; }});
    receiver.bias = 7;
    const forward = (base, ...args) => globalThis.total(base, ...args);
    try {
        Object.defineProperty(root, 'globalThis', {configurable: true, get() { reads++; return receiver; }});
        return [forward(10, 1, 2), reads];
    } finally {
        Object.defineProperty(root, 'globalThis', descriptor);
    }
}
