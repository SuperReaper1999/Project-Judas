export function timestamps() {
    const when=new Date('2024-02-29T08:07:06.345+01:30');
    const copy=new Date(when);
    const before=[when.getTime(),+when,when.getUTCFullYear(),when.getUTCMonth(),
        when.getUTCDate(),when.getUTCDay(),when.getUTCHours(),when.getUTCMinutes(),
        when.getUTCSeconds(),when.getUTCMilliseconds()];
    when.setUTCFullYear(2025);
    when.setUTCMinutes(-1,14,99);
    const sent=JSON.stringify({when,copy});
    const restored=JSON.parse(sent, (key,v)=> key==='when'?new Date(v):v);
    return [before,when.toISOString(),copy.toISOString(),copy.toUTCString(),copy instanceof Date,
        Object.prototype.toString.call(copy),copy.valueOf(),sent,+restored.when,typeof Date(),
        Number.isFinite(Date.now()),Number.isFinite(+new Date())];
}

export function datesAndOffsets() {
    const values=['1970','1999-12','2020-04-05','2001-09-09T01:46:40.123456Z',
        '2024-02-28T23:59:59.999-02:30','0000-01-01T00:00Z','-000001-01-01T00:00:00.000Z',
        'invalid','2024-13-01'];
    const negative=new Date(-1);
    const year=new Date(Date.UTC(99,12,1));
    const broken=new Date(NaN);
    let error;
    try { broken.toISOString(); } catch(e) {error=e.name;}
    const invalid=[broken.toJSON(),String(broken), Number.isNaN(broken.getTime()),error];
    const fixed=broken.setUTCFullYear(2002,1,4);
    return [values.map(s=>Date.parse(s)),negative.toISOString(),negative.getUTCMilliseconds(),
        year.toISOString(), invalid,fixed,broken.toISOString(),
        new Date(8640000000000000).toISOString(),Number.isNaN(+new Date(8640000000000001))];
}

export function localCalendar() {
    const d=new Date(2020,6,25,13,12,11,10);
    const local=[d.getFullYear(),d.getMonth(),d.getDate(),d.getDay(),d.getHours(),d.getMinutes(),
        d.getSeconds(),d.getMilliseconds(),d.getTimezoneOffset(),d.toString(),d.toLocaleString()];
    const parsed=+new Date('2020-07-25T13:12:11.010');
    const stamp=d.setMonth(8,1);
    d.setDate(0);
    d.setHours(25,1,2,3);
    return [local,parsed,stamp,d.toDateString(),d.toTimeString(),d.toISOString(),d.getYear()];
}

export function calendarText() {
    const stamps=[0,-1000,Date.UTC(2024,2,10,4,15,20),Date.UTC(2024,10,3,7,45,14)];
    const gap=new Date(2024,2,10,3,30);
    const overlap=new Date(2024,10,3,1,30);
    return [stamps.map(value=>{
        const date=new Date(value);
        return [Date.parse(date.toString()),Date.parse(date.toUTCString()),
            Date.parse(date.toDateString()),Object.is(date.getTimezoneOffset(),-0)];
    }),gap.toISOString(),overlap.toISOString()];
}
