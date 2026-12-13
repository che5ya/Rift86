"""Run the NAS gateway with a private state volume and explicit operator approvals."""

import getpass
import os
from pathlib import Path
import stat
import sys
import tempfile
import time

import gateway

STATE = Path("/state")
QUEUE = Path("/shares/queue")
RESULTS = Path("/shares/results")
REPORTS = Path("/shares/reports")
TOKEN_FILE = STATE / "github-read-token"
POLL_SECONDS = 120


def assume_share_owner():
    queue = QUEUE.stat()
    if queue.st_uid < 1000:
        raise gateway.GatewayError("The queue must be owned by a dedicated DSM user, not a system account.")
    if os.geteuid() != 0:
        if os.geteuid() != queue.st_uid:
            raise gateway.GatewayError("The worker must run as the queue owner.")
        return
    state = STATE.stat()
    if state.st_uid == 0:
        os.chown(STATE, queue.st_uid, queue.st_gid)
    elif state.st_uid != queue.st_uid:
        raise gateway.GatewayError("The private volume belongs to another account.")
    os.setgroups([])
    os.setgid(queue.st_gid)
    os.setuid(queue.st_uid)


def open_lab():
    assume_share_owner()
    branch = os.environ.get("RIFT86_BRANCH", "device-test/surface-rt-remote-tests")
    lab = gateway.Gateway(STATE, branch, queue=QUEUE, results=RESULTS, reports=REPORTS)
    lab.initialize()
    for path in (QUEUE, REPORTS):
        with tempfile.NamedTemporaryFile(dir=path, prefix=".gateway-check-"):
            pass
    list(RESULTS.iterdir())
    return lab


def validate_token(token):
    if not 20 <= len(token) <= 1024 or not token.isascii() or any(
        not (character.isalnum() or character == "_") for character in token
    ):
        raise gateway.GatewayError("The GitHub credential has an invalid format.")
    return token


def configure_token():
    if not sys.stdin.isatty() or not sys.stderr.isatty():
        raise gateway.GatewayError("An operator terminal is required to enter a credential.")
    token = validate_token(getpass.getpass("Rift86 GitHub Actions read token: ").strip())
    with tempfile.NamedTemporaryFile(mode="w", encoding="ascii", dir=STATE,
                                     prefix=".credential-", delete=False) as target:
        temp = Path(target.name)
        try:
            target.write(token)
            target.flush()
            os.fsync(target.fileno())
            temp.replace(TOKEN_FILE)
        finally:
            temp.unlink(missing_ok=True)
    print("Credential saved in the private gateway volume.")


def load_token():
    os.environ.pop("GH_TOKEN", None)
    try:
        fd = os.open(TOKEN_FILE, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    except FileNotFoundError:
        return False
    with os.fdopen(fd, "r", encoding="ascii") as secret:
        info = os.fstat(secret.fileno())
        if not stat.S_ISREG(info.st_mode) or info.st_uid != os.geteuid() or info.st_mode & 0o077:
            raise gateway.GatewayError("Use an owner-only (0600) token file owned by the queue owner.")
        token = secret.read(1025).strip()
    os.environ["GH_TOKEN"] = validate_token(token)
    return True


def sync_worker(lab):
    previous = None
    while True:
        try:
            if not load_token():
                message = "Shares verified. Waiting for the operator's GitHub Actions read credential."
            else:
                with lab.lock():
                    result = lab.sync(False)
                    gateway.write_json(REPORTS / "pending-approvals.json", result["pending_approval"])
                message = (f"{len(result['pending_approval'])} awaiting approval, "
                           f"{len(result['results'])} device results, {len(result['errors'])} errors.")
                if result["errors"]:
                    message += " " + "; ".join(result["errors"])
        except (OSError, ValueError, gateway.GatewayError) as error:
            message = f"Gateway polling paused: {error}"
        if previous != message:
            print(message, flush=True)
        previous = message
        time.sleep(POLL_SECONDS)


def main():
    try:
        if not sys.argv[1:]:
            os.umask(0o027)
            sync_worker(open_lab())
            return 0
        assume_share_owner()
        if sys.argv[1:] == ["configure-token"]:
            configure_token()
            return 0
        if "--publish" in sys.argv[1:]:
            raise gateway.GatewayError("The Synology service uses a read-only GitHub credential.")
        if sys.argv[1] in {"stage", "sync"} and not load_token():
            raise gateway.GatewayError("A GitHub Actions read credential is needed to stage a build.")
        sys.argv[1:1] = [
            "--root", str(STATE), "--branch", os.environ.get("RIFT86_BRANCH", "device-test/surface-rt-remote-tests"),
            "--queue-dir", str(QUEUE), "--results-dir", str(RESULTS), "--reports-dir", str(REPORTS),
        ]
        return gateway.main()
    except (OSError, ValueError, gateway.GatewayError) as error:
        print(f"Rift86 NAS: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
