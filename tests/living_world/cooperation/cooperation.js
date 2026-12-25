// One addressed job, one contribution per partner per simulation tick.
// Keep the terminal row until the game retires this job ID.
function check(ok) {
    if (!ok) throw Error('Invalid cooperation request or checkpoint');
}
const key=id=>typeof id==='string' && /^[a-zA-Z0-9_.:-]{1,64}$/.test(id);
const time=t=>Number.isSafeInteger(t) && t>=0;
export function offer(id,from,to,start,until,cost) {
    check(key(id) && key(from) && key(to) && from!==to && time(start) &&
          time(until) && until>start && time(cost) && cost>0 && cost<=65535 && cost<=until-start);
    return {version:1,id,from,to,start,until,cost,status:'offered',progress:0,last:null,ended:null};
}
export function restoreJob(data,terms,now) {
    const j=offer(terms.id,terms.from,terms.to,terms.start,terms.until,terms.cost);
    check(data && time(now) && now>=j.start && data.version===1 && data.id===j.id &&
          data.from===j.from && data.to===j.to && data.start===j.start &&
          data.until===j.until && data.cost===j.cost);
    const {progress,status,last,ended}=data;
    check(time(progress) && progress<=j.cost && (status==='done')===(progress===j.cost));
    check(progress===0 ? last===null :
        time(last) && last>=j.start+progress-1 && last<=now && last<j.until);
    if (status==='offered' || status==='accepted') check(ended===null && now<j.until);
    else {
        check(time(ended) && ended>=j.start && ended<=now && (last===null || last<=ended));
        if (status==='expired') check(ended===j.until);
        else check(['done','declined','cancelled'].includes(status) && ended<j.until);
    }
    if (status==='offered' || status==='declined') check(progress===0);
    if (status==='done') check(last===ended);
    return {...j,progress,status,last,ended};
}
export const pending=j=>j?.status==='offered' || j?.status==='accepted';
export function maintain(j,tick,available) {
    if (!pending(j)) return;
    check(time(tick) && tick>=(j.last??j.start));
    if (tick>=j.until || !available) {
        j.status=tick>=j.until?'expired':'cancelled';
        j.ended=Math.min(tick,j.until);
    }
}
export function reply(j,id,who,accept,tick) {
    if (j?.status!=='offered' || j.id!==id || j.to!==who || typeof accept!=='boolean' ||
        !time(tick) || tick<j.start || tick>=j.until) return false;
    j.status=accept?'accepted':'declined';
    if (!accept) j.ended=tick;
    return true;
}
// The caller checks the resource lease and current physical presence before credit.
export function contribute(j,id,from,to,tick) {
    if (j?.status!=='accepted' || j.id!==id || j.from!==from || j.to!==to ||
        !time(tick) || tick<j.start || tick>=j.until || (j.last!==null && tick<=j.last)) return false;
    j.last=tick;
    if (++j.progress!==j.cost) return false;
    j.status='done';
    j.ended=tick;
    return true;
}
