// Specialise calls to small, closed arithmetic helpers. All callees must
// be constant top-level functions in the same module. Walk their actual
// return expressions, never names or game-specific object shapes.
const miss=Symbol();
function need(ok) { if (!ok) throw miss; }
const arities=new Map([['abs',1],['sqrt',1],['sin',1],['cos',1],['floor',1],['ceil',1],
    ['trunc',1],['max',2],['min',2],['atan2',2]]);
const identifier=/^[a-zA-Z_$][a-zA-Z0-9_$]*$/;

// Reserve ids before emitting hoisted functions. A use before the module
// initialises a const still fails the live function check at the call site.
export function declareHelpers(ts,source,scope,name,ids,forward) {
    const env=new Map(scope);
    function register(key,node) {
        const entry=scope.get(key);
        if (!entry?.constant||entry.depth!==0||node.asteriskToken||
            node.modifiers?.some(m=>m.kind===ts.SyntaxKind.AsyncKeyword)||
            !node.body||node.parameters.length>6||node.getWidth()>768) return;
        for (const p of node.parameters)
            if (!ts.isIdentifier(p.name)||p.dotDotDotToken) return;
        let expr=node.body;
        const initializers=[];
        if (ts.isBlock(expr)) {
            const body=expr.statements;
            if (!body.length||body.length>6||!ts.isReturnStatement(body.at(-1))) return;
            for (const statement of body.slice(0,-1)) {
                if (!ts.isVariableStatement(statement)) return;
                const list=statement.declarationList;
                if (!(list.flags&ts.NodeFlags.Const)||(list.flags&ts.NodeFlags.Using)) return;
                for (const d of list.declarations) {
                    if (!ts.isIdentifier(d.name)||!d.initializer||initializers.length>=8) return;
                    initializers.push([d.name.text,d.initializer]);
                }
            }
            expr=body.at(-1).expression;
        }
        if (!expr) return;
        const code=name();
        const params=node.parameters.map(p=>p.name.text);
        const defaults=node.parameters.map(p=>!!p.initializer);
        entry.helper={code,expr,params,defaults,initializers,scope:env};
        ids.set(node,entry.helper);
        forward(code);
    }
    for (const s of source.statements) {
        if (ts.isFunctionDeclaration(s)&&s.name) register(s.name.text,s);
        if (!ts.isVariableStatement(s)||!(s.declarationList.flags&ts.NodeFlags.Const)) continue;
        for (const d of s.declarationList.declarations) {
            const n=d.initializer;
            if (ts.isIdentifier(d.name)&&n&&!n.name&&(ts.isArrowFunction(n)||ts.isFunctionExpression(n)))
                register(d.name.text,n);
        }
    }
}

export function specialiseCall(ts,call,env,site) {
    if (!ts.isIdentifier(call.expression)||!env.vars.get(call.expression.text)?.helper) return '';
    try { return emit(ts,call,env,site); }
    catch (error) {
        if (error!==miss) throw error;
        return '';
    }
}

// Imported functions and first-class references may not have an inline
// call site. Guard the same closed expressions on entry, after ordinary
// argument evaluation. The invocation already charged its own call step.
export function specialiseBody(ts,fn,outer) {
    if (!fn||outer?.depth!==0) return '';
    try { return emit(ts,null,outer,null,fn); }
    catch (error) {
        if (error!==miss) throw error;
        return '';
    }
}

