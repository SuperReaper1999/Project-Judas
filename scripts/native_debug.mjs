// Authoring builds only. Index the compiler's lexical slots rather than
// materialising a dictionary on every statement. Even a detached debugger
// must not alter the frame layout, evaluate an import getter or call JS.
import {sourcePosition} from './native_generators.mjs';

export function debugSites({node,label,record,payload,local,depth,name,parts,literal}) {
    const layouts=new Map();
    function layout() {
        const fields=[];
        // Show the nearest lexical bindings first if the snapshot is full.
        const names=[...local].sort((a,b)=>b[1].depth-a[1].depth);
        for (const [raw,binding] of names) {
            if (binding.expr||binding.internal||raw.startsWith('#')) continue;
            const key=raw==='<this>'?'this':raw==='<new.target>'?'new.target':raw;
            if (key.startsWith('<')) continue;
            fields.push('{'+literal(key)+','+(depth()-binding.depth)+','+binding.index+'}');
            if (fields.length===256) break;
        }
        if (!fields.length) return 'nullptr';
        const body=fields.join(',');
        if (!layouts.has(body)) {
            const id=name();
            parts.push('static constexpr DebugName '+id+'[]={'+body+',{nullptr,0,0}};');
            layouts.set(body,id);
        }
        return layouts.get(body);
    }
    function coords(n) {
        const p=sourcePosition(n.getSourceFile(),n.getStart());
        return (p.line+1)+','+(p.character+1);
    }
    return {
        point(n,force=false) {
            return 'debug.point(frame,'+layout()+','+coords(n)+(force?',true':'')+')';
        },
        frame(body) {
            return 'DebugActivation debug(c,'+literal(record.path)+','+literal(label)+
                ',std::string_view('+payload+','+Buffer.byteLength(record.source)+'),'+coords(node)+');\n'+
                'try {\n'+body+'} catch (Fault &failure) { debug.raised(failure); throw; }\n';
        }
    };
}
