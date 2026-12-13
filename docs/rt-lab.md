# Remote checks on Surface RT

[한국어](rt-lab.ko.md) · [Build guide](guide.md)

The first device check is the original Rift86 `return42.exe` guest. Windows x64 runs it before Actions builds the ARM32 runtime. The NAS fetches the build, the operator approves its exact commit and digest, and the tablet runs the same guest. A pass requires output `42`, empty standard error, and exit code 0. The existing Windows workflows still provide their own reference results.

## Cloud and transport

The `Rift86` saved environment was visible and runnable in the desktop account, with Rift86 `main` and Win86emu `master` mounted. A read-only task started through the interactive Codex CLI observed Debian 13.7 x86-64 with Make 4.4.1 and Python 3.12.14. It found HTTP/HTTPS proxy variables and a `work` checkout at `78f9588`. Clang, clang-cl, LLVM-MinGW for ARM32, Wine, PowerShell and a Windows SDK were absent from the tools checked. Check the revision in each Cloud task before comparing results. The Windows reference jobs explicitly use the separate GitHub Actions `windows-2022` workers.

The current Codex Cloud documentation supports Tailscale. For a direct path, use a dedicated environment and a tagged ephemeral VPN identity with access only to an authenticated, read-only HTTPS health endpoint on the NAS. Verify the endpoint and its certificate in a newly started environment after reviewing and publishing any network settings. Use the configured HTTPS proxy and an HTTP secret or a scope-limited health credential. Use the operator-provided HTTPS URL for the optional probe below. A successful health check proves reachability only. The account's VPN configuration and actual NAS reachability are pending. Keep SMB on the lab LAN. [Cloud environments](https://learn.chatgpt.com/docs/environments/cloud-environments#private-networking-vpn)

```sh
status=$(curl --proto '=https' --fail --silent --show-error --head --connect-timeout 5 \
  --max-time 12 --output /dev/null --write-out '%{http_code}' -- "$RIFT86_NAS_HEALTH_URL") &&
  test "$status" = 200
```

The first implementation uses the alternative outbound path. GitHub Actions builds the artifact, the NAS polls GitHub over HTTPS, and Surface RT polls the NAS over authenticated SMB. This fits a stock RT installation and requires zero inbound traffic from the internet or Codex Cloud. It requires a pushed, reviewable Git ref. The direct path would make unpublished builds easier and needs private routing, a service and separate credentials.

## NAS

Install Python 3.9+ and GitHub CLI on the NAS or its supported Linux environment. Use a dedicated account and an operator-managed directory on a local NAS volume. These examples assume the repository checkout is the current directory. Substitute your own paths and trusted branch.

```sh
python3 tools/rt-lab/gateway.py --root /srv/rift86 --branch device-test/surface-rt-remote-tests init
python3 tools/rt-lab/gateway.py --root /srv/rift86 --branch device-test/surface-rt-remote-tests sync
```

Set up separate SMB shares and verify the effective permissions with the RT account before approving an artifact.

| Directory | Gateway account | RT account |
| --- | --- | --- |
| `staged`, `collected` | Read and write | Private |
| `queue` | Read and write | Read and traverse |
| `results` | Read and traverse | Create and rename results |
| `reports` | Read and write | Read and traverse |

Use inherited filesystem permissions/ACLs for the gateway account and the appropriate RT or reports group, including files renamed into place. Restrict SMB ingress to the lab network and the tablet, require authenticated SMB 3 with signing, and verify the NAS and RT can negotiate the configured security settings. Use a dedicated standard RT account with access to the lab shares and its protected local working directory. Isolate the tablet from production shares and block its internet egress for scheduled runs. Use a lab account for this older OS.

The build workflow runs for pushes to `device-test/**`. Once the workflow is on the default branch, an operator can also dispatch it against an eligible ref. The gateway allows only the configured branch and successful runs of this repository's device workflow. Stage a specific run by invoking `stage RUN_ID`, or periodically invoke `sync` under the NAS account. The gateway verifies the GitHub archive digest, the exact three expected files, their PE machine types and the fixed guest digest. Review the commit and Actions run before approving.

```sh
python3 tools/rt-lab/gateway.py --root /srv/rift86 --branch device-test/surface-rt-remote-tests \
  approve RUN_ID-ATTEMPT --revision FULL_COMMIT_SHA --sha256 ARTIFACT_SHA256
```

