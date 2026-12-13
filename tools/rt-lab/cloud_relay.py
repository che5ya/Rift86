"""Operator-only bridge to the installed Codex Cloud CLI."""

import argparse
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import re
import subprocess
import sys

from gateway import GatewayError, checked, stamp, write_json

ENVIRONMENT = re.compile(r"[a-zA-Z0-9_-]{8,128}(?:~[a-zA-Z0-9_-]{8,128})?")
TASK_ID = re.compile(r"[a-zA-Z0-9_-]{1,128}")
BRANCH = re.compile(r"(?:main|device-test/[a-zA-Z0-9][a-zA-Z0-9_/-]{0,100})")
PROBE = (
    "Read-only Rift86 environment probe for che5ya/Rift86. Follow AGENTS.md. "
    "Do not modify files, install packages, change settings, contact a private endpoint, "
    "read credentials, or open a pull request. Report the actual OS, CPU architecture, "
    "git revision, and available versions of make, Python, clang, clang-cl, armv7-w64-mingw32-clang, "
    "Windows SDK or MSVC, Wine, and PowerShell (if present). "
    "Identify whether repository Windows CI is separate from this task environment."
)


def codex(*arguments, timeout=45):
    env = os.environ.copy()
    for key in ("OPENAI_API_KEY", "CODEX_API_KEY"):
        env.pop(key, None)
    try:
        result = subprocess.run(["codex", *arguments], env=env, stdin=subprocess.DEVNULL,
                                capture_output=True, text=True, check=True, timeout=timeout)
        return result.stdout, result.stderr
    except subprocess.TimeoutExpired as error:
        raise GatewayError("Codex CLI timed out. Check Cloud before repeating a submission.") from error
    except (OSError, subprocess.CalledProcessError) as error:
        raise GatewayError(f"Codex CLI command failed ({arguments[0]} {arguments[1]}).") from error


def require_chatgpt_login():
    stdout, stderr = codex("login", "status")
    if "Logged in using ChatGPT" not in stdout + stderr:
        raise GatewayError("The relay needs its operator to sign in to Codex with ChatGPT.")


def export_list(environment, path):
    stdout, _ = codex("cloud", "list", "--env", environment, "--limit", "10", "--json")
    data = json.loads(stdout)
    tasks = data.get("tasks")
    if not isinstance(tasks, list):
        raise GatewayError("The CLI returned an unfamiliar Cloud list format.")
    items = []
    for task in tasks:
        task_id = task.get("id") or task.get("task_id")
        status = task.get("status") or task.get("state")
        if isinstance(status, dict):
            status = status.get("state") or status.get("status")
        if not isinstance(task_id, str) or not TASK_ID.fullmatch(task_id):
            raise GatewayError("The CLI returned an unfamiliar task identifier.")
        items.append({"id": task_id,
                      "status": status if isinstance(status, str) and TASK_ID.fullmatch(status)
                      else "unknown"})
    result = {"checked_utc": stamp(datetime.now(timezone.utc)), "tasks": items}
    if path is not None:
        write_json(path / "cloud-tasks.json", result)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--env", help="full ID of the operator-selected Rift86 Cloud environment")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("console", help="open the official interactive Cloud-capable CLI")
    commands.add_parser("list").add_argument("--reports", type=Path)
    probe = commands.add_parser("submit-probe")
    probe.add_argument("--branch", required=True)
    probe.add_argument("--approve", action="store_true", required=True)
    args = parser.parse_args()
    try:
        require_chatgpt_login()
        if args.command == "console":
            if not sys.stdin.isatty() or not sys.stdout.isatty():
                raise GatewayError("The interactive console requires an operator terminal.")
            return subprocess.call(["codex", "--no-daemon", "-c", "features.tui_multi_backend=true",
                                    "--sandbox", "read-only", "--ask-for-approval", "never"])
        environment = checked(ENVIRONMENT, args.env, "environment ID")
        if args.command == "list":
            print(json.dumps(export_list(environment, args.reports), indent=2))
        else:
            branch = checked(BRANCH, args.branch, "branch")
            stdout, _ = codex("cloud", "exec", "--env", environment,
                              "--branch", branch, "--attempts", "1", PROBE)
            print(stdout, end="")
        return 0
    except (OSError, ValueError, AttributeError, GatewayError) as error:
        print(f"Rift86 Cloud relay: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
