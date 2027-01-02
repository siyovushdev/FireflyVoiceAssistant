#!/bin/bash
# PC -> the preconfigured RKLLM 2 development workspace. No release or unit changes.
set -euo pipefail
if [[ $# -lt 1 || $# -gt 2 || $1 == -* || ( $# == 2 && $2 != --restart ) ]]; then
    echo "Usage: $0 firefly@HOST [--restart]" >&2
    exit 2
fi
cd "$(git -C "$(dirname "$0")" rev-parse --show-toplevel)"
if [[ -n $(git status --porcelain) ]]; then
    echo "Commit the changes before updating Firefly." >&2
    exit 1
fi
head=$(git rev-parse HEAD)
work=/userdata/firefly-dev-rkllm2/work
temp=$(mktemp -d)
host=$1
mode=${2:-build}
remote=(ssh -S "$temp/ssh" "$host")
trap 'ssh -S "$temp/ssh" -O exit "$host" >/dev/null 2>&1 || true; rm -rf -- "$temp"' EXIT
npm --prefix src/admin/frontend run build
ssh -M -S "$temp/ssh" -fN "$host"
base=$("${remote[@]}" "cd $work && test -f build/CMakeCache.txt && git -C source rev-parse HEAD")
[[ $base =~ ^[0-9a-f]{40}$ ]]
git merge-base --is-ancestor "$base" "$head" || { echo "Device checkout has diverged." >&2; exit 1; }

# Transfer only missing commits. Keep object dependencies and unchanged asset timestamps.
if [[ $base != "$head" ]]; then
    git bundle create "$temp/change.bundle" HEAD "^$base"
    "${remote[@]}" "cd $work && cat > $head.bundle" < "$temp/change.bundle"
fi
rsync -rc --delete -e "ssh -S $temp/ssh" src/admin/frontend/dist/ "$host:$work/incoming-$head/"
"${remote[@]}" "cd $work && flock -n update.lock bash -s -- $base $head $mode" <<'BOARD'
set -euo pipefail
umask 077
base=$1 head=$2
if [[ $(git -C source rev-parse HEAD) != "$base" || -n $(git -C source status --porcelain) ]]; then
    echo "The development checkout changed. Check its status on Firefly." >&2
    exit 1
fi
if [[ $base != "$head" ]]; then
    git -C source fetch "$PWD/$head.bundle" HEAD
    [[ $(git -C source rev-parse FETCH_HEAD) == "$head" ]]
    git -C source switch --detach "$head"
    rm "$head.bundle"
fi
rsync -rc --delete "incoming-$head/" dist/
rm -rf -- "incoming-$head"
SOURCE_DATE_EPOCH=$(git -C source show -s --format=%ct HEAD)
export SOURCE_DATE_EPOCH
cmake -S source -B build
systemd-run --user --scope --quiet -p MemoryMax=1390M -p MemorySwapMax=0 \
    nice -n 17 ionice -c3 cmake --build build --parallel 1 --target firefly-demo
cmake --install build --prefix "$PWD/stage" --component firefly-dev
stage/bin/firefly-demo --build-identity | python3 -c '
import json, sys
v = json.load(sys.stdin)
if v["dirty"] or v["head"] != sys.argv[1]: sys.exit("Unexpected build identity")
print("Built", v["head"], "assets", v["admin_assets_sha256"])
' "$head"
[[ $3 == --restart ]] || exit 0
for program in stage/bin/firefly-{demo,mqtt-probe-worker,mqtt-publish-worker}; do
    libraries=$(ldd "$program")
    if grep -Eq 'not found|/deps/|/work/build/|/work/sdk/' <<< "$libraries"; then
        echo "Unexpected library paths for $program" >&2
        exit 1
    fi
done

# Only this board's development service may be refreshed. Never touch /opt releases.
unit=firefly-voice-assistant.service
bin=/userdata/firefly-dev-rkllm2/bin
pid=$(systemctl show "$unit" -p MainPID --value)
[[ $(readlink "/proc/$pid/exe") == "$bin/firefly-demo" ]] || { echo "Not running the development binary." >&2; exit 1; }
python3 - <<'PY'
import json, sys, urllib.request
for path in ('status', 'setup/status'):
    with urllib.request.urlopen('http://127.0.0.1:8080/api/'+path, timeout=5) as r:
        data = json.load(r)
    if path == 'status':
        if not data['runtime_ready'] or data['runtime_busy'] or data['stopping'] or data['needs_apply']:
            sys.exit('Runtime is not idle.')
    elif data['active']:
        sys.exit('Finish AI Setup before restarting.')
PY
changed=false
# Keep the already installed Light profile on the same revision as the
# executable. Model files and the private ARM64 environment stay external.
light="$bin/share/firefly/light9h"
if [[ -d "$light" ]]; then
    [[ $(realpath "$light") == "$light" ]] || exit 1
    cmake --install build --prefix "$PWD/stage" --component light9h
    candidate="$PWD/stage/share/firefly/light9h"
    cmp -s "$candidate/requirements.txt" "$light/requirements.txt" || {
        echo "Check the 9H Light Python environment before updating." >&2
        exit 1
    }
    # The worker verifies every artifact and runs a CPU warm-up before ready.
    ready=$(PYTHONPATH="$light/deps/site" timeout 45 /usr/bin/python3 -s -B -u \
        "$candidate/worker.py" --model-dir "$light/model" </dev/null)
    [[ $ready == '{"ready":true}' ]] || exit 1
    for name in light_model.py light_rules.py worker.py; do
        if ! cmp -s "$candidate/$name" "$light/$name"; then
            sudo -n install -m644 "$candidate/$name" "$light/.$name.new"
            sudo -n mv -T "$light/.$name.new" "$light/$name"
            changed=true
        fi
    done
fi
# The confirmed detector passes --retry to its local Python worker. Refresh
# that worker before replacing the executable, without changing model weights.
wake="$bin/share/firefly/wake"
if [[ -d "$wake" ]]; then
    [[ $(realpath "$wake") == "$wake" ]] || { echo "Expected a local development wake directory." >&2; exit 1; }
    cmp -s build/share/firefly/wake/amina-v3.tflite "$wake/amina-v3.tflite" || {
        echo "Update the development wake model separately before restarting." >&2
        exit 1
    }
    for name in amina_worker.py manifest.json; do
        if ! cmp -s "build/share/firefly/wake/$name" "$wake/$name"; then
            sudo -n install -m644 "build/share/firefly/wake/$name" "$wake/.$name.new"
            sudo -n mv -T "$wake/.$name.new" "$wake/$name"
            changed=true
        fi
    done
fi
for name in firefly-mqtt-probe-worker firefly-mqtt-publish-worker firefly-demo; do
    if ! cmp -s "stage/bin/$name" "$bin/$name"; then
        sudo -n install -m755 "stage/bin/$name" "$bin/.$name.new"
        sudo -n mv -T "$bin/.$name.new" "$bin/$name"
        changed=true
    fi
done
if [[ $changed == false ]]; then echo "No changes. Skipping restart."; exit 0; fi
sudo -n systemctl restart "$unit"
python3 - "$head" <<'PY'
import json, sys, time, urllib.request
deadline = time.monotonic() + 120
while time.monotonic() < deadline:
    try:
        with urllib.request.urlopen('http://127.0.0.1:8080/api/status', timeout=4) as r:
            s = json.load(r)
        if s['runtime_ready'] and not s['needs_apply'] and s['stt_ready'] and s['build']['head'] == sys.argv[1]:
            print('Ready', s['build']['head'], 'voice', s['voice'])
            break
    except OSError:
        pass
    time.sleep(1)
else:
    sys.exit('Runtime readiness was not confirmed. Check the service log.')
PY
BOARD
