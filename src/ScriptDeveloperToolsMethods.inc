void ScriptSystem::SetDebugger(ScriptDebugHandler handler, bool breakOnException) {
    m->CheckThread();
    if (m->debug && m->debug->inside)
        throw std::logic_error("cannot replace debugger inside a stop handler");
#ifdef JUDAS_COMPILED_OBJECTS
    if (!handler) {
        m->ctx->debugger = nullptr;
        m->debug.reset();
        return;
    }
    if (!Impl::DebugState::installed)
        throw std::logic_error("Fixed exports do not contain source debugger probes");
    if (!m->debug) m->debug = std::make_unique<Impl::DebugState>();
    m->debug->owner = &m->currentOwner;
    m->debug->slot = &m->currentSlot;
    m->debug->hook = Impl::DebugState::installed;
    m->debug->breakOnException = breakOnException;
    m->ctx->debugger = m->debug.get();
#else
    (void)breakOnException;
    if (!handler) {
        JS_SetExecutionHook(m->rt, nullptr, nullptr);
        if (m->debug)
            for (const auto &[atom, name] : m->debug->files) {
                (void)name;
                JS_FreeAtom(m->ctx, atom);
            }
        m->debug.reset();
        return;
    }
    if (!m->debug) m->debug = std::make_unique<Impl::DebugState>();
    JS_SetExecutionHook(m->rt, Impl::DebugHook, m.get());
#endif
    m->debug->handler = std::move(handler);
}
void ScriptSystem::SetBreakpoints(std::vector<ScriptBreakpoint> points) {
    m->CheckThread();
    if (!m->debug) return;
    if (points.size() > 256) points.resize(256);
    m->debug->points = std::move(points);
}
void ScriptSystem::BreakOnNextInstruction() {
    m->CheckThread();
    if (m->debug) m->debug->pauseNext = true;
}
const std::vector<std::string> &ScriptSystem::ConsoleMessages() const { return m->consoleMessages; }
bool ScriptSystem::HasReloaded() const { return m->reloaded; }

bool ScriptSystem::CheckSources(std::string &error) const {
    m->CheckThread();
    error.clear();
#ifdef JUDAS_COMPILED_OBJECTS
    if (!m->assets) {
        error = "script source check requires project assets";
        return false;
    }
    if (!JudasCompiled::ModuleHost::prepareReload)
        return m->CompiledSources(*m->assets, error);
    auto image = JudasCompiled::ModuleHost::prepareReload(*m->assets, error);
    return image && image->Poll(*m->assets, error, true) && error.empty();
#else
    Impl check(nullptr, m->assets);
    return m->CompileFor(check, error);
#endif
}

bool ScriptSystem::ReloadPending() const {
#ifdef JUDAS_COMPILED_OBJECTS
    return bool(m->pendingCode);
#else
    return false;
#endif
}

bool ScriptSystem::Reload(bool preserveState, std::string &error) {
    return ReloadStep(preserveState, error, true) == ScriptReloadStatus::Applied;
}