Approval makes an immutable job available for 48 hours. Each retry of an Actions run has a separate attempt and requires its own approval. GitHub's artifact and commit-status APIs define the outbound integration. A read credential needs access only to Actions for this repository. Add repository-specific Commit statuses write permission only to the credential used for optional publishing. [Artifact API](https://docs.github.com/en/rest/actions/artifacts) · [Commit status API](https://docs.github.com/en/rest/commits/statuses)

### Synology DSM shared folders

In DSM, create dedicated shared folders for the queue, results and optional reports using the permissions table. Use an authenticated standard user from the tablet. Keep the gateway root in the NAS account's private directory. DSM creates shared folders at volume-specific locations. Pass their actual local paths to each gateway invocation, including its scheduled invocation. These example paths use `/volume1`. [Synology SMB settings](https://kb.synology.com/en-global/DSM/help/SMBService/smbservice_smb_settings?version=7)

```sh
python3 tools/rt-lab/gateway.py --root /path/to/private/rift86 --branch device-test/surface-rt-remote-tests \
  --queue-dir /volume1/Rift86Queue --results-dir /volume1/Rift86Results \
  --reports-dir /volume1/Rift86Reports init
```

Substitute `sync` for `init` in the scheduled invocation. Keep the same directory arguments for `stage`, `approve` and `collect`.

### Synology Container Manager

The container runs the existing gateway with a private state volume and binds only the three lab directories. Container Manager separates the gateway dependencies from DSM packages. Build the service from `tools/rt-lab` and set `RIFT86_LAB_DIR` in the project's `.env` file to the DSM directory that contains `queue`, `results` and `reports`. Use a protected project directory. Create the empty DSM group `rift86-gateway` and explicitly grant it write access to `queue` and `reports` and read access to `results`. A network-disabled setup container resolves the exact group from DSM. The gateway then uses its own non-login user ID and that group. The tablet uses a separate standard SMB account. The queue and reports allow that account to read, and results allow it to write. Keep guest access disabled.

```sh
docker compose up -d --build
docker compose logs gateway
docker compose exec gateway python3 -B nas_worker.py configure-token
```

Enter a fine-grained GitHub token scoped to `che5ya/Rift86` with **Actions: Read** when prompted. The operator command stores it in the private volume and the running gateway picks it up during the next poll. Review `reports/pending-approvals.json` and the linked Actions run before running `docker compose exec gateway python3 -B nas_worker.py approve RUN_ID-ATTEMPT --revision FULL_COMMIT_SHA --sha256 ARTIFACT_SHA256`. The read-only service credential handles build retrieval. Commit-status publication can use the separately configured operator workflow above.

## Surface RT 8.1

Install the reviewed script and `Rift86RtLab.exe` side by side from the separate `rift86-rt-tools-*` artifact once. Protect both against modification by the test process. Create a private local state directory owned by the standard test account. Use the device's existing third-party desktop execution setup. The script selects the one supported test and calls the local helper to verify payload SHA-256 with Windows CNG. The helper starts the windowless runtime in a Windows Job Object with a single-process limit and a 20-second timeout. The network and account isolation further constrain the runtime. Keep executable data and logs in the private state directory.

