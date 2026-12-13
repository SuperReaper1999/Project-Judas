#pragma once
#include <memory>
#include <utility>
#include <vector>

namespace JudasCompiled {
struct Object;
struct Context;
class WeakObject;

// Like the script context, a value and all its copies belong exclusively
// to the runtime thread. Only serialized data may cross a thread boundary.
// Ordinary references point into the object. A symbol has only the small
// count, without a payload, so it remains a primitive for property lookup.
class ObjectRef {
    struct Count { Object *object; size_t strong=0; };
    Count *count=nullptr;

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
    friend struct Object;
    friend struct Context;
    void remove(Object *);
public:
    ~ObjectTable();
};
} // namespace JudasCompiled