ScriptReloadStatus ScriptSystem::ReloadStep(bool preserveState, std::string &detail, bool wait) {
    using Status = ScriptReloadStatus;
    m->CheckThread();
    detail.clear();
    if (m->invocationDepth || (m->debug && m->debug->inside)) {
        detail = "reload requires a callback boundary";
        return Status::Failed;
    }
    auto reject = [&](const std::string &why) {
#ifdef JUDAS_COMPILED_OBJECTS
        m->pendingCode.reset();
#endif
        detail = why;
        return Status::Failed;
    };
    if (!m->world || !m->assets) return reject("script reload requires a project world");
    if (auto *network = m->world->NetworkIfLoaded(); network && network->Active())
        return reject("Close the network session before reloading scripts");
    if (auto session = m->world->SceneControl(); session && session->OperationInProgress())
        return reject("save or scene operation is pending; let it complete before reloading scripts");

#ifdef JUDAS_COMPILED_OBJECTS
    using Host = JudasCompiled::ModuleHost;
    if (!Host::prepareReload) return reject("Compiled players require a new export to change scripts");
    if (!m->pendingCode) {
        m->pendingPreserve = preserveState;
        m->pendingCode = Host::prepareReload(*m->assets, detail);
        if (!m->pendingCode) return Status::Failed;
        if (!wait) {
            detail = m->pendingCode->summary;
            return Status::Pending;
        }
    }
    if (!m->pendingCode->Poll(*m->assets, detail, wait)) {
        detail = m->pendingCode->summary;
        return Status::Pending;
    }
    auto candidate = std::move(m->pendingCode);
    if (!detail.empty()) return Status::Failed;
    preserveState = m->pendingPreserve;
    for (const auto &object : m->world->ScriptSlots())
        for (const auto &slot : object.scripts)
            if (slot.enabled) {
                const auto *record = m->assets->Find(slot.asset);
                if (!record || record->missing || record->type != AssetType::Script)
                    return reject("entity " + std::to_string(object.id) + ": missing script asset " + slot.asset);
            }
    auto replacement = std::make_unique<Impl>(m->world, m->assets);
    replacement->code = candidate->image;
#else
    (void)wait;
    auto replacement = std::make_unique<Impl>(m->world, m->assets);
    if (m->debug) replacement->debug = std::make_unique<Impl::DebugState>();
    if (!m->CompileFor(*replacement, detail)) return Status::Failed;
#endif
    // Capture after compilation. Fixed ticks can still advance the live state
    // while Play is waiting for a changed module to finish building.
    auto states = preserveState ? Capture(true) : std::vector<ScriptStateRecord>{};
    for (const auto &r : states)
        if (!ValidateJson(r.json, detail))
            return reject("cannot preserve faulted/non-JSON state; choose fresh reload or fix state: " + detail);
    replacement->budget = m->budget;
    replacement->reloaded = true;
    replacement->hasView = m->hasView;
    replacement->viewOrigin = m->viewOrigin;
    replacement->viewDirection = m->viewDirection;
    ScriptDebugHandler handler;
    std::vector<ScriptBreakpoint> points;
    bool onException = false;
    if (m->debug) {
        handler = m->debug->handler;
        points = m->debug->points;
#ifdef JUDAS_COMPILED_OBJECTS
        onException = m->debug->breakOnException;
#endif
        SetDebugger({});
    }
    std::vector<SceneObjectId> owners;
    for (const auto &[key, instance] : m->instances) {
        (void)instance;
        owners.push_back(key.first);
    }
    // Retire subscriptions, slot-owned UI and streaming requests before the
    // old closures are destroyed. Never move a VM value into the new world.
    RemoveEntities(owners);
#ifdef JUDAS_COMPILED_OBJECTS
    if (Host::active && Host::active->image == m->code) {
        Host::active->image = candidate->image;
        Host::active->summary = candidate->summary;
    }
#endif
    m = std::move(replacement);
    if (handler) {
        SetDebugger(std::move(handler), onException);
        SetBreakpoints(std::move(points));
    }
    if (!Restore(states, detail, false)) return Status::Failed;
    SynchronizeRuntime();
#ifdef JUDAS_COMPILED_OBJECTS
    if (!wait) detail = candidate->summary;
#endif
    return Status::Applied;
}

#ifndef JUDAS_COMPILED_OBJECTS
std::vector<ScriptDiagnostic> ScriptSystem::CheckProjectSources(const AssetDatabase& assets){
    std::vector<ScriptDiagnostic> result;
    for(const auto& [id,record]:assets.Records())if(record.type==AssetType::Script){
        // Independent compile/link state keeps one failed module from poisoning
        // the following result, and never runs user top-level expressions.
        Impl check(nullptr,&assets);auto* module=check.Module(record.relativePath);
        if(!module||JS_PrepareModule(check.ctx,JS_MKPTR(JS_TAG_MODULE,module))<0){
            result.push_back({0,0,id,"compile/link",record.relativePath+": "+Exception(check.ctx)});
            if(result.size()==128)break;
        }
    }
    return result;
}
#endif
