// Freestanding smoke ABI: fixed non-overlapping Int32Array views, with
// explicit traps outside the checked subset. No JavaScript engine, dynamic
// module loader, host functions or libc are linked into this test.
using Word = __INT32_TYPE__;
static_assert(sizeof(Word) == 4);
constexpr unsigned length = 4;
static Word input[length];
static Word output[length];

static Word checked(double value) {
    if (!(value >= -2147483648.0 && value <= 2147483647.0)) __builtin_trap();
    return static_cast<Word>(value);
}

struct View {
    Word (&words)[length];
    static unsigned at(double index) {
        if (!(index >= 0 && index < length)) __builtin_trap();
        const auto slot = static_cast<unsigned>(index);
        if (slot != index) __builtin_trap();
        return slot;
    }
    double get(double index) const { return words[at(index)]; }
    void set(double index, double value) { words[at(index)] = checked(value); }
    double size() const { return length; }
};

static double kernel(View (&args)[2]) {
#include "Fixture.generated.inc"
}

extern "C" Word* input_ptr() { return input; }
extern "C" Word* output_ptr() { return output; }
extern "C" Word run() {
    // Match the checked numeric adapter on rejection: only publish writes
    // to the output view after the function and return-value check finish.
    Word snapshot[length], pending[length];
    for (unsigned i = 0; i < length; ++i) {
        snapshot[i] = input[i];
        pending[i] = output[i];
    }
    View args[2] = {{snapshot},{pending}};
    const Word result = checked(kernel(args));
    for (unsigned i = 0; i < length; ++i) {
        input[i] = snapshot[i];
        output[i] = pending[i];
    }
    return result;
}
