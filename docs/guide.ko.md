# Rift86 빌드 및 실행 안내

[README](../README.ko.md) · [English](guide.md) · [시험 기록](test-results.ko.md)

[Windows RT 데스크톱 런처](#windows-rt-데스크톱-런처) · [Linux에서 실행](#linux에서-게스트-pe32-파일-실행) · [ARM32 교차 빌드](#arm32-어댑터-교차-빌드)

앱 시험 · [통합 사용성 패키지](#세-앱-사용성-시험) · [7-Zip](#7-zip-2501-압축과-해제) · [Notepad2](#notepad2-4225-한글-편집-시험) · [SumatraPDF](#sumatrapdf-312-열람-시험)

NAS 대기열과 자동 `return42` 실기 시험은 [Surface RT 원격 실기 시험](rt-lab.ko.md)을 참고하세요.

## Windows RT 데스크톱 런처

ARM32 런처 패키지의 압축을 풀고 `Rift86.exe`를 엽니다. **실행 파일 열기**에서 설치된 32비트 x86 앱을 선택합니다. 실행 파일이 들어 있는 폴더가 기본 작업 폴더입니다. **최근 실행**에서 같은 조건으로 다시 실행하거나 다음 실행의 설정을 바꿀 수 있습니다. 별도 창에서 실행 중 출력을 확인하고, 프로그램을 종료하거나 출력을 복사하거나 로그 폴더를 열 수 있습니다. 실행마다 해당 프로그램의 로그 폴더에 별도 파일이 생깁니다.

런처는 .NET Framework 4.8의 WinForms로 동작합니다. 처음에는 영어로 표시되며 **환경설정 → 일반 → 언어**에서 한국어를 선택할 수 있습니다. Windows 파일 선택 창은 운영체제의 표시 언어를 따릅니다. **환경설정 → 고급 옵션 → 디버그 모드**를 켜면 Rift86 진단, 스레드별 명령 한도, 상세 추적을 사용할 수 있습니다. Windows RT 8.1(ARM32, 빌드 6.3.9600, .NET Framework 릴리스 528049)의 Surface RT에서 WinForms 대조 창이 열리고 버튼이 동작했습니다.

MSBuild와 .NET Framework 4.8 개발자 팩이 설치된 Windows에서 `msbuild launcher/Rift86.Launcher.csproj`와 `msbuild launcher/Rift86.Launcher.csproj /p:LauncherTests=true`를 실행합니다. `make runner-arm`으로 ARM32 런타임을 빌드한 뒤, 두 빌드가 모두 있는 환경에서 `python3 -B tests/package_launcher.py --output build/Rift86-SurfaceRT-Launcher.zip --revision <런타임-커밋>`을 실행합니다. 시험 ZIP에는 파일을 쓰는 자체 게스트와 거부 입력이 들어 있습니다. Surface RT에서 `run-test.cmd`로 창, 실행 기록, 재실행, 실패 로그를 확인합니다. 결과는 스크립트 옆의 `result.txt`에 기록됩니다.

### 세 앱 사용성 시험

사용성 시험 ZIP을 풀고 `start-usability-test.cmd`를 실행합니다. 패키지에는 검증한 7-Zip 25.01과 Notepad2 4.2.25가 들어 있고, SumatraPDF 3.1.2는 공식 ZIP을 검증해 준비합니다. `READ-ME.ko.txt` 순서대로 런처를 통해 압축·해제, 텍스트 편집·재열기, PDF 쪽 이동·확대를 직접 확인합니다. 마지막에 `collect-results.cmd`를 실행하면 복원·저장한 파일의 바이트를 확인하고 PDF 화면 관찰 결과를 기록합니다. [시험 안내](../tests/launcher_usability.ko.txt)

기존 ARM32 런처 ZIP으로 이 시험 패키지를 만들려면 `python3 -B tests/package_launcher_usability.py --help`를 실행합니다. 패키지 생성기는 런처 ZIP의 파일과 지정된 7-Zip 실행 파일·고지·소스 아카이브, Notepad2 실행 파일·고지를 검증합니다. [패키지 생성기](../tests/package_launcher_usability.py)

이전 시험을 진단하려면 수집기 ZIP을 아무 폴더에 풀고 `collect-existing-diagnostics.cmd`를 실행합니다. 런처에 저장된 기록에서 이전에 풀어둔 사용성 시험 패키지의 Notepad2와 SumatraPDF 실행도 찾습니다. 수집기 폴더에 생긴 `diagnostics.txt`를 공유합니다. `collect-results.cmd`는 자신이 들어 있는 시험 패키지의 결과를 기록합니다.

`sumatra-driver.exe`가 포함된 패키지에서 `check-sumatra-ui.cmd`로 일반 데스크톱 화면을 시험합니다. File 메뉴를 열고 도구 모음으로 다음 쪽 이동과 확대를 수행한 뒤, 파일 선택 창을 열고 취소합니다. 이어 도구 모음의 열기 버튼으로 작업 폴더의 두 번째 PDF를 선택하고 파란색 표시를 확인합니다. 두 번째 창을 닫은 뒤 첫 문서에 2쪽이 그대로 표시되는지 확인합니다. Options 창만 별도로 확인하려면 `check-sumatra-ui.cmd --options`를 실행합니다. 기본 확대율을 바꿔 취소했을 때 원래 값이 유지되고, 확인을 누르면 새 값이 반영되는지 확인합니다. 기존 제한 모드로 세 차례 성능을 측정하려면 `check-sumatra-ui.cmd --performance`를 실행합니다. `sumatra-ui-check.txt`에 쪽 이동과 확대의 명령 처리 시간, 화면 검출 시간과 CPU 시간이 기록됩니다. 반복 측정은 운영체제 파일 캐시를 공유할 수 있습니다. [직접 사용 시험 안내](../tests/launcher_usability.ko.txt) · [시험 스크립트](../tests/launcher_usability_sumatra.cmd)

## Linux에서 게스트 PE32 파일 실행

저장소 루트에서 실행기를 빌드하고 Python 3으로 작은 i386 테스트 실행 파일을 생성합니다.

```sh
make runner
python3 tests/test_pe_cli.py --write-fixture build/return42.exe
./build/rift86-run build/return42.exe
```

기대 출력은 `42`입니다. 실행기는 PE 헤더와 섹션을 범위가 제한된 게스트 버퍼에 배치합니다. 게스트 주소는 PE에 기록된 기본 이미지 주소에서 시작합니다. 진입점이 실행 가능한 섹션에 있는지 확인한 뒤 `EmuExecute(entry, 0)`을 호출합니다. 해석기는 게스트 메모리의 `MOV EAX, 42`와 `RET`를 실행하고, 실행기는 EAX 값을 출력합니다. 로더는 i386 PE32 콘솔·GUI 실행 파일을 기본 게스트 주소에 매핑합니다. 아래 설명한 파일·창 API를 이름으로 가져올 수 있습니다. OLEAUT32에서는 `SysAllocString`(서수 2), `SysAllocStringLen`(서수 4), `SysFreeString`(서수 6), `SysStringLen`(7), `VariantClear`(9), `VariantCopy`(10)를 지원합니다. 파일 크기와 매핑된 이미지 크기는 각각 64 MiB로 제한됩니다. 이 테스트는 게스트 함수를 직접 호출합니다. 아래의 7-Zip 시험에서는 별도의 `--process` 모드로 명령줄을 전달합니다. PE 파일, 어댑터, CPU 테스트는 `make test`로 실행합니다.

## Win32 파일 호출 테스트

`write-file.exe`는 실행기의 현재 작업 디렉터리에 `rift86-output.bin`을 새로 만들고 15바이트를 쓴 뒤 파일을 닫습니다. KERNEL32.dll에서 이름으로 가져오는 함수는 `CreateFileW`, `WriteFile`, `CloseHandle`입니다. Linux에서 `make test`를 실행하면 파일에 기록한 바이트를 비교하고, 기존 파일이 있을 때 `CREATE_NEW`가 내용을 보존하는지도 검사합니다. 직접 실행하려면 `python3 -B tests/test_file_cli.py --write-fixture build/write-file.exe`로 게스트를 생성한 뒤, 출력 파일이 아직 없는 쓰기 가능한 디렉터리에서 `build/rift86-run`에 게스트 파일 경로를 전달합니다.

Surface RT에서 시험하려면 아래 설명에 따라 ARM 컴파일러를 준비하고 `make device-file-test`를 실행합니다. 생성된 `build/Rift86-SurfaceRT-file-test.zip`을 태블릿에서 압축 해제한 뒤 `run-test.cmd`를 실행합니다. 매번 새 작업 디렉터리에서 실행되며 결과는 압축을 푼 최상위 폴더의 `result.txt`에서 확인할 수 있습니다. 스크립트는 그 디렉터리에서 실행기를 두 번 호출해 파일 생성과 기존 파일에 대한 `CREATE_NEW` 실패를 시험합니다. 각 호출이 끝나면 출력 파일을 아래의 기대 바이트와 대조합니다.

```text
52 69 66 74 38 36 00 77 72 69 74 65 0D 0A FF
```

**네이티브 대조 재현.** GNU Make와 Python 3이 있는 환경에서 저장소 루트의 `make windows-file-reference`를 실행합니다. Intel x86 또는 x64 프로세서를 탑재한 Windows 10 PC(예: Surface Pro 1)에서 `build/Rift86-Windows-file-reference.zip`을 압축 해제하고 `run-reference.cmd`를 실행합니다. 스크립트는 `write-file.exe`를 Windows에서 직접 두 번 실행해 각 프로세스의 종료 코드, 표준 출력과 바이트 비교 결과를 기록합니다. 실행 후 압축을 푼 폴더 최상위의 `native-result.txt`를 업로드해 주세요.

## 중첩 창 콜백 테스트

`window-callback.exe` 게스트는 창 클래스를 등록하고 숨겨진 `WS_POPUP` 창 하나를 만든 뒤 `SendMessageW`로 `WM_APP + 1` 메시지를 보냅니다. 게스트 창 프로시저는 첫 메시지에서 복귀하기 전에 같은 창으로 `WM_APP + 2` 메시지를 보냅니다. 두 콜백 모두 32비트 인수 네 개를 받고 `RET 16`으로 복귀하면서 스택에서 인수를 제거합니다. 바깥쪽 호출도 복귀하면 게스트가 창을 파괴하고 클래스를 해제합니다.

Windows 실행기는 USER32의 `RegisterClassW`, `CreateWindowExW`, `SendMessageW`, `DestroyWindow`, `UnregisterClassW`를 사용합니다. 브리지는 같은 스레드에서 자신이 만든 창에 보낸 앱 메시지(`0x8000`~`0xbfff`)를 게스트 창 프로시저로 전달합니다. WPARAM과 LPARAM은 32비트 값으로 전달합니다. 시스템 메시지는 Windows의 기본 창 프로시저가 처리합니다. Linux에서는 동기식 모델로 게스트 콜백의 순서, 인수 전달, 스택 복원을 시험합니다.

패키지를 다시 빌드하려면 아래의 ARM 도구로 `make device-window-test`를 실행합니다. 태블릿에서 `build/Rift86-SurfaceRT-window-test.zip`을 압축 해제한 뒤 `run-test.cmd`를 실행하고 최상위 폴더의 `result.txt`를 회수합니다. 실행기의 기대 출력은 `42`, 종료 코드는 `0`입니다. 네이티브 x86 Windows 대조용 패키지는 `make windows-window-reference`로 생성합니다. `build/Rift86-Windows-window-reference.zip`을 압축 해제하고 `run-reference.cmd`를 실행한 뒤 `result.txt`를 회수합니다. 네이티브 게스트는 표준 출력 없이 종료 코드 `42`로 끝나야 합니다.

## 7-Zip 25.01 압축과 해제

공식 7-Zip 25.01 Extra 아카이브 최상위의 i386용 `7za.exe`를 그대로 사용합니다. 프로세스 모드에서는 게스트에 명령줄을 전달하고 게스트의 종료 코드를 반환합니다. 예를 들어 `build/rift86-run --trace --process /path/to/7za.exe i`는 7-Zip의 정보 조회 명령을 실행합니다. 표준 오류에는 PE 로드, 게스트 진입, 임포트 함수 호출 기록이 남습니다. [릴리스와 입력 파일 해시](../tests/sevenzip_release.json)

```sh
make test-sevenzip-workflow SEVENZIP_DIR=/path/to/extra
```

Linux 시험은 7-Zip의 정보 조회(`i`)와 압축 생성(`a`)을 실행한 뒤, 생성한 아카이브의 목록을 조회하고(`l`), 무결성을 검사하고(`t`), 압축을 풉니다(`x`). 추출한 `한글.txt`와 `nested/payload.bin`의 이름과 SHA-256을 확인합니다. 생성 시험의 결과와 관계없이, 공식 Linux용 25.01 도구로 만든 457바이트 기준 아카이브로 목록 조회·검사·해제를 별도로 실행합니다. `build/sevenzip-workflow/trial-*/result.txt`에서 각 명령과 종료 코드, 판정을 확인할 수 있습니다. 같은 디렉터리에 표준 출력과 오류 기록도 보관합니다. [압축 시험](../tests/test_sevenzip_workflow.py) · [기준 아카이브 생성 코드](../tests/fixtures/make_sevenzip_reference.py)

Surface RT용 패키지를 만들려면 공식 아카이브 최상위의 `7za.exe`와 `License.txt`를 `SEVENZIP_DIR`에 풀고 같은 버전의 소스 아카이브를 받습니다. [7-Zip 공식 릴리스](https://github.com/ip7z/7zip/releases/tag/25.01)

```sh
make device-sevenzip-test SEVENZIP_DIR=/path/to/extra SEVENZIP_SOURCE=/path/to/7z2501-src.tar.xz ARM_CC=/path/to/armv7-w64-mingw32-clang
```

태블릿에서 `build/Rift86-SurfaceRT-7zip-workflow.zip`을 풀고 `run-test.cmd`를 실행한 뒤 최상위의 `result.txt`를 회수합니다. 패키지는 대조 프로그램 일곱 개(기대 출력 `42`~`48`)를 확인한 후 실제 앱을 실행합니다.

같은 x86 게스트를 Windows에서 직접 대조하려면 저장소 루트의 PowerShell에서 실행합니다.

```powershell
./tests/sevenzip_reference.ps1 -SevenZipPath ./7za.exe -ExpectedSha256 26817725650583d99ca3e617a618dd75c0f71bd316b5761780b7361f5f824cad
```

## Notepad2 4.2.25 한글 편집 시험

스크립트는 먼저 i386 대조 프로그램으로 중첩 창 콜백의 반환값 42를 확인해 `[window-control] PASS`를 기록합니다. 그 결과와 관계없이 편집기 시험도 실행합니다. 시험 프로그램은 새 폴더에서 `한글.txt`를 열어 Notepad2의 Scintilla 편집기에 표시된 내용을 읽고, 둘째 줄의 `둘째 줄`을 `수정한 줄`로 바꾼 뒤 저장 명령을 보냅니다. UTF-8 BOM과 두 곳의 CRLF를 포함해 저장한 바이트 전체를 비교하고, 앱을 닫았다가 새로 실행해 편집 내용을 다시 확인합니다. Windows 기준 시험에서는 같은 절차를 네이티브 x86 Notepad2와 x64용 Rift86에서 각각 실행합니다. [시험 프로그램](../tests/notepad2_driver.c) · [Windows 기준 시험](../.github/workflows/windows-notepad2-reference.yml)

ARM32 도구 체인에서 배포자의 원본 ZIP 또는 TortoiseGit이 재배포한 실행 파일을 준비한 뒤, 해당하는 명령 하나를 실행합니다.

```sh
make device-notepad2-test NOTEPAD2_ARCHIVE=/path/to/notepad2_4.2.25_x86.zip
make device-notepad2-test NOTEPAD2_EXE=/path/to/Notepad2.exe
```

Surface RT에서 `build/Rift86-SurfaceRT-Notepad2.zip`을 풀고 그 폴더의 `run-test.cmd`를 실행합니다. 화면 검사를 위해 편집기 창을 띄운 채로 둡니다. 같은 폴더에 `result.txt`가 생성됩니다. 창 콜백·C++ 문자열·CRT 정렬 대조 시험 3개와 열기·화면 및 입력·편집·실행 취소·다시 실행·저장·종료·재열기 8개가 모두 `PASS`여야 합니다. `Notepad2 workflow: PASS`, 시험 프로그램 종료 코드 0, 저장 파일의 바이트 일치까지 확인하면 전체 통과입니다. 도중에 멈추면 보고서에서 마지막으로 완료한 단계와 시험 프로그램 또는 게스트의 진단을 확인할 수 있습니다. [고정된 다운로드 주소와 SHA-256](../tests/notepad2_release.json)

## SumatraPDF 3.1.2 열람 시험

아래 ARM32 도구 체인으로 `make device-sumatra-test`를 실행해 Surface RT용 ZIP을 빌드합니다. `build/Rift86-SurfaceRT-SumatraPDF.zip`을 새 폴더에 풀고 데스크톱이 표시된 상태에서 `run-test.cmd`를 실행합니다. 대조 시험을 수행한 뒤 공식 i386 포터블 배포본으로 SumatraPDF를 실행합니다. 스크립트 옆에 `SumatraPDF-3.1.2.zip`이 없으면 자동으로 내려받고 고정된 해시와 대조합니다. 매번 새 작업 폴더를 만들고 뷰어 설정에서 탭을 켭니다. 프로세스 모드의 기본값은 게스트 스레드당 Windows GUI 앱 1억 6천만 명령, 콘솔 앱 2천만 명령입니다. `--max-steps N`으로 기본값을 덮어쓸 수 있습니다. 시험 프로그램은 기본값을 사용하면서 조작별 응답 시간과 프로세스 CPU 사용 시간을 기록합니다. 문서 화면을 250ms마다 확인하므로 응답 시간에는 화면을 감지하기까지의 대기 시간도 포함됩니다.

자동 시험은 생성한 PDF를 열고 마지막 쪽으로 이동해 3쪽의 표식이 표시되는지 확인합니다. 2쪽과 3쪽으로 이동하고 200% 확대에서 색 표식이 화면에 차지하는 면적이 커지는지 확인합니다. 종료 후 새 프로세스에서 1쪽을 다시 엽니다. `result.txt`에 단계별 결과, 생략한 시험과 Rift86 진단 로그가 기록됩니다. [시험 프로그램](../tests/sumatra_driver.c) · [Windows 기준 시험](../.github/workflows/windows-sumatra-reference.yml)

## 호스트 어댑터 빌드와 테스트

Linux 테스트에는 GNU Make, C11 컴파일러와 Python 3이 필요합니다. 게스트 함수가 스택에서 32비트 인수 두 개를 읽어 더하고 복귀하면 EAX의 결과와 RET 직후의 스택 포인터를 검사합니다. 합이 32비트 범위를 넘어 0이 될 때의 캐리·제로 플래그와 미지원 명령의 게스트 주소·연산 코드도 확인합니다. 32비트 x86 실행을 지원하는 Linux에서 네이티브 결과를 대조하려면 `make test-native`를 실행합니다. 테스트 대상 `test`에는 외부에 공개한 Win86emu 호출 규약 검사도 포함됩니다.

`make adapter`를 실행하면 Linux 공유 라이브러리 `build/libx86_emu.so`가 생성됩니다. 호스트에서는 Win86emu의 기존 진입점을 통해 다음과 같이 게스트 함수를 호출합니다.

1. `EmuInitialize()`로 엔진을 초기화합니다. 쓰기 가능한 버퍼의 첫 `image_size`바이트에 게스트 이미지를 넣습니다. 그 뒤에 스택 공간을 확보합니다. 4바이트 경계로 내림한 스택 상단 아래에 DWORD 아홉 개가 들어가야 합니다.
2. 호출할 스레드에서 `r86_win86_bind(base, bytes, size, image_size)`로 버퍼를 등록하고 1이 반환됐는지 확인합니다. 등록되어 있는 동안 버퍼를 유지합니다. 게스트에서 이 메모리는 `base`부터 시작하는 연속 주소 영역입니다.
3. `EmuExecute(entry, count, ...)`에 함수의 **게스트 주소**, 인수 개수, 그 수에 맞는 `DWORD` 값 0~8개를 전달합니다. 정상 복귀하면 어댑터가 게스트 스택 포인터를 복원하고 EAX를 반환합니다. 실패 시에도 0이 반환될 수 있으므로 같은 스레드에서 `r86_win86_last().result.status`를 확인합니다. 정상 복귀한 경우 상태 값은 `R86_RETURNED`입니다.
4. 버퍼를 재사용하거나 해제하기 전에 같은 스레드에서 `r86_win86_unbind()`를 호출합니다. [Win86emu 진입점](../src/x86emul.h) · [메모리 등록과 진단](../src/win86_adapter.h)

## ARM32 어댑터 교차 빌드

`armv7-w64-mingw32-clang`이 PATH에 있는 상태에서 `make adapter-arm`을 실행하거나 `ARM_CC`에 해당 컴파일러의 전체 경로를 지정합니다. 이 대상은 GNU Make 4.3 이상에서 DLL(`build/x86_emu.dll`)과 ARM 호출 프로그램을 링크할 때 쓰는 임포트 라이브러리(`build/libx86_emu.dll.a`)를 생성합니다. LLVM-MinGW 20261006 UCRT 도구로 빌드한 DLL에서 PE32/ARMNT 형식, Windows 서브시스템 버전 6.3, 내보낸 함수 `EmuInitialize`와 `EmuExecute`를 확인했습니다. DLL은 KERNEL32와 UCRT API를 가져옵니다. `make runner-arm`은 ARM32 콘솔 실행기 `build/rift86-run.exe`를 이 DLL과 링크합니다. 관리자가 Windows RT 8.1(6.3.9600)을 설치한 Surface RT에서 커밋 `22e719b`의 `rift86-run.exe return42.exe`를 실행했습니다. 실행기는 `42`를 출력하고 종료 코드 `0`으로 끝났습니다. 이 게스트에는 Win32 임포트가 없습니다.

## 기반 코드와 실행 엔진 교체

Rift86은 **mamaich의 Win86emu**와 **satouhinata1이 제출한 미병합 PR #2**의 코드를 기반으로 개발합니다. PE 로딩, Win32 호출과 콜백은 Win86emu의 기존 코드에서 출발합니다. PR은 명령 처리기, 호스트 테스트, 빌드 절차를 개선했습니다. 두 리비전에서 파일을 가져올 때는 출처, 사용 조건, 의존성을 기록합니다. [Win86emu 기준 커밋 71c723f](https://github.com/MakiseKurisu/Win86emu/tree/71c723fcab44d5aae3b6b3c86c87154ad3c4abb5) · [PR #2](https://github.com/MakiseKurisu/Win86emu/pull/2) · [출처 기록](../PROVENANCE.md)

원본에서 x86 호출을 전달하는 코드는 DOSBox와 Bochs 엔진 DLL을 불러옵니다. Rift86은 이 실행 경로를 교체하고 두 엔진의 코드, 표, 바이너리, 설정을 빌드와 배포에서 제외합니다. 대체 엔진은 앱이 사용하는 x86 명령을 공개 CPU 명세와 네이티브 x86 실행 결과에 근거해 직접 구현합니다.

## 라이선스와 기여

Rift86에서 독자적으로 작성한 코드와 문서에는 MIT 라이선스가 적용됩니다. mamaich는 자신의 저작권 표시를 남기는 조건으로 자신이 작성한 Win86emu 소스의 사용을 허락했습니다. 다른 기여자의 코드에는 해당 사용 조건을 유지합니다. [mamaich의 소스 공개 글](https://xdaforums.com/t/beta-win86emu-running-x86-apps-on-winrt-devices.2095934/post-49948525) · [MIT 라이선스](../LICENSE) · [기여 지침](../AGENTS.ko.md)
