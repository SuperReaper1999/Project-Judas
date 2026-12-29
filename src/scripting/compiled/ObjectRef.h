#pragma once
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace JudasCompiled {
struct Object;
struct Context;
class WeakObject;

// Like the script context, a value and all its copies belong exclusively
// to the runtime thread. Only serialized data may cross a thread boundary.
// The same handle owns immutable text and symbol descriptions, which
// have no object pointer and remain primitives for property lookup.
class ObjectRef {
    struct Count { Object *object; size_t strong=0; };
    struct Text final : Count {
        explicit Text(std::string s) : Count{nullptr}, data(std::move(s)) {}
        const std::string data;
    };
    Count *count=nullptr;
    friend struct Value;
    explicit ObjectRef(std::string s) : ObjectRef(new Text(std::move(s))) {}
    const std::string &text() const {
        static const std::string empty;
        return count&&!count->object?static_cast<Text *>(count)->data:empty;
    }

    explicit ObjectRef(Count *p) noexcept : count(p) { if (count) ++count->strong; }
    static void dispose(Count *) noexcept;
    static ObjectRef pin(Object *);
    friend struct Object;
    friend struct Context;
    friend class WeakObject;
public:
    ObjectRef() = default;
    ObjectRef(const ObjectRef &other) noexcept : ObjectRef(other.count) {}
    ObjectRef(ObjectRef &&other) noexcept : count(std::exchange(other.count,nullptr)) {}
    ObjectRef &operator=(ObjectRef other) noexcept {
        std::swap(count,other.count);
        return *this;
    }
    ~ObjectRef() { if (count&&!--count->strong) dispose(count); }
    Object *get() const noexcept { return count?count->object:nullptr; }
    Object *operator->() const noexcept { return count->object; }
    Object &operator*() const noexcept { return *count->object; }
    explicit operator bool() const noexcept { return get()!=nullptr; }
    size_t use_count() const noexcept { return count?count->strong:0; }
    bool operator==(const ObjectRef &other) const noexcept { return get()==other.get(); }
    bool operator!=(const ObjectRef &other) const noexcept { return !(*this==other); }
};

// Only objects observed by a weak collection or a live iterator need
// a separate token. A recycled address can never satisfy an old observer.
class WeakObject {
    std::weak_ptr<Object *> token;
public:
    WeakObject() = default;
    WeakObject(const ObjectRef &);
    ObjectRef lock() const;
    bool expired() const { return token.expired(); }
};

// A dense non-owning list for cycle tracing. Destroying a short-lived
// object replaces its entry with the last one, with no later sweep.
class ObjectTable {
    std::vector<Object *> live;
    // Storage only. No script values or weak tokens survive retirement.
    static constexpr size_t spareLimit = 256;
    std::vector<std::unique_ptr<Object>> spare;
    friend class ObjectRef;
    friend struct Object;
    friend struct Context;
    void remove(Object *);
    void retire(Object *) noexcept;
public:
    ~ObjectTable();
};
} // namespace JudasCompiled
