#pragma once
#include "NativeFixed.h"

namespace JudasFixed {
// A module owns one immutable table per exported literal. Immediate children
// occupy consecutive indices, so array indexing never walks the tree.
enum class DataKind { Number, String, Boolean, Null, Array, Record };
struct DataNode {
    DataKind kind;
    std::string_view key;
    double value;
    std::string_view text;
    unsigned first, count;
};

class DataRef {
    const DataNode *table;
    unsigned index;
    const DataNode &node() const {
        if (!table) throw Retry{};
        return table[index];
    }
  public:
    constexpr DataRef(const DataNode *data, unsigned i = 0) : table(data), index(i) {}
    double number() const {
        if (node().kind != DataKind::Number) throw Retry{};
        return node().value;
    }
    double length() const {
        if (node().kind != DataKind::Array) throw Retry{};
        return node().count;
    }
    DataRef at(double i) const {
        if (!(i >= 0 && i < length()) || i != double(unsigned(i))) throw Retry{};
        return {table, node().first + unsigned(i)};
    }
    DataRef field(std::string_view key) const {
        const auto &n = node();
        if (n.kind != DataKind::Record) throw Retry{};
        for (unsigned i = n.first; i < n.first + n.count; ++i)
            if (table[i].key == key) return {table, i};
        throw Retry{};
    }
    bool equals(DataRef other) const {
        const auto &a = node();
        const auto &b = other.node();
        if (a.kind != b.kind) return false;
        switch (a.kind) {
        case DataKind::String: return a.text == b.text;
        case DataKind::Number:
        case DataKind::Boolean: return a.value == b.value;
        case DataKind::Null: return true;
        default: return &a == &b;
        }
    }
    bool isString(std::string_view s) const {
        return node().kind == DataKind::String && node().text == s;
    }
    bool isBoolean(bool b) const {
        return node().kind == DataKind::Boolean && bool(node().value) == b;
    }
    bool isNull() const { return node().kind == DataKind::Null; }
    bool isNumber(double n) const { return node().kind == DataKind::Number && node().value == n; }
    template<class Predicate>
    double findIndex(unsigned &budget, Predicate test) const {
        const unsigned size = unsigned(length());
        for (unsigned i = 0; i < size; ++i) {
            if (!budget) throw Retry{};
            --budget;
            if (test(at(i))) return double(i);
        }
        return -1;
    }
    template<class Predicate>
    DataRef find(unsigned &budget, Predicate test) const {
        const auto i = findIndex(budget, test);
        return i < 0 ? DataRef(nullptr) : at(i);
    }
};
}
