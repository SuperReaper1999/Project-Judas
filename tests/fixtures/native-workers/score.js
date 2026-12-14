export function score(row) {
    let count = row[1];
    let increment = row[2];
    for (let i = 0; i < count; i++) {
        row[0] = row[0] + increment + i;
        if (1000002 < row[0]) {
            row[0] = row[0] - 1000003;
        }
    }
    return row[0] + row[3];
}
