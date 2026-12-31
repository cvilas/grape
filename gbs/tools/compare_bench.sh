#!/bin/bash
# Compare the benchmarks of a module between a commit and the working tree.
#
# Usage: compare_bench.sh <module> [<commit>] [-- <benchmark arguments>]
#
#   <module>  Module with a benchmark program named 'bench'. See define_module_bench()
#   <commit>  What to compare with. Default: where the current branch left main
#
# Examples:
#   gbs/tools/compare_bench.sh plot
#   gbs/tools/compare_bench.sh splat v1.3.0 -- ~/scenes/garden.ply
#   gbs/tools/compare_bench.sh splat HEAD -- --benchmark_filter=Sort
#
# Both versions run the benchmark in the working tree, so it must also compile against <commit>.
# They run in turns, so that changes in CPU temperature and load affect both. Close other programs.
#
# Optional environment variables:
#   PRESET  CMake preset to build with. Default: llvm
#   ROUNDS  Number of times to run each version. Default: 3
#
# Builds in build/bench. To clean up: git worktree remove --force build/bench/base; rm -r build/bench

set -euo pipefail

usage() {
  sed -n '2,/^$/{/^#/s/^# \{0,1\}//p}' "$0"
  exit 1
}

[[ $# -ge 1 && $1 != -* ]] || usage
module=$1
shift
commit=""
if [[ $# -ge 1 && $1 != -- ]]; then
  commit=$1
  shift
fi
[[ $# -eq 0 || $1 == -- ]] || usage
shift $(($# > 0))

root=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
commit=$(git -C "$root" rev-parse --verify "${commit:-$(git -C "$root" merge-base HEAD origin/main)}^{commit}")
examples=$(cd "$root" && git ls-files -co --exclude-standard "modules/**/$module/examples/bench.cpp" | head -1)
[[ -n $examples ]] || { echo "Module '$module' has no examples/bench.cpp"; exit 1; }
examples=$(dirname "$examples")
work=$root/build/bench
rounds=${ROUNDS:-3}
results=$work/results/$module
mkdir -p "$results"
rm -f "$results"/*.csv

# Check out the commit, with the benchmark from the working tree
if [[ ! -e $work/base/.git ]]; then
  git -C "$root" worktree prune
  git -C "$root" worktree add --quiet --detach "$work/base" "$commit"
fi
git -C "$work/base" checkout --quiet --force --detach "$commit"
mkdir -p "$work/base/$examples"
cp "$root/$examples"/{bench.cpp,CMakeLists.txt} "$work/base/$examples/"

build() { # build <version> <source directory>
  echo "Building $1"
  if ! { cmake --preset "${PRESET:-llvm}" -S "$2" -B "$work/$1-build" -DBUILD_MODULES="$module" \
           -DENABLE_LINTER=OFF -DENABLE_FORMATTER=OFF &&
         cmake --build "$work/$1-build" --parallel --target "grape_${module}_bench"; } > "$work/$1.log" 2>&1; then
    grep -iE "error" -A5 "$work/$1.log" | head -30
    echo "Failed. See $work/$1.log"
    exit 1
  fi
}
build base "$work/base"
build new "$root"

for round in $(seq "$rounds"); do
  for version in base new; do
    echo "Round $round of $rounds: $version"
    "$work/$version-build/bin/grape_${module}_bench" --benchmark_format=csv "$@" \
      > "$results/$version.$round.csv" 2> "$results/$version.log" ||
      { cat "$results/$version.log"; exit 1; }
  done
done

# CSV columns: name, iterations, real_time, cpu_time, time_unit, ...
echo
echo "$(git -C "$root" log -1 --format='base: %h %s' "$commit")"
echo "Median of $rounds rounds. Ratio above 1: the working tree is faster"
awk '
  function median(version, name, field,    n, i, j, t, v) {
    n = count[version, name]
    for (i = 1; i <= n; ++i) v[i] = value[version, name, field, i]
    for (i = 2; i <= n; ++i) {
      for (j = i; j > 1 && v[j - 1] > v[j]; --j) { t = v[j]; v[j] = v[j - 1]; v[j - 1] = t }
    }
    return n % 2 ? v[(n + 1) / 2] : (v[n / 2] + v[n / 2 + 1]) / 2
  }
  function ratio(before, after) { return after > 0 ? before / after : 0 }
  /^"/ {
    name = $0; sub(/^"/, "", name); sub(/",.*/, "", name)
    gsub(/\/(iterations:[0-9]+|process_time|real_time)/, "", name)
    rest = $0; sub(/^"[^"]*",/, "", rest); split(rest, column, ",")
    version = FILENAME ~ /\/base\.[0-9]+\.csv$/ ? "base" : "new"
    n = ++count[version, name]
    value[version, name, "real", n] = column[2] + 0
    value[version, name, "cpu", n] = column[3] + 0
    unit[name] = column[4]
    if (!(name in seen)) { seen[name] = 1; names[++num_names] = name }
    if (length(name) > width) width = length(name)
  }
  END {
    printf "\n%-*s  %31s   %31s\n", width, "", "-------- elapsed time --------", "---------- CPU time ----------"
    printf "%-*s  %10s %10s %9s   %10s %10s %9s\n", width, "", "base", "new", "ratio", "base", "new", "ratio"
    for (i = 1; i <= num_names; ++i) {
      name = names[i]
      if (!count["base", name] || !count["new", name]) continue
      rb = median("base", name, "real"); rn = median("new", name, "real")
      cb = median("base", name, "cpu"); cn = median("new", name, "cpu")
      printf "%-*s  %10.3f %10.3f %8.2fx   %10.3f %10.3f %8.2fx  %s\n", width, name, rb, rn, ratio(rb, rn), cb, cn, ratio(cb, cn), unit[name]
    }
  }' "$results"/base.*.csv "$results"/new.*.csv | tee "$results/summary.txt"