function emit(ts,call,env,site,body=null) {
    const statements=[],guards=new Set(),active=new Set();
    const sources=new Map(),reads=new Map();
    let hops=0,peak=0,nodes=0,fields=0;
    function line(code,kind='number') {
        const id='v'+statements.length;
        statements.push('[[maybe_unused]] const '+(kind==='source'?'V &':'double ')+id+'='+code+';');
        return {kind,id};
    }
    function number(value) {
        if (value.kind==='source') return 'numericValue('+value.id+')';
        need(value.kind==='number');
        return value.id;
    }
    function slot(binding) {
        need(binding&&!binding.expr&&binding.depth<=env.depth);
        const frame=body?'parent':'frame';
        return 'slot('+frame+','+(env.depth-binding.depth)+','+binding.index+')';
    }
    function source(binding) {
        if (sources.has(binding)) return sources.get(binding);
        const value=line(slot(binding),'source');
        statements.push('if ('+value.id+'.type==Tag::Uninitialized) throw NumericMiss{};');
        sources.set(binding,value);
        return value;
    }
    // The plan contains no writes or calls to user code. A repeated
    // read of the same guarded data property can share its first result.
    function field(base,key,copied=false) {
        need(base?.kind==='source');
        const guard=base.id+',"'+key+'"'+(copied?',true':'');
        if (!reads.has(guard)) reads.set(guard,line('numericField('+guard+')','source'));
        return reads.get(guard);
    }
    function invoke(depth) {
        need(++hops<=12&&depth<=6);
        peak=Math.max(peak,depth);
    }
    function expression(n,scope,locals,depth) {
        need(++nodes<=256);
        const read=child=>expression(child,scope,locals,depth);
        const scalar=child=>number(read(child));
        if (ts.isParenthesizedExpression(n)) return read(n.expression);
        if (ts.isIdentifier(n)) {
            if (!locals) return source(scope.get(n.text));
            const value=locals.get(n.text);
            need(value);
            return value;
        }
        if (ts.isNumericLiteral(n)) {
            const v=Number(n.text);
            need(Number.isFinite(v));
            return line(String(v)+(Number.isInteger(v)&&!String(v).includes('e')?'.0':''));
        }
        if (ts.isPrefixUnaryExpression(n)) {
            need(n.operator===ts.SyntaxKind.MinusToken||n.operator===ts.SyntaxKind.PlusToken);
            return line((n.operator===ts.SyntaxKind.MinusToken?'-':'+')+scalar(n.operand));
        }
        if (ts.isBinaryExpression(n)) {
            const op=n.operatorToken.getText();
            need(['+','-','*','/','%'].includes(op));
            const left=scalar(n.left),right=scalar(n.right);
            return line(op==='%'?'std::fmod('+left+','+right+')':left+op+right);
        }
        if (ts.isPropertyAccessExpression(n)) {
            need(!ts.isOptionalChain(n)&&ts.isIdentifier(n.name)&&identifier.test(n.name.text));
            const base=read(n.expression),key=n.name.text;
            ++fields;
            if (base.kind==='record') {
                if (base.members.has(key)) return base.members.get(key);
                return field(base.copied,key,true);
            }
            return field(base,key);
        }
        if (ts.isObjectLiteralExpression(n)) {
            need(n.properties.length&&n.properties.length<=8);
            let members=new Map(),copied;
            for (const prop of n.properties) {
                if (ts.isSpreadAssignment(prop)) {
                    need(prop===n.properties[0]);
                    const base=read(prop.expression);
                    if (base.kind==='record') {
                        members=new Map(base.members);
                        copied=base.copied;
                    } else {
                        need(base.kind==='source');
                        statements.push('guardNumericSpread('+base.id+');');
                        copied=base;
                    }
                    continue;
                }
                need(ts.isPropertyAssignment(prop)||ts.isShorthandPropertyAssignment(prop));
                const name=prop.name;
                need(ts.isIdentifier(name)&&identifier.test(name.text)&&name.text!=='__proto__');
                members.set(name.text,line(scalar(prop.initializer??name)));
            }
            need(members.size<=8);
            return {kind:'record',members,copied};
        }
        need(ts.isCallExpression(n)&&!ts.isOptionalChain(n));
        const target=n.expression;
        if (ts.isPropertyAccessExpression(target)) {
            need(ts.isIdentifier(target.expression)&&target.expression.text==='Math'&&
                !scope.has('Math')&&!locals?.has('Math'));
            const method=target.name.text,argc=n.arguments.length;
            need(method==='hypot'?argc>=1&&argc<=6:arities.get(method)===argc);
            guards.add('intrinsicMath(c,"Math.'+method+'")');
            const args=n.arguments.map(scalar);
            invoke(depth+1);
            if (method==='hypot') {
                let result='std::abs('+args[0]+')';
                for (const arg of args.slice(1)) result='std::hypot('+result+','+arg+')';
                return line(result);
            }
            if (method==='min'||method==='max')
                return line('numericExtremum('+args.join(',')+','+(method==='max')+')');
            return line('std::'+method+'('+args.join(',')+')');
        }
        need(ts.isIdentifier(target)&&!locals?.has(target.text));
        const binding=scope.get(target.text),fn=binding?.helper;
        need(fn&&fn.params.length===n.arguments.length&&!active.has(fn));
        guards.add('helperCode('+slot(binding)+','+fn.code+')');
        const args=n.arguments.map(read);
        invoke(depth+1);
        return expand(fn,args,depth+1);
    }
    function expand(fn,args,depth) {
        active.add(fn);
        const bindings=new Map(fn.params.map((name,i)=>[name,args[i]]));
        // Even an unused default can run code. A missing or undefined
        // argument must execute the ordinary parameter initializers.
        for (let i=0;i<args.length;++i) if (fn.defaults[i]&&args[i].kind==='source')
            statements.push('if ('+args[i].id+'.none()) throw NumericMiss{};');
        // Mark all locals before reading any initializer. This preserves
        // lexical shadowing and declines a temporal dead zone read.
        for (const [key] of fn.initializers) {
            need(!bindings.has(key));
            bindings.set(key,null);
        }
        for (const [key,value] of fn.initializers)
            bindings.set(key,expression(value,fn.scope,bindings,depth));
        const value=expression(fn.expr,fn.scope,bindings,depth);
        active.delete(fn);
        return value;
    }
    if (body?.params.length) guards.add('args.size()>='+body.params.length);
    const out=body?expand(body,body.params.map((_,i)=>({kind:'source',id:'args['+i+']'})),0):
        expression(call,env.vars,null,0);
    // Leave ordinary scalar-only calls to the independent body optimiser.
    need((fields>=2||out.kind==='record')&&statements.length<=128);
    // A dynamic spread may contain more fields than the helper reads.
    // It must stay internal or the ordinary body must materialise it.
    need(!out.copied);
    let result;
    if (out.kind==='record') {
        result='numericRecord(c,{'+[...out.members].map(([key,v])=>'{"'+key+'",'+number(v)+'}').join(',')+'})';
    } else {
        // An unexamined input might need coercion. Only return numbers
        // actually computed by the helper.
        need(out.kind==='number');
        result='V('+out.id+')';
    }
    // All reads are of ordinary data, all intermediates are unobservable.
    // No JS calls or writes before commit, including on a late guard miss.
    if (hops) guards.add('c.depth+'+peak+'<=Context::maxDepth&&c.limit-c.ticks>='+hops);
    return `if (${[...guards].join('&&\n    ')||'true'}) {
    try {
        ${statements.join('\n        ')}
        ${hops?'c.ticks+='+hops+';':''}
        ${body?'':'c.at('+site+');'}
        return ${result};
    } catch (const NumericMiss &) {}
}
`;
}
