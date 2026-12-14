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

export function calendarInputs() {
    const values=['12/31/49','12/31/50','1/2/2000','3/4/2001 1:05:09 pm',
        'Thu, 01 Jan 1970 00:00:00 GMT','15 december 2024 6:45 EST',
        '01-Feb-2004 03:04 UTC','Jan 01 2020 12:30:00 GMT+0530 (local)',
        '2024-02-29T24:00Z','2024-02-29t24:00z','2024-02-29T24:01Z',
        '2024-12-31T23:59:59.987654321Z','2024-12-31T23:59:59.9876543210Z',
        '2024-02-01T09:20:30,100Z','08:05:00,2004','2024275760 01:20:45.123-03',
        '2024-01-01T12:00+01','2024-01-01T12:00−01:30','-000000-01-01',
        '2000 (nested (ok))','2000 (unterminated','(missing)','(invalid) )',
        '2024-05-01\0junk','2000'+' '.repeat(123)+'ignored'];
    const date=new Date(1704070867000);
    values.push(date.toLocaleString(),date.toLocaleDateString());
    return values.map(x=>[Date.parse(x),+new Date(x)]);
}

export function calendarBoundaries() {
    const values=[-8640000000000000,-62167219200000,-1,0,8640000000000000].map(time=>{
        const d=new Date(time);
        return [d.toString(),d.getMinutes(),d.getSeconds(),d.getTimezoneOffset(),d.toISOString()];
    });
    const edge=['-271821-04-19T23:00-0100','+275760-09-13T00:00-0100',
        '-271821-04-20T00:00+0100','+275760-09-13T01:00+0100'];
    return [values,edge.map(t=>[Date.parse(t),+new Date(t)]),
        Date.UTC(-271821,-1,1,0,1234567),Date.UTC(2024,1,29,-25,60)];
}

export function calendarConversions() {
    const log=[],date=new Date(123456789);
    const field=value=>({valueOf(){log.push([value,+date]);date.setTime(log.length);return value;}});
    const utc=Date.UTC(field(2025),field(NaN),field(5));
    const local=new Date(field(2020),field(Infinity),field(1));
    const year=date.setYear(field(37));
    const month=date.setMonth(field(NaN),field(15));
    const afterMonth=+date;
    const full=date.setUTCFullYear(field(2026),field(0),field(2));
    const empty=date.setUTCDate();
    const recover=date.setUTCFullYear(2000);
    return [utc,+local,year,month,afterMonth,full,empty,recover,log];
}
