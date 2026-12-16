#include "PlayScriptInspector.h"
#include "SceneSession.h"
#include "WorldStreaming.h"
#include "ScriptRuntimeInternal.h"
#include <charconv>

namespace {
using namespace JudasCompiled;

bool active(const RuntimeWorld &world, SceneObjectId id) {
    const auto *record = world.FindEntity(id);
    return record && record->lifecycle == EntityLifecycle::Active && !record->transient &&
           world.IsPublished(id);
}

// Discovery and access agree on the lifetime and identity of a running
// slot. A scene transition can reuse both the entity and the slot ID.
template<class Instance>
bool runningSlot(const RuntimeWorld &world, const Instance &instance) {
    if (!instance.play || !instance.started || instance.fault || !instance.value.kind(Kind::Plain) ||
        !active(world, instance.entity))
        return false;
    const auto *object = world.RuntimeDefinition(instance.entity);
    return object && std::any_of(object->scripts.begin(), object->scripts.end(), [&](const SceneScriptSlot &slot) {
        return slot.enabled && slot.id == instance.slot.id && slot.asset == instance.slot.asset;
    });
}

// Never call a script getter, proxy, conversion hook or method from a widget.
ObjectRef stateObject(const Value &instance) {
    auto *state = instance.kind(Kind::Plain) ? instance.ptr->own("state") : nullptr;
    if (!state || state->accessor || !state->value.kind(Kind::Plain))
        return {};
    return state->value.ptr;
}

bool entityId(const std::string &text, SceneObjectId &id) {
    auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, id);
    return result.ec == std::errc{} && result.ptr == end && std::to_string(id) == text;
}

bool readValue(ScriptProperty &out, const Value &value, const WeakObject &entityPrototype) {
    if (out.type == "number" && value.type == Tag::Number && std::isfinite(value.number))
        out.number = value.number;
    else if (out.type == "boolean" && value.type == Tag::Boolean)
        out.boolean = value.truth();
    else if (out.type == "string" && value.type == Tag::String && value.text().size() <= 65536 &&
             value.text().find('\0') == std::string::npos)
        out.text = value.text();
    else if (out.type == "entity" && value.type == Tag::Null)
        out.text = "0";
    else if (out.type == "entity" && value.kind(Kind::Plain) && value.ptr->prototype.ptr &&
             value.ptr->prototype.ptr == entityPrototype.lock()) {
        const auto *field = value.ptr->own("id");
        SceneObjectId id = 0;
        if (!field || field->accessor || field->value.type != Tag::String ||
            !entityId(field->value.text(), id) || !id)
            return false;
        out.text = field->value.text();
    } else
        return false;
    return true;
}

bool makeValue(Context &ctx, const RuntimeWorld &world, const ScriptProperty &in,
               const WeakObject &entityPrototype, Value &out) {
    if (in.type == "number" && std::isfinite(in.number))
        out = Value(in.number);
    else if (in.type == "boolean")
        out = Value(in.boolean);
    else if (in.type == "string" && in.text.size() <= 65536 && in.text.find('\0') == std::string::npos)
        out = Value(in.text);
    else if (in.type == "entity" && in.text == "0")
        out = nullValue;
    else if (in.type == "entity") {
        SceneObjectId id = 0;
        auto prototype = entityPrototype.lock();
        if (!prototype || !entityId(in.text, id) || !active(world, id))
            return false;
        // The engine Entity wrapper contains only its decimal stable ID.
        out = ctx.make();
        out.ptr->prototype = Value(Tag::Object);
        out.ptr->prototype.ptr = std::move(prototype);
        out.ptr->store("id", Value(in.text));
    } else
        return false;
    return true;
}
} // namespace

std::vector<SceneObjectId> PlayScriptInspector::Targets(RuntimeWorld &world, std::size_t limit) {
    std::vector<SceneObjectId> ids;
    auto *scripts = world.Scripts();
    if (!limit || !scripts || !world.SceneControl() || !world.SceneControl()->IsEditorPlay())
        return ids;
    auto &vm = *scripts->m;
    vm.CheckThread();
    if (vm.stopping || vm.invocationDepth || vm.ctx->depth || (vm.debug && vm.debug->inside))
        return ids;
    // instances is ordered by (entity, slot). Count each actor just once.
    for (const auto &[key, instance] : vm.instances) {
        const auto id = key.first;
        if ((!ids.empty() && ids.back() == id) || !instance.play ||
            std::none_of(instance.play->schema.begin(), instance.play->schema.end(),
                         [](const auto &spec) { return spec.live != ScriptFieldSource::Hidden; }))
            continue;
        const auto *record = world.FindEntity(id);
        if (!record || !record->authored || !runningSlot(world, instance))
            continue;
        ids.push_back(id);
        if (ids.size() == limit)
            break;
    }
    return ids;
}

