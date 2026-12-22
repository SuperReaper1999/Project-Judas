# Installed Play and Export use the same non-interactive resolver. Never source
# shell profiles, read .nvmrc from a project or install a runtime implicitly.
set -eu
fail() {
    printf '%s\n' "$1" >&2
    exit 127
}
usable() {
    case "$1" in
        /*) [ -f "$1" ] && [ -x "$1" ] ;;
        *) return 1 ;;
    esac
}

if [ -n "${JUDAS_NODE:-}" ]; then
    usable "$JUDAS_NODE" || fail "JUDAS_NODE must be an absolute path to an executable Node.js binary."
    exec "$JUDAS_NODE" "$@"
fi

# Skip relative and empty entries, even when the editor was opened from a game.
paths=${PATH:-}:
while [ -n "$paths" ]; do
    dir=${paths%%:*}
    paths=${paths#*:}
    if [ -n "$dir" ] && usable "$dir/node"; then
        exec "$dir/node" "$@"
    fi
done

if [ -n "${NVM_BIN:-}" ] && usable "$NVM_BIN/node"; then
    exec "$NVM_BIN/node" "$@"
fi
nvm=${NVM_DIR:-}
if [ -z "$nvm" ] && [ -n "${HOME:-}" ]; then nvm=$HOME/.nvm; fi
case "$nvm" in
    /*)
        # A numeric default (20, v20.2, etc.) selects the newest matching
        # installed release. Other aliases are never evaluated as shell code.
        version=
        if [ -f "$nvm/alias/default" ] && [ -r "$nvm/alias/default" ]; then
            IFS= read -r version < "$nvm/alias/default" || :
        fi
        version=${version#v}
        case "$version" in *[!0-9.]*|.*|*..*|*.) version= ;; esac
        match=
        for binary in "$nvm"/versions/node/v[0-9]*/bin/node; do
            usable "$binary" || continue
            release=${binary%/bin/node}
            release=${release##*/v}
            case "$release" in *[!0-9.]*|*..*|*.) continue ;; esac
            if [ -n "$version" ]; then
                case "$release." in "$version."*) ;; *) continue ;; esac
            fi
            if [ -n "$match" ]; then
                [ -n "$version" ] || fail "Multiple Node.js installs found. Set JUDAS_NODE to the absolute node path or set a numeric NVM default."
                newest=$(printf '%s\n' "$best" "$release" | /usr/bin/sort -V | /usr/bin/tail -1)
                [ "$newest" = "$release" ] || continue
            fi
            match=$binary
            best=$release
        done
        if [ -n "$match" ]; then exec "$match" "$@"; fi
        ;;
esac
fail "Node.js not found for JudasJS. Install Node.js or set JUDAS_NODE to its absolute path and restart the editor."
