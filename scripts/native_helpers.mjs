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
            !node.body||node.parameters.length>6||node.getWidth()>768) return;
        for (const p of node.parameters)
            if (!ts.isIdentifier(p.name)||p.initializer||p.dotDotDotToken) return;
        let expr=node.body;
        if (ts.isBlock(expr)) {
            if (expr.statements.length!==1||!ts.isReturnStatement(expr.statements[0])) return;
            expr=expr.statements[0].expression;
        }
        if (!expr) return;
        const code=name();
        entry.helper={code,expr,params:node.parameters.map(p=>p.name.text),scope:env};
        ids.set(node,code);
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

function emit(ts,call,env,site) {
    const statements=[],guards=new Set(),active=new Set();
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
        return 'slot(frame,'+(env.depth-binding.depth)+','+binding.index+')';
    }
    function source(binding) {
        const value=line(slot(binding),'source');
        statements.push('if ('+value.id+'.type==Tag::Uninitialized) throw NumericMiss{};');
        return value;
    }
    function invoke(depth) {
        need(++hops<=12&&depth<=6);
        peak=Math.max(peak,depth);
    }
    function expression(n,scope,locals,depth) {
        need(++nodes<=96);
        const read=child=>expression(child,scope,locals,depth);
        const scalar=child=>number(read(child));
        if (ts.isParenthesizedExpression(n)) return read(n.expression);
        if (ts.isIdentifier(n)) {
            if (!locals) return source(scope.get(n.text));
            need(locals.has(n.text));
            return locals.get(n.text);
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
                need(base.members.has(key));
                return base.members.get(key);
            }
            need(base.kind==='source');
            return line('numericField('+base.id+',"'+key+'")','source');
        }
        if (ts.isObjectLiteralExpression(n)) {
            need(n.properties.length&&n.properties.length<=8);
            const members=new Map();
            for (const prop of n.properties) {
                need(ts.isPropertyAssignment(prop)||ts.isShorthandPropertyAssignment(prop));
                const name=prop.name;
                need(ts.isIdentifier(name)&&identifier.test(name.text)&&name.text!=='__proto__'&&!members.has(name.text));
                members.set(name.text,line(scalar(prop.initializer??name)));
            }
            return {kind:'record',members};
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
        active.add(fn);
        const bindings=new Map(fn.params.map((name,i)=>[name,args[i]]));
        const value=expression(fn.expr,fn.scope,bindings,depth+1);
        active.delete(fn);
        return value;
    }
    const out=expression(call,env.vars,null,0);
    // Leave ordinary scalar-only calls to the independent body optimiser.
    need(fields>=2||out.kind==='record');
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
    return `if (c.depth+${peak}<=Context::maxDepth&&c.limit-c.ticks>=${hops}&&
    ${[...guards].join('&&\n    ')}) {
    try {
        ${statements.join('\n        ')}
        c.ticks+=${hops};
        c.at(${site});
        return ${result};
    } catch (const NumericMiss &) {}
}
`;
}
