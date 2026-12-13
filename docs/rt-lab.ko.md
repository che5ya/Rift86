# Surface RT 원격 실기 시험

[English](rt-lab.md) · [빌드 안내](guide.ko.md)

첫 시험은 Rift86의 기존 `return42.exe`를 사용합니다. GitHub Actions의 Windows x64에서 같은 게스트를 확인한 뒤 ARM32 런타임을 빌드합니다. NAS가 빌드를 받고 관리자가 정확한 커밋과 SHA-256을 승인하면 Surface RT가 시험합니다. 출력 `42`, 표준 오류 없음, 종료 코드 0이 모두 확인되면 통과입니다. 기존 Windows 참조 워크플로는 계속 별도로 실행됩니다.

## Cloud와 연결 방식

계정에 실행 가능한 저장 환경 `Rift86`이 있고, `Rift86 main`과 `Win86emu master`가 연결되어 있습니다. CLI의 대화형 Cloud 작업에서 Debian 13.7 x86-64, Make 4.4.1, Python 3.12.14, HTTP/HTTPS 프록시 설정을 확인했습니다. 조사한 시점의 실제 작업 사본은 `work` 브랜치의 `78f9588`이었습니다. Clang, clang-cl, ARM32 LLVM-MinGW, Wine, PowerShell, Windows SDK는 확인되지 않았습니다. 비교 시험마다 커밋을 확인합니다. Windows 참조 작업은 별도의 GitHub Actions `windows-2022`에서 실행됩니다.

