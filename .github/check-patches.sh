#!/bin/bash
# Checks that the patches apply to the pinned and to the newest versions of LLVM and TPDE
#
# A patch that stops applying to a pinned version is an error. For the newest versions it is a warning.
set -uo pipefail
here=$(cd "$(dirname "$0")/.." && pwd) dir=$(mktemp -d) errors=0 warnings=0; trap 'rm -rf "$dir"' EXIT
llvm=https://github.com/llvm/llvm-project tpde=https://github.com/tpde2/tpde
tag=$(sed -n 's/^llvm_tag=//p' "$here/build.sh") rev=$(sed -n 's/^tpde_rev=//p' "$here/build.sh")
major=${tag#llvmorg-}; major=${major%%.*}
newest=$(git ls-remote --tags --refs $llvm "llvmorg-$major.*" | sed 's|.*/||' | grep -vE 'rc|init' | sort -V | tail -1)
report() { # level, source, commit, patch, result, details
  printf '%-7s  %s %s: %s\n' "$5" "$2" "${3:0:12}" "$4"
  [ "$5" = applies ] && { echo "| $2 | \`${3:0:12}\` | $4 | applies |" >> "$dir/table"; return; }
  echo "| $2 | \`${3:0:12}\` | $4 | **$5** |" >> "$dir/table"; printf '%s: %s\n%s\n\n' "$2" "$4" "$6" >> "$dir/details"
  sed 's/^/    /' <<< "$6"; echo "::$1 title=$2::$4 $5: $(head -1 <<< "$6")"
  if [ "$1" = error ]; then errors=$((errors + 1)); else warnings=$((warnings + 1)); fi
}
check() { # level, name, repository, tag or branch or commit, patches
  local level=$1 name=$2 url=$3 ref=$4 p log commit; shift 4
  local d=$dir/${name// /-}; git init -q "$d"
  git -C "$d" remote add origin "$url"; git -C "$d" config remote.origin.promisor true; git -C "$d" config remote.origin.partialclonefilter blob:none
  # only the files that the patches change
  git apply --numstat "$@" | cut -f3 | sort -u | sed 's|^|/|' | git -C "$d" sparse-checkout set --no-cone --stdin
  if ! log=$(git -C "$d" fetch -q --depth 1 --filter=blob:none origin "$ref" 2>&1 && git -C "$d" checkout -q FETCH_HEAD 2>&1); then
    report "$level" "$name" "$ref" "all patches" "no download" "$log"; return
  fi
  commit=$(git -C "$d" rev-parse HEAD)
  for p in "$@"; do # each on top of the ones before it, as in build.sh
    if log=$(git -C "$d" apply --check "$p" 2>&1); then git -C "$d" apply "$p"; report "$level" "$name" "$commit" "${p##*/}" applies ""
    else report "$level" "$name" "$commit" "${p##*/}" fails "$log"; fi
  done
}
check error "LLVM ${tag#llvmorg-} (pinned)" $llvm "refs/tags/$tag" "$here"/patches/*.patch
check warning "LLVM ${newest#llvmorg-} (newest release of $major)" $llvm "refs/tags/$newest" "$here"/patches/*.patch
check warning "LLVM main" $llvm refs/heads/main "$here"/patches/*.patch
check error "TPDE (pinned)" $tpde "$rev" "$here"/patches/tpde/*.patch
check warning "TPDE (newest)" $tpde HEAD "$here"/patches/tpde/*.patch
{
  [ $errors = 0 ] || printf '> [!CAUTION]\n> Patches that fail on a pinned version: %d. build.sh stops there.\n\n' $errors
  [ $warnings = 0 ] || printf '> [!WARNING]\n> Patches that fail on the newest upstream version: %d. The pinned versions still work.\n\n' $warnings
  printf '| Source | Commit | Patch | |\n|---|---|---|---|\n'; cat "$dir/table"
  [ ! -f "$dir/details" ] || { printf '\n```\n'; cat "$dir/details"; printf '```\n'; }
} >> "${GITHUB_STEP_SUMMARY:-/dev/null}"
[ $errors = 0 ]
