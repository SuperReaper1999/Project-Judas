// Shared by UI text and gameplay expressions. Only exact integer counters
// have identical JSON and label formatting in this subset.
export function sessionCall(ts, e, layout, op) {
    if (!ts.isCallExpression(e) || e.questionDotToken || !ts.isPropertyAccessExpression(e.expression) ||
        e.expression.questionDotToken || e.expression.name.text !== op) return false;
    const owner = e.expression.expression;
    return ts.isIdentifier(owner) && layout.imports.get(owner.text)?.session === true;
}

export function counterRead(ts, e, layout, check, literal) {
    if (!ts.isBinaryExpression(e) || e.operatorToken.kind !== ts.SyntaxKind.QuestionQuestionToken ||
        !sessionCall(ts,e.left,layout,'get')) return null;
    const [key] = e.left.arguments;
    check(e,e.left.arguments.length === 1 && ts.isStringLiteral(key) && !key.text.includes('\0') &&
        ts.isNumericLiteral(e.right) && Number.isSafeInteger(Number(e.right.text)),
        'expected session.get(literal key) ?? nonnegative safe integer');
    return literal(key.text) + ', ' + Number(e.right.text) + 'LL';
}
