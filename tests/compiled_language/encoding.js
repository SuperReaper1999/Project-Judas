export function binaryText() {
    const data=Uint8Array.of(0,255,128,32,127,251,255);
    const url={alphabet:'base64url',omitPadding:true};
    const plain=data.toBase64();
    const hex=data.toHex();
    const unpadded=data.toBase64(url);
    const raw=String.fromCharCode(...data);
    const ascii=btoa(raw);
    const parsed=atob(' \n'+ascii.slice(0,3)+'\t'+ascii.slice(3)+'\r');
    return [plain,hex,unpadded,ascii,parsed===raw,atob('YWI'),
        [...Uint8Array.fromHex(hex.toUpperCase())],
        [...Uint8Array.fromBase64(plain)],
        [...Uint8Array.fromBase64(unpadded,url)],
        new Uint8Array(data.buffer,1,2).toHex(),Uint8Array.of().toBase64()];
}

export function binarySlices() {
    const log=[];
    for (const size of [0,1,2,3,4,5,6,7,8]) {
        const bytes=new Uint8Array(size).fill(88);
        for (const s of ['YWJjZGVmZw==',' Y WJj  ZG  V m  Z w  ','YQ==','Zg','Zm8=']) {
            const result=bytes.setFromBase64(s);
            log.push([result.read,result.written,bytes.toHex()]);
        }
        const result=bytes.setFromHex('01ab2cFF');
        log.push([result,bytes.toHex()]);
    }
    return log;
}

export function binaryErrors() {
    const log=[];
    const bytes=Uint8Array.of(0,0,0,0,0,0);
    const strict={lastChunkHandling:'strict'};
    const partial={lastChunkHandling:'stop-before-partial'};
    for (const s of ['','AAAA','YQ==','YQ=','YQ','Y','YQ==x','YWJj  b','YR==',
            'YWI','YWJ=','+w==','-w==','A=AB','Z g = =','YWJj *']) {
        const row=[];
        for (const options of [undefined,strict,partial]) {
            bytes.fill(0);
            try {const r=bytes.setFromBase64(s,options); row.push([r.read,r.written,bytes.toHex()]);}
            catch (e) {row.push([e.name,bytes.toHex()]);}
        }
        log.push(row);
    }
    for(const f of [()=>btoa('☃'),()=>atob('Y'),()=>atob('ä'),()=>atob('*'),
        ()=>Uint8Array.fromHex('abc'),()=>Uint8Array.fromHex('gg'),
        ()=>Uint8Array.fromBase64('a'),()=>Uint8Array.fromBase64(16),
        ()=>Uint8Array.fromBase64('abcd',{alphabet:'test'}),
        ()=>bytes.toBase64(null),()=>bytes.setFromBase64('',{lastChunkHandling:1}),
        ()=>Uint8Array.prototype.toHex.call(new Int8Array(1)),
        ()=>new Uint8Array(bytes.buffer.sliceToImmutable()).setFromHex('00')]) {
        try { f();log.push('ok'); } catch (e) {log.push([e.name,e.code]);}
    }
    return log;
}

export function binaryOptions() {
    const log=[];
    const b=new ArrayBuffer(8,{maxByteLength:10});
    const view=new Uint8Array(b);
    const result=view.setFromBase64('YWJjZGVm',{
        get alphabet(){log.push('alphabet');b.resize(4);return 'base64';},
        get lastChunkHandling(){log.push('chunk');return 'loose';}
    });
    const str=view.toBase64({
        get alphabet(){log.push('alphabet2');return 'base64';},
        get omitPadding(){log.push('pad');b.resize(3);return true;}
    });
    try {view.setFromHex('11ff??');} catch(e) {log.push(e.name);}
    const stored=view.toHex();
    try {view.toBase64({get alphabet(){b.transfer();return 'base64';}});}
    catch(e) {log.push(e.name);}
    return [log,result,str,stored];
}

export function binaryRoundTrips() {
    let checksum=0;
    for (let n=0;n<=64;n++) {
        const src=Uint8Array.from({length:n},(_,i)=>(61*i+19*n)&255);
        const hex=src.toHex();
        const round=Uint8Array.fromHex(hex).toBase64();
        const latin=String.fromCharCode(...src);
        if (btoa(latin)!==round||atob(round)!==latin) throw Error('Latin-1 mismatch');
        for (const alphabet of ['base64','base64url']) {
            for (const omitPadding of [false,true]) {
                const text=src.toBase64({alphabet,omitPadding});
                const data=Uint8Array.fromBase64(text,{alphabet});
                if (data.toHex()!==hex) throw Error('byte roundtrip '+n);
                checksum=(checksum+text.length+data.length)|0;
            }
        }
    }
    return checksum;
}
