#pragma once

namespace ScriptBindings::LibraryParts {
inline constexpr char Networking[] = R"JS(
export class NetworkEntity {
    constructor(id, generation) {
        this.id = String(id);
        this.generation = generation;
    }
    // Roster scans can invoke these getters thousands of times per frame.
    // Keep the live bridge lookup but avoid the call helper's rest/spread array.
    get valid() {
        return globalThis.__judas("networkValid", this.id, this.generation);
    }
    get entity() {
        return entity(globalThis.__judas("networkEntry", this.id, this.generation, "entity"));
    }
    get owner() {
        return globalThis.__judas("networkEntry", this.id, this.generation, "owner");
    }
    set owner(value) {
        call("networkOwner", this.id, this.generation, value);
    }
    get state() {
        return globalThis.__judas("networkEntry", this.id, this.generation, "state");
    }
    set state(value) {
        call("networkState", this.id, this.generation, value);
    }
    forget() {
        return call("networkForget", this.id, this.generation);
    }
}
export const network = {
    host: (options = {}) => call("networkHost", options),
    join: (options = {}) => call("networkJoin", options),
    close: () => call("networkClose"),
    replicate: (value, options = {}) => {
        if (!(value instanceof Entity))
            throw new TypeError("Entity required");
        const id = call("networkReplicate", value.id, options);
        return new NetworkEntity(id, globalThis.__judas("networkInfo", "generation"));
    },
    sendInput: values => call("networkSendInput", values),
    input: peer => call("networkInput", String(peer)),
    setInterest: (position, radius) => call("networkInterest", position, radius),
    get mode() {
        return globalThis.__judas("networkInfo", "mode");
    },
    get status() {
        return globalThis.__judas("networkInfo", "status");
    },
    get error() {
        return globalThis.__judas("networkInfo", "error");
    },
    get peerId() {
        return globalThis.__judas("networkInfo", "peerId");
    },
    get port() {
        return globalThis.__judas("networkInfo", "port");
    },
    get launch() {
        return globalThis.__judas("networkInfo").launch;
    },
    get stats() {
        return globalThis.__judas("networkInfo").stats;
    },
    get peers() {
        return call("networkPeers").map(p => ({
            ...p,
            player: p.player ? new LocalPlayer(p.player) : null
        }));
    },
    get entities() {
        const generation = globalThis.__judas("networkInfo", "generation");
        return call("networkEntities", true).map(id => new NetworkEntity(id, generation));
    }
};
)JS";
} // namespace ScriptBindings::LibraryParts
