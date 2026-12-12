// Compiled module namespaces live for exactly one ScriptSystem. A cold
// reload rebuilds module scope, just like a new ordinary script session.
JSValue NamespaceLibrary() { return ctx->import("judas"); }

static const JudasCompiled::Module *CompiledModule(std::string_view name) {
    for (const auto &m : JudasCompiled::projectModules())
        if (m.path == name) return &m;
    return nullptr;
}
static bool CompiledSources(const AssetDatabase &database, std::string &error) {
    size_t count=0;
    for (const auto &[id,record] : database.Records()) {
        if (record.type != AssetType::Script) continue;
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
    if (count!=JudasCompiled::projectModules().size()) {
        error="native-only: compiled registry differs from packaged project";
        return false;
    }
    return true;
}
JSValue CompiledNamespace(const std::string &path) {
    if (auto it=ctx->modules.find(path);it!=ctx->modules.end()) return it->second;
    const auto *entry=CompiledModule(path);
    if (!entry) return JS_ThrowReferenceError(ctx,"uncompiled module %s",path.c_str());
    for (auto name:entry->imports)
        if (JS_IsException(CompiledNamespace(std::string(name)))) return JS_EXCEPTION;
    ctx->begin(budget);
    auto ns=JS_Call(ctx,ctx->function(entry->init,{}),{},0,nullptr);
    if (!JS_IsException(ns)) ctx->modules.emplace(path,ns);
    return ns;
}
JSValue Namespace(const std::string &asset) {
    const auto *record=assets?assets->Find(asset):nullptr;
    if (!record || record->type!=AssetType::Script)
        return JS_ThrowReferenceError(ctx,"missing script asset %s",asset.c_str());
    return CompiledNamespace(record->relativePath);
}
