# Set up the environment to run Stage from this source tree.
#
# Usage (from any directory, in bash or zsh):
#   source /path/to/Stage/env.sh
#
# This file must be sourced, not executed, so the exports reach your shell.

# Locate the directory containing this script, in both zsh and bash.
if [ -n "${ZSH_VERSION:-}" ]; then
  STAGE_HOME="$(cd "$(dirname "${(%):-%x}")" && pwd)"
else
  STAGE_HOME="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
fi
export STAGE_HOME

# Search path for controller plugins (ctrl "name") and data files (rgb.txt etc.)
export STAGEPATH="$STAGE_HOME/examples/ctrl:$STAGE_HOME/worlds/benchmark:$STAGE_HOME/assets${STAGEPATH:+:$STAGEPATH}"

# libstage.dylib. Usually unnecessary for build-tree binaries (they carry an
# rpath to libstage/), but harmless and helps plugins loaded by other programs.
export DYLD_LIBRARY_PATH="$STAGE_HOME/libstage${DYLD_LIBRARY_PATH:+:$DYLD_LIBRARY_PATH}"

# Put the stage binary on PATH.
export PATH="$STAGE_HOME/libstage:$PATH"

echo "Stage environment set: STAGE_HOME=$STAGE_HOME"
