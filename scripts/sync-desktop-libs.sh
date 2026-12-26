#!/usr/bin/env bash
# Check or sync helm/libs/<lib>/{include,src,tests} against sibling ../<lib> repos.
#
#   scripts/sync-desktop-libs.sh --check [--skip-if-missing] [<lib>...]
#   scripts/sync-desktop-libs.sh --to-helm [<lib>...]
#   scripts/sync-desktop-libs.sh --from-helm [<lib>...]
#
# Modes:
#   --check            Verify include/, src/, and tests/ are byte-identical (default).
#   --to-helm          Copy include/, src/, and tests/ from ../<lib> into helm/libs/<lib>.
#   --from-helm        Copy include/, src/, and tests/ from helm/libs/<lib> into ../<lib>.
#   --skip-if-missing  In --check mode, exit 77 (CTest skip) if no sibling repos
#                      exist beside helm (e.g., standalone CI checkouts).
#
# Nothing is committed; review with git diff in each repo.
set -euo pipefail

usage() { sed -n '2,15p' "$0" | sed 's/^# \{0,1\}//'; exit "${1:-0}"; }

mode="check"
skip_if_missing=0
libs=()
while (($#)); do
    case "$1" in
        --check) mode="check" ;;
        --to-helm) mode="to-helm" ;;
        --from-helm) mode="from-helm" ;;
        --skip-if-missing) skip_if_missing=1 ;;
        -h|--help) usage 0 ;;
        -*) echo "unknown option: $1" >&2; usage 2 ;;
        *) libs+=("$1") ;;
    esac
    shift
done

helm="$(cd "$(dirname "$0")/.." && pwd)"
root="$(cd "$helm/.." && pwd)"

if ((${#libs[@]} == 0)); then
    libs=(broapps broclip brocred brompris broportal bropulse brosys brothumb brovfs)
fi

sync_subdir() {
    local src_dir="$1"
    local dst_dir="$2"
    rm -rf "$dst_dir"
    cp -a "$src_dir" "$dst_dir"
}

checked=0
drifted=0
synced=0

for lib in "${libs[@]}"; do
    emb="$helm/libs/$lib"
    sib="$root/$lib"
    if [[ ! -d "$emb" ]]; then
        echo "error: embedded library missing: $emb" >&2
        exit 2
    fi
    if [[ ! -d "$sib" ]]; then
        continue
    fi
    checked=$((checked + 1))

    for sub in include src tests; do
        [[ -d "$emb/$sub" || -d "$sib/$sub" ]] || continue
        if [[ "$mode" == "check" ]]; then
            if ! out="$(diff -rq --exclude='.DS_Store' "$sib/$sub" "$emb/$sub" 2>&1)"; then
                echo "DRIFT $lib/$sub:"
                printf '%s\n' "$out" | sed 's/^/  /'
                drifted=$((drifted + 1))
            fi
        elif [[ "$mode" == "to-helm" ]]; then
            if [[ -d "$sib/$sub" ]]; then
                if ! diff -rq --exclude='.DS_Store' "$sib/$sub" "$emb/$sub" >/dev/null 2>&1; then
                    sync_subdir "$sib/$sub" "$emb/$sub"
                    echo "synced ../$lib/$sub -> helm/libs/$lib/$sub"
                    synced=$((synced + 1))
                fi
            elif [[ -d "$emb/$sub" ]]; then
                rm -rf "$emb/$sub"
                echo "removed helm/libs/$lib/$sub (absent in ../$lib)"
                synced=$((synced + 1))
            fi
        elif [[ "$mode" == "from-helm" ]]; then
            if [[ -d "$emb/$sub" ]]; then
                if ! diff -rq --exclude='.DS_Store' "$emb/$sub" "$sib/$sub" >/dev/null 2>&1; then
                    sync_subdir "$emb/$sub" "$sib/$sub"
                    echo "synced helm/libs/$lib/$sub -> ../$lib/$sub"
                    synced=$((synced + 1))
                fi
            elif [[ -d "$sib/$sub" ]]; then
                rm -rf "$sib/$sub"
                echo "removed ../$lib/$sub (absent in helm/libs/$lib)"
                synced=$((synced + 1))
            fi
        fi
    done
done

if ((checked == 0)); then
    if [[ "$mode" == "check" && "$skip_if_missing" -eq 1 ]]; then
        echo "SKIP: no standalone sibling desktop library repos beside helm"
        exit 77
    fi
    echo "no standalone sibling desktop library repos found beside $helm"
    exit 0
fi

if [[ "$mode" == "check" ]]; then
    if ((drifted > 0)); then
        echo "FAILED: $drifted drifted tree(s) across $checked checked sibling lib(s)." >&2
        echo "Run scripts/sync-desktop-libs.sh --to-helm or --from-helm to reconcile." >&2
        exit 1
    fi
    echo "OK: all $checked embedded desktop libs match standalone siblings (include/, src/, and tests/)."
else
    echo "$synced subtree(s) synced across $checked sibling lib(s)."
fi
