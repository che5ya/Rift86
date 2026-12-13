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
IDENTITY = Path("/identity/gid")
SERVICE_UID = 65532
POLL_SECONDS = 120


def gateway_gid():
    fd = os.open(IDENTITY, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    with os.fdopen(fd, "r", encoding="ascii") as source:
        info = os.fstat(source.fileno())
        if not stat.S_ISREG(info.st_mode) or info.st_uid != 0 or info.st_mode & 0o022:
            raise gateway.GatewayError("The gateway group record must be root-owned and read-only.")
        value = source.read(12).strip()
    if not value.isascii() or not value.isdecimal() or not 1000 <= int(value) < 2**31:
        raise gateway.GatewayError("The gateway group ID is invalid.")
    return int(value)


def assume_gateway_identity():
    gid = gateway_gid()
    if os.geteuid() != 0:
        if (os.geteuid(), os.getegid()) != (SERVICE_UID, gid):
            raise gateway.GatewayError("The worker must use the isolated gateway identity.")
        return
    state = STATE.stat()
    if state.st_uid == 0:
        os.chown(STATE, SERVICE_UID, gid)
    elif (state.st_uid, state.st_gid) != (SERVICE_UID, gid):
        raise gateway.GatewayError("The private volume belongs to another identity.")
    os.setgroups([])
    os.setgid(gid)
    os.setuid(SERVICE_UID)


def open_lab():
    assume_gateway_identity()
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
        assume_gateway_identity()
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
