// Control flow for generated project C++. Keep ordinary branches local.
// An abrupt completion which crosses a finally or targets a named statement
// needs to unwind to its destination, including cleanup in nested handlers.
export function controlFlow({ts,debug,check,name,expr,scoped,iteration,prepare,statements,statement,
                            variables,bind,using,managed,acquire,finish,markFinally,returnsThroughFinally,top,validateAwait}) {
    const jumps=new Map();
    // In a branch only truthiness escapes. C++ short-circuiting preserves
    // operand order without retaining a whole JS value until function exit.
    function test(s) {
        if (ts.isParenthesizedExpression(s)) return test(s.expression);
        if (ts.isPrefixUnaryExpression(s)&&s.operator===ts.SyntaxKind.ExclamationToken)
            return '(!'+test(s.operand)+')';
        if (ts.isBinaryExpression(s)) {
            const op=s.operatorToken.getText();
            if (op==='&&'||op==='||') return '('+test(s.left)+op+test(s.right)+')';
        }
        return '('+expr(s)+').truth()';
    }
    function branch(s) {
        const again=ts.isContinueStatement(s);
        let unwind=!!s.label, target;
        for (let child=s, p=s.parent;p&&!ts.isFunctionLike(p);child=p,p=p.parent) {
            if (ts.isTryStatement(p)&&p.finallyBlock&&p.finallyBlock!==child) unwind=true;
            if (s.label) {
                if (!ts.isLabeledStatement(p)||p.label.text!==s.label.text) continue;
                target=p;
                if (again) {
                    while (ts.isLabeledStatement(target)) target=target.statement;
                    check(s,ts.isIterationStatement(target,false),'continue label must name a loop');
                }
            } else if (ts.isIterationStatement(p,false)||(!again&&ts.isSwitchStatement(p))) target=p;
            if (target) break;
        }
        check(s,target,'branch has no enclosing target');
        if (!unwind) return again?'continue;\n':'break;\n';
        if (!jumps.has(target)) jumps.set(target,jumps.size);
        return 'throw Branch{'+jumps.get(target)+','+again+'};\n';
    }
    function destination(node,body,loop=false) {
        if (!jumps.has(node)) return body;
        return 'try {\n'+body+'} catch (const Branch &jump) {\n'+
            'if (jump.target!='+jumps.get(node)+') throw;\n'+
            (loop?'if (jump.again) continue;\nbreak;\n':'')+'}\n';
    }

    function selection(s) {
        const clauses=s.caseBlock.clauses, value=name(), selected=name();
        // The discriminant is outside the shared lexical scope. Case labels
        // can have side effects, so stop testing at the first strict match.
        let out='{\n[[maybe_unused]] const V '+value+'=canonical('+expr(s.expression)+');\n'+
            'int '+selected+'=-1;\n';
        out+=prepare(clauses.flatMap(clause=>[...clause.statements]));
        let fallback=-1;
        for (const [i,clause] of clauses.entries()) {
            if (ts.isCaseClause(clause))
                out+='if ('+selected+'<0 && same('+value+',canonical('+expr(clause.expression)+'))) '+
                    selected+'='+i+';\n';
            else {
                check(clause,fallback<0,'duplicate default clause');
                fallback=i;
            }
        }
        if (fallback>=0) out+='if ('+selected+'<0) '+selected+'='+fallback+';\n';
        out+='switch ('+selected+') {\n';
        for (const [i,clause] of clauses.entries()) {
            out+='case '+i+': {\n'+statements(clause.statements,true)+'}\n';
            if (i+1<clauses.length) out+='[[fallthrough]];\n';
        }
        return destination(s,out+'}\n}\n');
    }

    function each(s) {
        const list=s.initializer, declaration=ts.isVariableDeclarationList(list);
        // This path checks the original binding before the suspension pass.
        // Only the lowered state machine can execute an asynchronous loop.
        check(s,!s.awaitModifier||validateAwait,'for await requires an async function');
        check(s,!declaration||list.declarations.length===1,'expected loop with one binding');
        const item=name(), cursor=name();
        // The lexical loop name shadows the outer one even while the
        // iterable is being evaluated. Iterations get separate bindings.
        const [before,sequence]=scoped(()=>[declaration?variables(list,true):'',expr(s.expression)]);
        const source=ts.isForInStatement(s)?'c.enumerate('+sequence+')':sequence;
        const resource=declaration&&using(list);
        const body=iteration(s.statement,()=>managed(resource,()=>{
            const init=declaration?variables(list,true):'';
            const target=declaration?list.declarations[0].name:list;
            return init+bind(target,resource?acquire(list,item):item,declaration)+statement(s.statement);
        }));
        return '{'+before+'V '+item+'; auto '+cursor+'=IteratorScope::loop(c,'+source+');\n'+
            'while ('+cursor+'.advance('+item+')) { c.step();\n'+destination(s,body,true)+'}}\n';
    }

    function counted(s) {
        const resource=s.initializer&&ts.isVariableDeclarationList(s.initializer)&&using(s.initializer);
        return managed(resource,()=>countedBody(s));
    }
    function countedBody(s) {
        return '{\n'+iteration(s,fresh=>{
            const init=s.initializer;
            let out='';
            if (init&&ts.isVariableDeclarationList(init))
                out+=variables(init,true)+variables(init);
            else if (init) out+='(void)('+expr(init)+');\n';
            const rebind=fresh?'frame=c.nextIteration(frame)':'';
            if (fresh) out+=rebind+';\n';
            const update=s.incrementor?'(void)('+expr(s.incrementor)+')':'';
            return out+'for (;'+(s.condition?test(s.condition):'true')+';'+
                [rebind,update].filter(Boolean).join(',')+') { c.step();\n'+
                destination(s,statement(s.statement),true)+'}\n';
        })+'}\n';
    }

    return s=>{
        if (ts.isBlock(s)) return scoped(()=>'{\n'+statements(s.statements)+'}\n');
        if (ts.isExpressionStatement(s)) return '(void)('+expr(s.expression)+');\n';
        if (ts.isVariableStatement(s)) return variables(s.declarationList);
        if (ts.isEmptyStatement(s)||ts.isDebuggerStatement(s)) return '';
        if (ts.isReturnStatement(s)) {
            check(s,!top,'return outside function');
            const value=s.expression?'canonical('+expr(s.expression)+')':'V{}';
            return returnsThroughFinally()?'throw Return{'+value+'};\n':'return '+finish(value)+';\n';
        }
        if (ts.isThrowStatement(s)) return 'throw Fault{'+expr(s.expression)+'};\n';
        if (ts.isIfStatement(s)) return 'if ('+test(s.expression)+') {\n'+statement(s.thenStatement)+'}\n'+
            (s.elseStatement?'else {\n'+statement(s.elseStatement)+'}\n':'');
        if (ts.isLabeledStatement(s)) return destination(s,statement(s.statement));
        if (ts.isSwitchStatement(s)) return scoped(()=>selection(s));
        if (ts.isForOfStatement(s)||ts.isForInStatement(s)) return scoped(()=>each(s));
        if (ts.isForStatement(s)) return scoped(()=>counted(s));
        if (ts.isWhileStatement(s)||ts.isDoStatement(s)) {
            const condition='while ('+test(s.expression)+')';
            const body=iteration(s.statement,()=>statement(s.statement));
            const loop='{ c.step();\n'+destination(s,body,true)+'}';
            return (ts.isDoStatement(s)?'do '+loop+' '+condition+';':condition+' '+loop)+'\n';
        }
        if (ts.isContinueStatement(s)||ts.isBreakStatement(s)) return branch(s);
        if (ts.isTryStatement(s)) {
            if (s.finallyBlock) markFinally();
            let result=statement(s.tryBlock);
            if (s.catchClause) result=scoped(()=>{
                const caught=name(),variable=s.catchClause.variableDeclaration;
                let error='';
                if (variable) {
                    error=variables({declarations:[variable],flags:ts.NodeFlags.Let},true);
                    error+=bind(variable.name,'c.caught('+caught+')');
                }
                return 'try '+result+'catch ([[maybe_unused]] Fault &'+caught+') {\n'+
                    (debug?'debug.raised('+caught+');\n':'')+error+
                    statement(s.catchClause.block)+'}\n';
            });
            if (s.finallyBlock) {
                const after=statement(s.finallyBlock);
                result='try {\n'+result+'} catch (const Limit &) { throw; } '+
                    (debug?'catch (Fault &failure) { debug.raised(failure);\n'+after+' throw; }\n':'')+
                    'catch (...) {\n'+after+' throw; }\n'+after;
            }
            return result;
        }
        check(s,false,'unsupported statement '+ts.SyntaxKind[s.kind]);
    };
}
