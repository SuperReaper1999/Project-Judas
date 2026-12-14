// @judas-native i32
function updateSnapshot(input, output) {
    let position = input[0] + input[1];
    if (position < 0) {
        position++;
    }
    output[0] = position;
    output[1] = input[2] + input[3];
    return output[0] + output[1];
}
