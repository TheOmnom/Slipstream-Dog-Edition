"""Fetch the latest upstream Slipstream snapshot and rebase Dog Edition commits onto it."""

import argparse
import json
import os
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
BASE_FILE = REPO_ROOT / ".upstream-base.json"


def git(args: list[str], capture: bool = False) -> str:
    res = subprocess.run(
        ["git", "-C", str(REPO_ROOT)] + args,
        text=True,
        capture_output=capture,
        check=True,
    )
    return res.stdout.strip() if capture else ""


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ref", default="main", help="Upstream branch or tag to sync (default: main)")
    parser.add_argument("--dry-run", action="store_true", help="Fetch and show whether upstream changed without rebasing")
    args = parser.parse_args()

    dirty = git(["status", "--porcelain"], capture=True)
    if dirty:
        print("ERROR: Working tree has uncommitted changes. Commit or stash them before syncing upstream.")
        return 1

    base_info = json.loads(BASE_FILE.read_text(encoding="utf-8")) if BASE_FILE.exists() else {}
    prev_commit = base_info.get("commit", "")
    upstream_url = base_info.get("upstream_url", "https://git.slipstreamviewer.org/sky_line/Slipstream.git")

    print(f"Fetching --depth 1 from upstream ({args.ref}) ...")
    git(["fetch", "--depth", "1", upstream_url, args.ref])
    fetch_commit = git(["rev-parse", "FETCH_HEAD"], capture=True)
    fetch_tree = git(["rev-parse", "FETCH_HEAD^{tree}"], capture=True)
    cur_sync_tree = git(["rev-parse", "upstream-sync^{tree}"], capture=True)

    shallow_file = REPO_ROOT / ".git" / "shallow"
    if shallow_file.exists():
        shallow_file.unlink()

    if fetch_tree == cur_sync_tree:
        print(f"Already up to date with upstream ({fetch_commit[:10]}).")
        return 0

    print(f"Upstream changed: {prev_commit[:10] or 'unknown'} -> {fetch_commit[:10]}")
    if args.dry_run:
        return 0

    parent = git(["rev-parse", "upstream-sync"], capture=True)
    msg = f"Sync upstream Slipstream {args.ref} ({fetch_commit})"
    new_sync = git(["commit-tree", fetch_tree, "-p", parent, "-m", msg], capture=True)
    git(["update-ref", "refs/heads/upstream-sync", new_sync])
    git(["reflog", "expire", "--expire=now", "--all"])
    git(["gc", "--prune=now"])

    print(f"Rebasing main onto upstream-sync ({new_sync[:10]}) ...")
    try:
        git(["rebase", "upstream-sync", "main"])
    except subprocess.CalledProcessError:
        print("\nRebase hit conflicts. Resolve them, run `git rebase --continue`, then update .upstream-base.json.")
        return 2

    base_info["tag"] = args.ref
    base_info["commit"] = fetch_commit
    base_info["upstream_url"] = upstream_url
    BASE_FILE.write_text(json.dumps(base_info, indent=2) + "\n", encoding="utf-8")
    git(["add", ".upstream-base.json"])
    git(["commit", "-m", f"chore: record upstream base {fetch_commit[:10]}"])
    print("Done! Push both branches when ready: git push origin upstream-sync main")
    return 0


if __name__ == "__main__":
    sys.exit(main())