Run the local capability check with Windows PowerShell 4.0 and, if installed, the existing PowerShell 7.1.7 ARM32. Capture the reported version, architecture and language mode. Microsoft documents Windows RT 8.1 PowerShell 4.0 as ConstrainedLanguage. The official 7.1.7 release includes a Windows ARM32 ZIP. Actual Windows RT compatibility requires the device check. Windows Server CI checks Windows PowerShell 5.1 in ConstrainedLanguage and the official PowerShell 7.1.7 x64 release separately. [PowerShell on Windows RT](https://learn.microsoft.com/en-us/powershell/module/microsoft.powershell.core/about/about_windows_rt?view=powershell-5.1) · [PowerShell 7.1.7 release](https://github.com/PowerShell/PowerShell/releases/tag/v7.1.7)

```powershell
powershell.exe -NoProfile -File C:\Rift86Lab\Run-SurfaceRtSmoke.ps1 -Probe
pwsh.exe -NoProfile -File C:\Rift86Lab\Run-SurfaceRtSmoke.ps1 -Probe
```

Verify the first approved job in an interactive run before relying on a schedule. Use the PowerShell executable that passed the probe and substitute the actual UNC paths.

```powershell
powershell.exe -NoProfile -File C:\Rift86Lab\Run-SurfaceRtSmoke.ps1 `
  -Queue '\\NAS\Rift86Queue' -Results '\\NAS\Rift86Results' -State 'C:\Rift86LabState'
```

One invocation runs at most one new job. An interrupted job keeps its local state so the tablet can retry publishing a completed result without executing the same binaries again. For an interruption before completion, confirm no process is active, resolve any stale `active` state, then approve a fresh Actions attempt. Retain captured output until it is collected, and archive old run directories and expired approvals during normal lab maintenance.

For the Synology layout, copy the reviewed `Install-SurfaceRtSchedule.ps1` and `Rift86RtSmbCheck.exe` beside the installed runner in `%LOCALAPPDATA%\Rift86Lab`. Run the installer in the tested PowerShell 7.1.7 ARM32 session with `-Share '\\NAS\archives' -CheckId ([Guid]::NewGuid().ToString('N'))`. Use the Windows prompt for the `rift86-rt` password if needed. If an existing SMB session uses another account, use a verified alternate address for the same NAS or a separate Windows sign-in.

The task runs every two minutes with the signed-in Windows user's least privileges and ignores overlapping starts. The native verifier checks the SMB account before each run. A matching `results/scheduler-CHECK_ID.json` records that a scheduled process read the queue and created and renamed a result file as `rift86-rt`. The Windows reference workflow checks the task definition and report logic with simulated SMB connections. Actual registration and SMB permissions require the Surface RT access proof.

## Returning results to Cloud

Run `collect RUN_ID-ATTEMPT` or `sync` to validate the tablet report and update `reports/latest-device.json`. Device information, PowerShell version, build hash, stdout and stderr stay on the lab shares. Add `--publish` to publish the bounded outcome and link to the build in the public commit status `Surface RT / return42`. A Cloud task can look up those statuses through GitHub for the exact tested commit. A compile result and a device result remain separately identifiable.

## Codex CLI and ARM32 viewer

The installed CLI advertised experimental `codex cloud list` and `codex cloud exec` and reported ChatGPT sign-in. Its scoped list and submission both reported that the workspace had zero available environments, despite the desktop account showing the saved Rift86 environment. The newer, experimental interactive backend reached the saved environment and ran the read-only probe using the same ChatGPT login. Run the interactive console, use the host shortcut to choose Cloud, then use the environment shortcut to choose Rift86. The list export and automatic probe submission require the noninteractive CLI to expose the chosen environment. Treat an unconfirmed submission as ambiguous and check Cloud before reattempting. [Codex CLI commands](https://learn.chatgpt.com/docs/developer-commands?surface=cli)

```sh
python3 tools/rt-lab/cloud_relay.py console
python3 tools/rt-lab/cloud_relay.py --env ENV_ID list --reports /srv/rift86/reports
python3 tools/rt-lab/cloud_relay.py --env ENV_ID submit-probe --branch main --approve
```

Use an operator session, with the operator's ChatGPT credentials stored by Codex. Expose only the small optional task list to the device through the reports share. The ARM32 Win32 first-stage app shows the device report and the optional Cloud list. Install the independently reviewed `Rift86RtReports.exe` from its separate Actions artifact. Run it with the read-only report share as its sole argument.

```powershell
.\Rift86RtReports.exe '\\NAS\Rift86Reports'
```

GUI submission can follow once the supported Cloud interface works against this environment. That stage needs a reviewable Rift86 request and explicit operator approval before submission. The current GUI opens the two known reports and handles an unavailable share. Its actual execution, plus the complete NAS and RT path, requires lab hardware.

## Verification commands

```sh
python3 -B -m unittest discover -s tools/rt-lab -p 'test_*.py'
make runner-arm
armv7-w64-mingw32-clang -std=c11 -Wall -Wextra -Werror -Os -municode \
  -Wl,--subsystem,windows:6.03 tools/rt-lab/report-viewer.c -lshell32 -lgdi32 -o build/Rift86RtReports.exe
armv7-w64-mingw32-clang -std=c11 -Wall -Wextra -Werror -Os -municode \
  -Wl,--subsystem,console:6.03 tools/rt-lab/device-helper.c -lbcrypt -o build/Rift86RtLab.exe
```