현재 Codex Cloud 공식 문서는 Tailscale 연결을 지원합니다. 직접 연결을 검증할 때는 전용 환경과 태그가 지정된 임시 VPN 장치에 NAS의 인증된 읽기 전용 HTTPS 상태 확인 주소만 허용합니다. 설정을 검토해 게시한 뒤 새 작업에서 공식 프록시와 인증된 TLS 요청으로 확인합니다. 이 계정에 적용된 VPN 설정과 NAS에 실제로 연결되는지는 확인 대기입니다. SMB는 실기 시험용 LAN 내부에서 사용합니다. [Cloud 환경 공식 문서](https://learn.chatgpt.com/docs/environments/cloud-environments#private-networking-vpn)

이번 경로는 NAS의 GitHub HTTPS 조회와 RT의 NAS SMB 조회를 사용합니다. 인터넷이나 Cloud에서 들어오는 공개 포트가 필요하지 않습니다. GitHub에 올라간 브랜치의 빌드를 시험할 수 있습니다.

## NAS 설치 및 빌드 승인

NAS에서 전용 계정, Python 3.9 이상과 GitHub CLI를 준비합니다. 작업 디렉터리와 브랜치명은 NAS에 맞게 지정합니다.

```sh
python3 tools/rt-lab/gateway.py --root /srv/rift86 --branch device-test/surface-rt-remote-tests init
python3 tools/rt-lab/gateway.py --root /srv/rift86 --branch device-test/surface-rt-remote-tests sync
```

`queue`는 RT 읽기 전용, `results`는 RT 결과 파일 생성과 이름 변경, `reports`는 RT 읽기 전용으로 공유합니다. `staged`와 `collected`는 NAS 계정만 사용합니다. 하위 파일에도 같은 권한이 적용되는지 RT 계정으로 확인합니다. SMB 3 인증과 서명을 사용하며 실기 시험용 LAN과 RT로 접근을 제한합니다. 시험 기기는 별도의 표준 사용자와 로컬 상태 디렉터리를 사용하고, 운영용 공유 및 인터넷 접근을 제한합니다.

`device-test/**` 브랜치에 푸시하면 전용 GitHub Actions가 실행됩니다. NAS에서 `stage RUN_ID`로 한 빌드를 받거나 `sync`를 주기적으로 호출할 수 있습니다. Gateway는 지정 브랜치의 성공한 빌드만 준비하고, Actions ZIP의 해시 및 파일 세 개의 PE 형식과 게스트 해시를 검증합니다. 커밋 및 Actions 실행 내역을 검토한 후 다음으로 승인합니다.

```sh
python3 tools/rt-lab/gateway.py --root /srv/rift86 --branch device-test/surface-rt-remote-tests \
  approve RUN_ID-ATTEMPT --revision FULL_COMMIT_SHA --sha256 ARTIFACT_SHA256
```

승인은 48시간 유효하며 재실행된 Actions 시도는 별도 승인이 필요합니다. GitHub 읽기와 결과 상태 쓰기 자격 증명은 Rift86에 한정합니다. [Actions 아티팩트 API](https://docs.github.com/en/rest/actions/artifacts) · [커밋 상태 API](https://docs.github.com/en/rest/commits/statuses)

### Synology DSM 공유 폴더

DSM에서 시험 전용 공유를 만들고 게스트 연결 제한을 유지합니다. RT는 전용 표준 사용자로 접속합니다. 게이트웨이의 비공개 디렉터리는 공유와 별도로 둡니다. DSM에서 실제 볼륨 위치를 확인하고, 아래처럼 각 공유의 경로를 직접 지정합니다. [Synology SMB 설정](https://kb.synology.com/en-global/DSM/help/SMBService/smbservice_smb_settings?version=7)

```sh
python3 tools/rt-lab/gateway.py --root /path/to/private/rift86 --branch device-test/surface-rt-remote-tests \
  --queue-dir /volume1/Rift86Queue --results-dir /volume1/Rift86Results \
  --reports-dir /volume1/Rift86Reports init
```

예약 작업에서는 같은 경로 옵션을 유지하고 `init`을 `sync`로 바꿉니다. `stage`, `approve`, `collect`를 호출할 때도 같은 경로를 사용합니다.

### Synology Container Manager 설치

컨테이너는 비공개 상태 볼륨과 시험용 폴더 세 개만 사용합니다. 보호된 DSM 프로젝트 디렉터리에 `tools/rt-lab`의 Dockerfile, Compose 파일, `gateway.py`, `nas_worker.py`를 배치하고, 프로젝트의 `.env`에서 `RIFT86_LAB_DIR`를 `queue`, `results`, `reports`가 있는 DSM 경로로 지정합니다. `rift86-gateway`라는 구성원 없는 DSM 그룹을 만들고, `queue`와 `reports`에는 쓰기, `results`에는 읽기 권한을 지정합니다. 네트워크를 차단한 초기화 컨테이너가 DSM 그룹 번호만 확인합니다. 게이트웨이는 로그인 계정과 분리된 전용 사용자 ID와 이 그룹으로 실행됩니다. RT는 별도 표준 SMB 계정으로 `queue`와 `reports`를 읽고 `results`에만 씁니다. 게스트 연결 제한을 유지합니다.

```sh
docker compose up -d --build
docker compose logs gateway
docker compose exec gateway python3 -B nas_worker.py configure-token
```

`che5ya/Rift86`에만 **Actions: Read** 권한이 있는 세부 권한 토큰을 입력합니다. 이 명령은 토큰을 비공개 볼륨에 저장하고 게이트웨이는 다음 조회부터 사용합니다. `reports/pending-approvals.json`과 Actions 실행 기록을 검토한 뒤 `docker compose exec gateway python3 -B nas_worker.py approve RUN_ID-ATTEMPT --revision FULL_COMMIT_SHA --sha256 ARTIFACT_SHA256`로 승인합니다.

## Surface RT 8.1 실행

별도 빌드 결과물 `rift86-rt-tools-*`에 있는 검토된 스크립트와 `Rift86RtLab.exe`를 같은 폴더에 한 번 설치하고 실행 프로세스에 수정 권한을 주지 않습니다. 시험 계정 전용 상태 폴더를 만듭니다. Windows RT 8.1에 포함된 Windows PowerShell 4.0은 `ConstrainedLanguage`를 사용합니다. PowerShell 7.1.7 공식 릴리스에는 Windows ARM32 ZIP이 있습니다. 기존에 설치한 두 환경에서 다음 시험을 각각 실행하여 실제 버전, ARM32 여부 및 언어 모드를 기록합니다. Windows Server에서는 Windows PowerShell 5.1 제한 언어 모드와 공식 PowerShell 7.1.7 x64를 사용해 호환성을 확인합니다. Windows RT의 4.0 및 7.1.7 ARM32 결과는 실기에서 확인합니다. [Windows RT PowerShell](https://learn.microsoft.com/en-us/powershell/module/microsoft.powershell.core/about/about_windows_rt?view=powershell-5.1) · [PowerShell 7.1.7 릴리스](https://github.com/PowerShell/PowerShell/releases/tag/v7.1.7)

```powershell
powershell.exe -NoProfile -File C:\Rift86Lab\Run-SurfaceRtSmoke.ps1 -Probe
pwsh.exe -NoProfile -File C:\Rift86Lab\Run-SurfaceRtSmoke.ps1 -Probe
```

예약 실행에 앞서 승인된 작업을 한 번 직접 시험합니다. 호환성을 확인한 PowerShell을 사용하고 공유 경로는 실제 UNC 경로로 바꿉니다.

```powershell
powershell.exe -NoProfile -File C:\Rift86Lab\Run-SurfaceRtSmoke.ps1 `
  -Queue '\\NAS\Rift86Queue' -Results '\\NAS\Rift86Results' -State 'C:\Rift86LabState'
```

실행기는 승인된 파일을 로컬에 복사해 Windows CNG로 해시를 확인합니다. 보조 프로그램이 허용하는 런타임 프로세스는 한 개이며, Windows Job Object에서 최대 20초 실행합니다. 중간에 끊긴 경우 이미 저장된 결과의 전송은 다시 시도합니다. 시험 완료 전에 중단됐다면 프로세스 종료를 확인하고, 이전 실행 잠금을 정리한 뒤 새 Actions 시도를 승인합니다.

Synology 공유를 쓰는 경우 검토된 `Install-SurfaceRtSchedule.ps1`과 `Rift86RtSmbCheck.exe`를 러너가 설치된 `%LOCALAPPDATA%\Rift86Lab`에 둡니다. 검증된 PowerShell 7.1.7 ARM32 창에서 설치 스크립트에 `-Share '\\NAS\archives' -CheckId ([Guid]::NewGuid().ToString('N'))`를 넘겨 실행합니다. Windows에서 비밀번호를 요청하면 시험용 `rift86-rt` 계정의 비밀번호를 입력합니다. NAS에 다른 SMB 계정으로 연결돼 있다면 동일 NAS에서 확인된 별도 주소나 별도 Windows 로그인 세션을 사용합니다.

작업은 Windows에 로그인한 사용자의 최소 권한으로 2분마다 실행하며 동시 실행은 한 개로 제한합니다. 매번 실행 전에 SMB 접속 계정을 확인합니다. 해당 `results/scheduler-CHECK_ID.json`이 NAS에 생기면, 예약 작업이 `rift86-rt`로 대기열을 읽고 결과 파일을 만든 뒤 이름을 바꾼 것입니다. Windows CI는 모의 SMB 연결로 작업 정의와 보고서 로직을 검사합니다. 실제 등록과 SMB 권한은 Surface RT의 확인 파일로 검증합니다.

## 결과 수집과 ARM32 앱

NAS에서 `collect RUN_ID-ATTEMPT` 또는 `sync`로 결과를 확인합니다. 전체 로그는 LAN 공유에 남고, 명시적으로 `--publish`를 사용할 때 결과와 빌드 링크만 공개 GitHub 커밋 상태 `Surface RT / return42`에 게시됩니다. Codex는 해당 커밋의 GitHub 상태로 결과를 읽을 수 있습니다.

설치된 공식 CLI에 실험적 `codex cloud list`, `codex cloud exec`가 있으며 ChatGPT 로그인도 확인했습니다. 현재 CLI의 대상 환경 조회 및 제출은 모두 사용 가능한 환경이 없다고 응답했습니다. 새 대화형 CLI 연결은 같은 ChatGPT 로그인으로 Rift86 환경을 선택해 실제 진단을 실행했습니다. `console`을 실행한 뒤 화면의 단축키로 Cloud와 Rift86 환경을 선택합니다. 자동 목록 내보내기 및 제출은 비대화형 CLI에 해당 환경이 표시되어야 가능합니다. [Codex CLI 명령](https://learn.chatgpt.com/docs/developer-commands?surface=cli)

```sh
python3 tools/rt-lab/cloud_relay.py console
python3 tools/rt-lab/cloud_relay.py --env ENV_ID list --reports /srv/rift86/reports
python3 tools/rt-lab/cloud_relay.py --env ENV_ID submit-probe --branch main --approve
```

별도 Actions 파일에서 검토한 `Rift86RtReports.exe`를 설치합니다. 첫 Win32 ARM32 앱은 아래 공유에서 RT 결과와 선택적으로 내보낸 Cloud 작업 목록을 읽습니다. GUI로 요청을 제출하는 단계는 Rift86 환경을 지원하는 공식 중계와 승인 절차가 확인된 뒤 연결합니다. NAS와 RT 장치에서의 실제 실행은 검증 대기입니다.

```powershell
.\Rift86RtReports.exe '\\NAS\Rift86Reports'
```

[검증 명령과 상세 운영 절차](rt-lab.md#verification-commands)
