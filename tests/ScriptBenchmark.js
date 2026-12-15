// The historical disabled-debug-hook workload.
export function run() {
    let a=1;
    for (let i=0;i<15000;i++) a=(a*1.00001+i)%9973;
    return a;
}
