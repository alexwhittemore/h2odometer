# Sourced by the build scripts. Prints the short commit of HEAD, with
# "-dirty" if esphome/ has uncommitted changes, or "unknown" outside git.
firmware_git_commit() {
  commit=$(git -C "$1" rev-parse --short=7 HEAD 2>/dev/null) || { echo unknown; return; }
  if [ -n "$(git -C "$1" status --porcelain -- . 2>/dev/null)" ]; then commit="$commit-dirty"; fi
  echo "$commit"
}
