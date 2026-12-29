#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <string_view>
#include <variant>

// A closed expression language. No context, names, callbacks or object values.
namespace DataRule {
using Scalar = std::variant<double, bool>;
using Inputs = std::array<Scalar, 8>;
enum class Error { Syntax, Type, Input, Limit, Nonfinite, Division };
using Result = std::variant<Scalar, Error>;

inline const char *message(Error error) {
    switch (error) {
    case Error::Type: return "type";
    case Error::Input: return "missing-input";
    case Error::Limit: return "limit";
    case Error::Nonfinite: return "nonfinite";
    case Error::Division: return "division-by-zero";
    default: return "syntax";
    }
}

class Parser {
    std::string_view rest;
    const Inputs &inputs;
    std::size_t count;
    unsigned operations = 0;

    void space() {
        while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t' ||
                                 rest.front() == '\r' || rest.front() == '\n'))
            rest.remove_prefix(1);
    }
    bool take(std::string_view token) {
        if (rest.substr(0, token.size()) != token) return false;
        rest.remove_prefix(token.size());
        return true;
    }
    bool digit() const {
        return !rest.empty() && rest.front() >= '0' && rest.front() <= '9';
    }
    void charge() {
        if (++operations > 64) throw Error::Limit;
    }
    static double number(Scalar value) {
        if (auto n = std::get_if<double>(&value)) return *n;
        throw Error::Type;
    }
    static bool flag(Scalar value) {
        if (auto b = std::get_if<bool>(&value)) return *b;
        throw Error::Type;
    }
    static double finite(double n) {
        if (!std::isfinite(n)) throw Error::Nonfinite;
        return n;
    }
    Scalar primary(unsigned depth) {
        space();
        if (take("(")) {
            auto value = expression(1, depth + 1);
            if (!take(")")) throw Error::Syntax;
            return value;
        }
        if (take("!")) {
            charge();
            return !flag(expression(7, depth + 1));
        }
        if (take("-")) {
            charge();
            return -number(expression(7, depth + 1));
        }
        if (take("true")) return true;
        if (take("false")) return false;
        if (take("$")) {
            if (!digit()) throw Error::Syntax;
            const auto index = std::size_t(rest.front() - '0');
            rest.remove_prefix(1);
            if (digit()) throw Error::Syntax;
            if (index >= count) throw Error::Input;
            return inputs[index];
        }
        if (!digit()) throw Error::Syntax;
        double n = 0;
        unsigned digits = 0;
        while (digit()) {
            if (++digits > 9) throw Error::Limit;
            n = n * 10 + (rest.front() - '0');
            rest.remove_prefix(1);
        }
        return n;
    }
    static Scalar combine(std::string_view op, Scalar left, Scalar right) {
        if (op == "&&" || op == "||") {
            const bool a = flag(left), b = flag(right);
            return op == "&&" ? a && b : a || b;
        }
        if (op == "==" || op == "!=") {
            if (left.index() != right.index()) throw Error::Type;
            return op == "==" ? left == right : left != right;
        }
        const double a = number(left), b = number(right);
        if (op == "<") return a < b;
        if (op == ">") return a > b;
        if (op == "<=") return a <= b;
        if (op == ">=") return a >= b;
        if (op == "+") return finite(a + b);
        if (op == "-") return finite(a - b);
        if (op == "*") return finite(a * b);
        if (op == "/") {
            if (b == 0) throw Error::Division;
            return finite(a / b);
        }
        throw Error::Syntax;
    }
    Scalar expression(int minimum, unsigned depth) {
        if (depth > 24) throw Error::Limit;
        auto value = primary(depth);
        // Longest token first. Raising the minimum on the right gives left
        // associativity without recursing down a chain of equal precedence.
        struct Operator { std::string_view text; int precedence; };
        static constexpr Operator operators[] = {
            {"||", 1}, {"&&", 2}, {"==", 3}, {"!=", 3},
            {"<=", 4}, {">=", 4}, {"<", 4}, {">", 4},
            {"+", 5}, {"-", 5}, {"*", 6}, {"/", 6}
        };
        for (;;) {
            space();
            bool matched = false;
            for (auto op : operators) {
                if (op.precedence < minimum || !take(op.text)) continue;
                charge();
                auto right = expression(op.precedence + 1, depth + 1);
                value = combine(op.text, value, right);
                matched = true;
                break;
            }
            if (!matched) return value;
        }
    }
    Parser(std::string_view text, const Inputs &values, std::size_t size)
        : rest(text), inputs(values), count(size) {}

public:
    static Result run(std::string_view text, const Inputs &values, std::size_t size) {
        if (text.size() > 512 || size > values.size()) return Error::Limit;
        try {
            for (std::size_t i = 0; i < size; ++i)
                if (auto n = std::get_if<double>(&values[i])) finite(*n);
            Parser parser(text, values, size);
            auto value = parser.expression(1, 0);
            if (!parser.rest.empty()) return Error::Syntax;
            return value;
        } catch (Error error) {
            return error;
        }
    }
};
} // namespace DataRule
