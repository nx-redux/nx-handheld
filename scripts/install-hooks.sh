#!/usr/bin/env bash
#
# Installs git hooks for the NextUI-Redux project.
# Run once after cloning: ./scripts/install-hooks.sh

set -euo pipefail

# The main checkout, also when run from a worktree: worktrees share its hooks, and
# a link into a worktree would dangle once that is removed.
REPO_ROOT="$(dirname "$(git rev-parse --path-format=absolute --git-common-dir)")"
HOOKS_DIR="$REPO_ROOT/.git/hooks"
SCRIPTS_DIR="$REPO_ROOT/scripts"

echo "Installing git hooks..."

ln -sf "$SCRIPTS_DIR/pre-commit" "$HOOKS_DIR/pre-commit"
chmod +x "$SCRIPTS_DIR/pre-commit"

echo "Done. Pre-commit hook installed."
