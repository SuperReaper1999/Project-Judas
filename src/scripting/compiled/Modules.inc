// Compiled module namespaces live for exactly one ScriptSystem. A cold
// reload rebuilds module scope, just like a new ordinary script session.
JSValue NamespaceLibrary() { return ctx->import("judas"); }

const std::vector<JudasCompiled::Module> &Registry() const {
    return code ? *code : JudasCompiled::projectModules();
}
const JudasCompiled::Module *CompiledModule(std::string_view name) const {
    for (const auto &m : Registry())
        if (m.path == name) return &m;
    return nullptr;
}
bool CompiledSources(const AssetDatabase &database, std::string &error) const {
    size_t count=0;
    for (const auto &[id,record] : database.Records()) {
        if (record.type != AssetType::Script) continue;
        // SetEffectiveRecords validates that replacement aliases share
        // owner, file and type. Compile and count the namespace only once.
        if (record.readOnly && !record.owner.empty() && !database.ModCatalog().empty() &&
            database.FindByRelativePath(record.relativePath) != &record)
            continue;
        ++count;
        const auto *entry=CompiledModule(record.relativePath);
        if (!entry || entry->id != id || record.missing) {
            error="native-only: unmatched script " + record.relativePath;
            return false;
        }
        std::ifstream stream(record.path,std::ios::binary);
        std::ostringstream source;
        source<<stream.rdbuf();
        if (!stream || source.str()!=entry->source) {
            error="native-only: script changed since export " + record.relativePath;
            return false;
        }
        for (auto dependency : entry->imports)
            if (dependency!="judas" && !database.ModuleImportAllowed(record.relativePath,std::string(dependency))) {
                error="native-only: import not allowed from " + record.relativePath + " to " + std::string(dependency);
                return false;
            }
    }
    if (count!=Registry().size()) {
        error="native-only: compiled registry differs from packaged project";
        return false;
    }
    return true;
}
// Link every reachable namespace before running the first user initializer.
// Live export getters can then see hoisted functions around a cycle while
// uninitialized lexical variables still raise a ReferenceError.
struct CompiledInstance {
    enum class State { New, Linked, Visiting, Done, Failed } state = State::New;
    JSValue body, failure;
    std::vector<CompiledInstance *> dependencies;
    size_t index=0, low=0, next=0;
};
std::map<std::string, CompiledInstance> compiledInstances;
JSValue CompiledNamespace(const std::string &path) {
    using State=CompiledInstance::State;
    if (path=="judas") return NamespaceLibrary();
    auto &root=compiledInstances[path];
    std::vector<std::string> graph{path};
    for (size_t i=0;i<graph.size();++i) {
        const auto key=graph[i];
        auto &record=compiledInstances[key];
        if (record.state!=State::New) continue;
        const auto *entry=CompiledModule(key);
        if (!entry) return JS_ThrowReferenceError(ctx,"uncompiled module %s",key.c_str());
        ctx->begin(budget);
        auto ns=ctx->make();
        ns.ptr->prototype={};
        record.body=JS_Call(ctx,ctx->function(entry->link,{}),ns,0,nullptr);
        if (JS_IsException(record.body)) return JS_EXCEPTION;
        ns.ptr->frozen=true;
        ctx->modules.emplace(key,ns);
        record.state=State::Linked;
        for (auto name:entry->imports) {
            if (name=="judas") continue;
            graph.emplace_back(name);
            record.dependencies.push_back(&compiledInstances[graph.back()]);
        }
    }
    if (root.state==State::Done) return ctx->import(path);
    if (root.state==State::Failed) { ctx->error=root.failure; return JS_EXCEPTION; }

    // Evaluate depth first, in import order, without C++ recursion. A cycle
    // completes together. Cache an error on every still-pending module so a
    // second script slot cannot re-run a failed initializer or see half a cycle.
    std::vector<CompiledInstance *> stack, pending;
    size_t serial=0;
    auto visit=[&](CompiledInstance *m) {
        m->state=State::Visiting;
        m->index=m->low=serial++;
        stack.push_back(m);
        pending.push_back(m);
    };
    auto failed=[&]() {
        for (auto *m:pending) {
            m->failure=ctx->error;
            m->state=State::Failed;
            m->body={};
        }
        return JS_EXCEPTION;
    };
    visit(&root);
    while (!stack.empty()) {
        auto *m=stack.back();
        if (m->next<m->dependencies.size()) {
            auto *dep=m->dependencies[m->next++];
            if (dep->state==State::Linked) visit(dep);
            else if (dep->state==State::Visiting) m->low=std::min(m->low,dep->index);
            else if (dep->state==State::Failed) { ctx->error=dep->failure; return failed(); }
            continue;
        }
        ctx->begin(budget);
        if (JS_IsException(JS_Call(ctx,m->body,{},0,nullptr))) return failed();
        m->body={};
        if (m->low==m->index) {
            while (true) {
                auto *member=pending.back();
                pending.pop_back();
                member->state=State::Done;
                if (member==m) break;
            }
        }
        stack.pop_back();
        if (!stack.empty()) stack.back()->low=std::min(stack.back()->low,m->low);
    }
    return ctx->import(path);
}
JSValue Namespace(const std::string &asset) {
    const auto *record=assets?assets->Find(asset):nullptr;
    if (!record || record->type!=AssetType::Script)
        return JS_ThrowReferenceError(ctx,"missing script asset %s",asset.c_str());
    return CompiledNamespace(record->relativePath);
}
