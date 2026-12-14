// Speculate only after the ordinary emitter has validated the whole body.
// This subset cannot call authored code. Buffer writes stay local until the
// last bounds, intrinsic and instruction checks have succeeded. A miss runs
// the ordinary compiled function, including its precise source locations.
const decline=Symbol();
function accept(test) { if (!test) throw decline; }
const compare=new Set(['<','<=','>','>=','===','!==','==','!=']);
const math=new Map([['sin',1],['cos',1],['tan',1],['sqrt',1],['abs',1],['floor',1],['ceil',1],
    ['trunc',1],['atan2',2],['hypot',2],['max',2],['min',2]]);

export function numericBody(ts,node,outer) {
    if (!(ts.isFunctionDeclaration(node)||ts.isFunctionExpression(node)||ts.isArrowFunction(node))||
        !node.body||node.asteriskToken||node.parameters.length>8||node.getWidth()>16384) return '';
    try {
        return lower(ts,node,outer);
    } catch (e) {
        if (e!==decline) throw e;
        return '';
    }
}

// Fold a non-escaping dense mapping into a numeric consumer. The callback
// shares the same arithmetic emitter as standalone functions. Only stable
// lexical slots and ordinary own data can be read speculatively.
export function numericSpread(ts,call,outer,depth,site,ordinary) {
    const target=call.expression;
    if (!ts.isPropertyAccessExpression(target)||!ts.isIdentifier(target.expression)||
        target.expression.text!=='Math'||outer.vars.has('Math')||!['min','max','hypot'].includes(target.name.text)||
        call.arguments.length!==1||!ts.isSpreadElement(call.arguments[0])) return ordinary;
    const map=call.arguments[0].expression;
    if (!ts.isCallExpression(map)||ts.isOptionalChain(map)||map.arguments.length!==1||
        !ts.isPropertyAccessExpression(map.expression)||map.expression.name.text!=='map') return ordinary;
    const fn=map.arguments[0];
    if (!ts.isArrowFunction(fn)||ts.isBlock(fn.body)||fn.parameters.length>2) return ordinary;
    try {
        const mapped={depth,source:map.expression.expression,op:target.name.text,site};
        const probe=lower(ts,fn,outer,mapped);
        return '([&]()->V {\n'+probe+'return '+ordinary+';\n}())';
    } catch (e) {
        if (e!==decline) throw e;
        return ordinary;
    }
}

