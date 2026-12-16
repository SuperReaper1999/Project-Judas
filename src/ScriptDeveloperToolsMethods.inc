void ScriptSystem::SetDebugger(ScriptDebugHandler handler, bool breakOnException) {
    m->CheckThread();
    if (m->debug && m->debug->inside)
        throw std::logic_error("cannot replace debugger inside a stop handler");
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
    if (!m->assets) {
        error = "script source check requires project assets";
        return false;
    }
    if (!JudasCompiled::ModuleHost::prepareReload)
        return m->CompiledSources(*m->assets, error);
    auto image = JudasCompiled::ModuleHost::prepareReload(*m->assets, error);
    return image && image->Poll(*m->assets, error, true) && error.empty();
}

bool ScriptSystem::ReloadPending() const {
    return bool(m->pendingCode);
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
        m->pendingCode.reset();
        detail = why;
        return Status::Failed;
    };
    if (!m->world || !m->assets) return reject("script reload requires a project world");
    if (auto *network = m->world->NetworkIfLoaded(); network && network->Active())
        return reject("Close the network session before reloading scripts");
    if (auto session = m->world->SceneControl(); session && session->OperationInProgress())
        return reject("save or scene operation is pending; let it complete before reloading scripts");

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
        onException = m->debug->breakOnException;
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
    if (Host::active && Host::active->image == m->code) {
        Host::active->image = candidate->image;
        Host::active->summary = candidate->summary;
        Host::active->restoreWarnings = std::move(candidate->restoreWarnings);
    }
    m = std::move(replacement);
    if (handler) {
        SetDebugger(std::move(handler), onException);
        SetBreakpoints(std::move(points));
    }
    if (!Restore(states, detail, false)) return Status::Failed;
    SynchronizeRuntime();
    if (!wait) detail = candidate->summary;
    return Status::Applied;
}