PlayScriptSnapshot PlayScriptInspector::Read(RuntimeWorld &world, SceneObjectId entity, uint64_t slot) {
    PlayScriptSnapshot result;
    result.entity = entity;
    result.slot = slot;
    std::string ignored;
    Access(world, result, nullptr, Action::Set, ignored);
    return result;
}

bool PlayScriptInspector::Edit(RuntimeWorld &world, const PlayScriptSnapshot &target,
                               const ScriptProperty &change, Action action, std::string &error) {
    PlayScriptSnapshot request{target.entity, target.slot, target.token, target.asset, {}};
    return Access(world, request, &change, action, error);
}

bool PlayScriptInspector::Access(RuntimeWorld &world, PlayScriptSnapshot &target,
                                 const ScriptProperty *change, Action action, std::string &error) {
    auto reject = [&error](const char *message) {
        error = message;
        return false;
    };
    error.clear();
    auto *scripts = world.Scripts();
    if (!scripts || !world.SceneControl() || !world.SceneControl()->IsEditorPlay())
        return reject("Live fields require Editor Play.");
    auto &vm = *scripts->m;
    vm.CheckThread();
    if (vm.stopping || vm.invocationDepth || vm.ctx->depth || (vm.debug && vm.debug->inside))
        return reject("Finish the current script callback before editing.");
    auto *instance = vm.FindSlot({target.entity, target.slot});
    if (!instance || !runningSlot(world, *instance))
        return reject("The script is no longer running.");
    auto &play = *instance->play;
    if (change && (target.token != play.token || target.asset != instance->slot.asset))
        return reject("The running script changed. Select its live field again.");
    target.token = play.token;
    target.asset = instance->slot.asset;
    const auto &self = instance->value.ptr;
    const auto state = stateObject(instance->value);
    for (auto &spec : play.schema) {
        if (spec.live == ScriptFieldSource::Hidden || (change && spec.name != change->name))
            continue;
        // Pin automatic resolution on first inspection. Never redirect a
        // deleted field to a constructor default of the same name.
        if (spec.live == ScriptFieldSource::Automatic) {
            if (self->own(spec.name))
                spec.live = ScriptFieldSource::Instance;
            else if (state && state->own(spec.name))
                spec.live = ScriptFieldSource::State;
            else if (!play.properties.expired())
                spec.live = ScriptFieldSource::Properties;
        }
        auto owner = spec.live == ScriptFieldSource::Instance ? self :
                     spec.live == ScriptFieldSource::State ? state : play.properties.lock();
        auto *cell = owner ? owner->own(spec.name) : nullptr;
        PlayScriptField field{spec, false, {}};
        if (!cell || !cell->visible || cell->accessor || !cell->writable || owner->frozen)
            field.unavailable = "No writable instance data field";
        else if (!readValue(field.value, cell->value, play.entityPrototype))
            field.unavailable = "The live value does not match its declared type";
        auto lock = play.locks.find(spec.name);
        if (lock != play.locks.end()) {
            auto old = lock->second.lock();
            if (old != owner || !field.unavailable.empty() || !cell->playLocked) {
                if (old)
                    if (auto *retired = old->own(spec.name))
                        retired->playLocked = false;
                play.locks.erase(lock);
            } else
                field.locked = true;
        }
        if (!change) {
            target.fields.push_back(std::move(field));
            continue;
        }
        if (!field.unavailable.empty())
            return reject(field.unavailable.c_str());
        if (change->type != spec.type || change->live != spec.live)
            return reject("The field definition changed.");
        if (cell->playLocked && !field.locked)
            return reject("This data is held by another instance.");
        if (action == Action::Unlock) {
            if (!play.locks.erase(spec.name))
                return reject("This field is not locked by this instance.");
            cell->playLocked = false;
            return true;
        }
        // Reject a singleton constructor or shared state instead of applying
        // a supposedly per-instance edit to another running slot as well.
        for (const auto &entry : vm.instances) {
            const auto &other = entry.second;
            if (&other != instance && (other.value.ptr == owner || stateObject(other.value) == owner ||
                (other.play && other.play->properties.lock() == owner)))
                return reject("This data is shared by multiple script instances.");
        }
        if (action == Action::Lock) {
            play.locks[spec.name] = JudasCompiled::WeakObject(owner);
            cell->playLocked = true;
        } else {
            JudasCompiled::Value replacement;
            try {
                if (!makeValue(*vm.ctx, world, *change, play.entityPrototype, replacement))
                    return reject("Invalid live value or unavailable entity.");
            } catch (const JudasCompiled::Limit &limit) {
                return reject(limit.what());
            }
            cell->value = std::move(replacement);
        }
        return true;
    }
    return reject("This field is not exposed for Play editing.");
}