function lower(ts,fn,outer,mapped=null) {
    const K=ts.SyntaxKind,vars=new Map(),params=[],methods=new Set();
    let active=new Set();
    let loops=0,operations=0;
    function declare(id,parameter=false) {
        accept(ts.isIdentifier(id)&&id.text!=='Math'&&!vars.has(id.text));
        const entry={id:'n'+vars.size,parameter,type:parameter?'':'number'};
        vars.set(id.text,entry);
        active.add(id.text);
        return entry;
    }
    function variable(n,type='number') {
        accept(ts.isIdentifier(n));
        const entry=vars.get(n.text);
        accept(entry&&active.has(n.text)&&(!entry.type||entry.type===type));
        entry.type=type;
        return entry;
    }
    for (const p of fn.parameters) {
        accept(!p.initializer&&!p.dotDotDotToken);
        params.push(declare(p.name,true));
    }
    function data(n,source=false) {
        if (ts.isPropertyAccessExpression(n)&&!n.questionDotToken&&ts.isIdentifier(n.name)&&
            /^[a-zA-Z_$][a-zA-Z0-9_$]*$/.test(n.name.text))
            return 'numericField('+data(n.expression,source)+',"'+n.name.text+'")';
        accept(mapped&&(ts.isIdentifier(n)||n.kind===K.ThisKeyword));
        const key=ts.isIdentifier(n)?n.text:'<this>';
        accept(source||!vars.has(key));
        const binding=outer.vars.get(key);
        accept(binding&&!binding.expr);
        return 'slot(frame,'+(mapped.depth-binding.depth)+','+binding.index+')';
    }
    // A successful fold dispatches no user code. Primitive captures and
    // own data references are stable across elements, including repeated
    // vector components in a callback. A speculative miss (even for an
    // unused branch or an empty input) replays the ordinary expression.
    const captures=new Map(),reads=[];
    let pureRows=true,positionReads=0,conditional=false;
    function capture(n,number) {
        if (!number) pureRows=false;
        const path=data(n);
        const init=number?'numericValue('+path+')':path;
        if (!captures.has(init)) {
            const key='capture'+captures.size;
            captures.set(init,key);
            reads.push('const '+(number?'double ':'V &')+key+'='+init+';');
        }
        return captures.get(init);
    }
    function expression(n,predicate=false) {
        if (ts.isParenthesizedExpression(n)) return expression(n.expression,predicate);
        if (ts.isBinaryExpression(n)) {
            const op=n.operatorToken.getText();
            accept(predicate?compare.has(op):['+','-','*','/','%'].includes(op));
            const a=expression(n.left),b=expression(n.right);
            ++operations;
            if (op==='%') return 'std::fmod('+a+','+b+')';
            return '('+a+' '+(op==='==='?'==':op==='!=='?'!=':op)+' '+b+')';
        }
        accept(!predicate);
        if (mapped&&ts.isPropertyAccessExpression(n)&&!ts.isOptionalChain(n)&&
            ['x','y','z'].includes(n.name.text)) {
            const pos=n.expression,t=pos.expression;
            if (ts.isPropertyAccessExpression(pos)&&pos.name.text==='position'&&
                ts.isPropertyAccessExpression(t)&&t.name.text==='transform'&&
                params.length&&ts.isIdentifier(t.expression)&&vars.get(t.expression.text)===params[0]) {
                variable(t.expression,'position');
                ++positionReads;
                return 'n0.'+n.name.text;
            }
        }
        if (mapped&&(ts.isPropertyAccessExpression(n)||(ts.isIdentifier(n)&&!vars.has(n.text))))
            return capture(n,true);
        if (ts.isIdentifier(n)) return variable(n).id;
        if (ts.isNumericLiteral(n)) {
            const x=Number(n.text);
            accept(Number.isFinite(x));
            return String(x)+(Number.isInteger(x)&&!String(x).includes('e')?'.0':'');
        }
        if (ts.isPrefixUnaryExpression(n)) {
            accept(n.operator===K.MinusToken||n.operator===K.PlusToken);
            return (n.operator===K.MinusToken?'(-':'(+')+expression(n.operand)+')';
        }
        if (ts.isConditionalExpression(n)) {
            conditional=true;
            return '('+expression(n.condition,true)+'?'+expression(n.whenTrue)+':'+expression(n.whenFalse)+')';
        }
        if (ts.isElementAccessExpression(n)&&!n.questionDotToken) {
            ++operations;
            if (mapped) {
                const base=n.expression;
                const key=expression(n.argumentExpression);
                if (ts.isArrayLiteralExpression(base)) {
                    accept(base.elements.length>0&&base.elements.length<=16);
                    return 'numericIndex({'+base.elements.map(v=>expression(v)).join(',')+'},'+key+')';
                }
                return 'numericIndex('+capture(base,false)+','+key+')';
            }
            return variable(n.expression,'view').id+'.read('+expression(n.argumentExpression)+')';
        }
        if (ts.isPropertyAccessExpression(n)&&ts.isIdentifier(n.expression)&&
            vars.get(n.expression.text)?.type==='record') return cell(n)+'.read()';
        if (ts.isPropertyAccessExpression(n)&&n.name.text==='length'&&!n.questionDotToken) {
            const v=variable(n.expression,'view');
            v.length=true;
            return '(budget.step(),'+v.id+'.length())';
        }
        if (ts.isCallExpression(n)&&!n.questionDotToken) {
            const callee=n.expression;
            accept(ts.isPropertyAccessExpression(callee)&&!callee.questionDotToken&&
                ts.isIdentifier(callee.expression)&&callee.expression.text==='Math'&&
                !outer?.vars.has('Math')&&fn.name?.text!=='Math');
            const method=callee.name.text;
            accept(math.get(method)===n.arguments.length);
            methods.add(method);
            ++operations;
            const args=n.arguments.map(a=>expression(a));
            if (method==='min'||method==='max')
                return '(budget.step(),numericExtremum('+args.join(',')+','+(method==='max')+'))';
            if (method==='hypot') args[0]='std::abs('+args[0]+')';
            return '(budget.step(),std::'+method+'('+args.join(',')+'))';
        }
        throw decline;
    }
    // Only an unaliased local literal is eligible. Its name can be used
    // solely as the base of a known field. Returning or passing it, an
    // unknown key, or an observable initialiser declines the whole plan.
    function record(d) {
        const fields=new Map(),members=d.initializer.properties;
        accept(members.length>0&&members.length<=12);
        for (const p of members) {
            accept(ts.isPropertyAssignment(p)||ts.isShorthandPropertyAssignment(p));
            accept(ts.isIdentifier(p.name)&&p.name.text!=='__proto__'&&!fields.has(p.name.text));
            const n=p.initializer??p.name;
            fields.set(p.name.text,n.kind===K.NullKeyword?'':expression(n));
        }
        const target=declare(d.name);
        target.type='record';
        target.fields=new Map();
        let code='';
        for (const [key,value] of fields) {
            const id=target.id+'f'+target.fields.size;
            target.fields.set(key,id);
            code+='[[maybe_unused]] NumericCell '+id+'{'+value+'};\n';
        }
        return code;
    }
    function cell(n) {
        accept(!n.questionDotToken&&ts.isIdentifier(n.name));
        const field=variable(n.expression,'record').fields?.get(n.name.text);
        accept(field);
        return field;
    }
    function destination(n,overwrite=false) {
        if (ts.isPropertyAccessExpression(n)) return cell(n)+(overwrite?'.write()':'.read()');
        return variable(n).id;
    }
    function declaration(list) {
        accept((list.flags&(ts.NodeFlags.Let|ts.NodeFlags.Const))&&!(list.flags&ts.NodeFlags.Using));
        return list.declarations.map(d=>{
            accept(d.initializer);
            if (ts.isObjectLiteralExpression(d.initializer)) return record(d);
            const value=expression(d.initializer);
            return '[[maybe_unused]] double '+declare(d.name).id+'='+value+';\n';
        }).join('');
    }
    function increment(e) {
        accept((ts.isPostfixUnaryExpression(e)||ts.isPrefixUnaryExpression(e))&&
            (e.operator===K.PlusPlusToken||e.operator===K.MinusMinusToken));
        return destination(e.operand)+(e.operator===K.PlusPlusToken?'++':'--');
    }
    function statement(s) {
        if (!ts.isBlock(s)&&!ts.isForStatement(s)) return inner(s);
        const saved=active;
        active=new Set(active);
        const result=inner(s);
        active=saved;
        return result;
    }
    // Recognise only zero-based unit strides. Every buffer access must be
    // to this row and no worker may observe an earlier reduction result.
    function independent(s) {
        if (mapped||s.initializer.declarations.length!==1||!ts.isBinaryExpression(s.condition)) return null;
        const d=s.initializer.declarations[0],test=s.condition,end=test.right,inc=s.incrementor;
        const named=(n,id)=>ts.isIdentifier(n)&&n.text===id.text;
        if (!ts.isIdentifier(d.name)||!d.initializer||!ts.isNumericLiteral(d.initializer)||Number(d.initializer.text)!==0||
            !(s.initializer.flags&ts.NodeFlags.Let)||test.operatorToken.kind!==K.LessThanToken||
            !named(test.left,d.name)||!ts.isPropertyAccessExpression(end)||end.name.text!=='length'||
            !(ts.isPrefixUnaryExpression(inc)||ts.isPostfixUnaryExpression(inc))||
            inc.operator!==K.PlusPlusToken||!named(inc.operand,d.name)) return null;
        const lines=ts.isBlock(s.statement)?[...s.statement.statements]:[s.statement];
        let acc=null,value=null,op='';
        const last=lines.at(-1);
        if (last&&ts.isExpressionStatement(last)&&ts.isBinaryExpression(last.expression)) {
            const e=last.expression,r=e.right;
            if (ts.isIdentifier(e.left)) {
                acc=e.left;
                if (!active.has(acc.text)) return null;
                if (e.operatorToken.kind===K.PlusEqualsToken) { op='sum'; value=r; }
                else if (e.operatorToken.kind===K.EqualsToken&&ts.isCallExpression(r)&&
                    ts.isPropertyAccessExpression(r.expression)&&['min','max'].includes(r.expression.name.text)&&
                    r.arguments.length===2&&named(r.arguments[0],acc)) {
                    op=r.expression.name.text;
                    value=r.arguments[1];
                } else return null;
                lines.pop();
            }
        }
        function local(n) {
            if (acc&&named(n,acc)) return false;
            if (ts.isElementAccessExpression(n)&&!named(n.argumentExpression,d.name)) return false;
            return !ts.forEachChild(n,child=>!local(child));
        }
        if ((value&&!local(value))||lines.some(line=>!local(line)||!(
            (ts.isVariableStatement(line)&&line.declarationList.declarations.every(v=>ts.isIdentifier(v.name)&&
                v.initializer&&!ts.isObjectLiteralExpression(v.initializer)))||
            (ts.isExpressionStatement(line)&&ts.isBinaryExpression(line.expression)&&
                ts.isElementAccessExpression(line.expression.left))))) return null;
        return {lines,acc,value,op,end,index:d.name,reduction:acc?last.expression.right:null};
    }
    function inner(s) {
        if (ts.isBlock(s)) return '{\n'+s.statements.map(statement).join('')+'}\n';
        if (ts.isVariableStatement(s)) return declaration(s.declarationList);
        if (ts.isIfStatement(s))
            return 'if ('+expression(s.expression,true)+') {\n'+statement(s.thenStatement)+'}\n'+
                (s.elseStatement?'else {\n'+statement(s.elseStatement)+'}\n':'');
        if (ts.isForStatement(s)) {
            accept(s.initializer&&ts.isVariableDeclarationList(s.initializer)&&s.condition&&s.incrementor);
            ++loops;
            const plan=independent(s);
            if (plan) {
                declaration(s.initializer);
                expression(s.condition,true);
                const index=variable(plan.index).id, count=variable(plan.end.expression,'view').id;
                const rows=plan.lines.map(statement).join('');
                let fold='',result='0.0';
                if (plan.acc) {
                    const target=variable(plan.acc).id;
                    if (plan.op==='sum') fold=target+'+=x;';
                    else {
                        expression(plan.reduction); // validate the intrinsic and register its guard
                        fold='budget.step(); '+target+'=numericExtremum('+target+',x,'+(plan.op==='max')+');';
                    }
                    result=expression(plan.value);
                }
                return `numericRows(budget,size_t(${count}.length()),
    [&]([[maybe_unused]] NumericBudget &budget,[[maybe_unused]] double ${index}) {
${rows}        return ${result};
    },[&]([[maybe_unused]] double x) { ${fold} });\n`;
            }
            return '{\n'+declaration(s.initializer)+'for (;'+expression(s.condition,true)+';'+increment(s.incrementor)+
                ') { budget.step();\n'+statement(s.statement)+'}\n}\n';
        }
        accept(ts.isExpressionStatement(s));
        const e=s.expression;
        if (!ts.isBinaryExpression(e)) return increment(e)+';\n';
        const op=e.operatorToken.getText();
        const value=expression(e.right);
        if (ts.isElementAccessExpression(e.left)) {
            accept(op==='='&&!e.left.questionDotToken);
            const v=variable(e.left.expression,'view');
            v.write=true;
            return v.id+'.write('+expression(e.left.argumentExpression)+','+value+');\n';
        }
        accept(['=','+=','-=','*=','/='].includes(op));
        return destination(e.left,op==='=')+op+value+';\n';
    }
    let body='',result;
    if (ts.isBlock(fn.body)) {
        const items=fn.body.statements,last=items.at(-1);
        accept(last&&ts.isReturnStatement(last)&&last.expression);
        body=items.slice(0,-1).map(statement).join('');
        result=expression(last.expression);
    } else result=expression(fn.body);
    if (mapped) {
        if (positionReads) accept(pureRows&&!conditional);
        methods.add(mapped.op);
        const checks=[...methods].map(m=>'intrinsicMath(c,"Math.'+m+'")').join('&&');
        return `if (${checks}) {
    NumericBudget budget(c);
    try {
        ${reads.join('\n        ')}
        const double result=${positionReads?'positionMap':'numericMap'}(c,budget,${data(mapped.source,true)},NumericFold::${mapped.op},${positionReads||pureRows},
            [${pureRows?'=':'&'}]([[maybe_unused]] NumericBudget &budget,[[maybe_unused]] ${positionReads?'PositionSample':'double'} n0,[[maybe_unused]] double n1) { return ${result}; });
        budget.commit(c);
        c.at(${mapped.site});
        return V(result);
    } catch (const NumericMiss &) {}
}
`;
    }
    const buffers=params.filter(p=>p.type==='view');
    accept(loops||operations>=4);
    const guards=[], setup=[], commit=[];
    if (params.length) guards.push('args.size()<'+params.length);
    for (const [i,p] of params.entries()) {
        if (p.type==='view') {
            setup.push('NumericBuffer '+p.id+';');
            guards.push('!'+p.id+'.bind(args['+i+'],'+!!p.write+','+!!p.length+')');
            if (p.write) commit.push(p.id+'.commit();');
        } else if (p.type) guards.push('args['+i+'].type!=Tag::Number');
    }
    for (const [i,p] of buffers.entries()) for (const q of buffers.slice(i+1))
        if (p.write||q.write) guards.push(p.id+'.aliases('+q.id+')');
    if (methods.size||buffers.some(p=>p.length)) guards.push('c.depth>=Context::maxDepth');
    for (const method of methods) guards.push('!intrinsicMath(c,"Math.'+method+'")');
    if (guards.length) setup.push('if ('+guards.join('||\n    ')+') return {};');
    for (const [i,p] of params.entries()) if (p.type==='number')
        setup.push('double '+p.id+'=args['+i+'].number;');
    return `if (auto result=[](Context &c,[[maybe_unused]] const List &args)->std::optional<V> {
${setup.join('\n')}
NumericBudget budget(c);
try {
${body}const double result=${result};
${commit.join('\n')}
budget.commit(c);
return V(result);
} catch (const NumericMiss &) { return {}; }
}(c,args)) return std::move(*result);
`;
}
