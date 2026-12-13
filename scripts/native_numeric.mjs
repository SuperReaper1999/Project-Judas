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
        if (mapped&&(ts.isPropertyAccessExpression(n)||(ts.isIdentifier(n)&&!vars.has(n.text))))
            return 'numericValue('+data(n)+')';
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
        if (ts.isConditionalExpression(n))
            return '('+expression(n.condition,true)+'?'+expression(n.whenTrue)+':'+expression(n.whenFalse)+')';
        if (ts.isElementAccessExpression(n)&&!n.questionDotToken) {
            ++operations;
            if (mapped) {
                const base=n.expression;
                const key=expression(n.argumentExpression);
                if (ts.isArrayLiteralExpression(base)) {
                    accept(base.elements.length>0&&base.elements.length<=16);
                    return 'numericIndex({'+base.elements.map(v=>expression(v)).join(',')+'},'+key+')';
                }
                return 'numericIndex('+data(base)+','+key+')';
            }
            return variable(n.expression,'view').id+'.read('+expression(n.argumentExpression)+')';
        }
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
    function declaration(list) {
        accept((list.flags&(ts.NodeFlags.Let|ts.NodeFlags.Const))&&!(list.flags&ts.NodeFlags.Using));
        return list.declarations.map(d=>{
            accept(d.initializer);
            const value=expression(d.initializer);
            return '[[maybe_unused]] double '+declare(d.name).id+'='+value+';\n';
        }).join('');
    }
    function increment(e) {
        accept((ts.isPostfixUnaryExpression(e)||ts.isPrefixUnaryExpression(e))&&
            (e.operator===K.PlusPlusToken||e.operator===K.MinusMinusToken));
        return variable(e.operand).id+(e.operator===K.PlusPlusToken?'++':'--');
    }
    function statement(s) {
        if (!ts.isBlock(s)&&!ts.isForStatement(s)) return inner(s);
        const saved=active;
        active=new Set(active);
        const result=inner(s);
        active=saved;
        return result;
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
        return variable(e.left).id+op+value+';\n';
    }
    let body='',result;
    if (ts.isBlock(fn.body)) {
        const items=fn.body.statements,last=items.at(-1);
        accept(last&&ts.isReturnStatement(last)&&last.expression);
        body=items.slice(0,-1).map(statement).join('');
        result=expression(last.expression);
    } else result=expression(fn.body);
    if (mapped) {
        methods.add(mapped.op);
        const checks=[...methods].map(m=>'intrinsicMath(c,"Math.'+m+'")').join('&&');
        return `if (${checks}) {
    NumericBudget budget(c);
    try {
        const double result=numericMap(c,budget,${data(mapped.source,true)},NumericFold::${mapped.op},
            [&]([[maybe_unused]] double n0,[[maybe_unused]] double n1) { return ${result}; });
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
