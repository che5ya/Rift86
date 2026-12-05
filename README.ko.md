# Rift86

[English (기준 문서)](README.md) · **한국어**

Rift86은 ARM32 Windows에서 기존 x86용 Windows 데스크톱 앱을 실행하기 위해 개발하는 사용자 모드 x86 에뮬레이터이자 Win32 호환 런타임입니다. 첫 대상 기기는 Surface RT입니다.

## 실행 목표

첫 시험 환경은 타사 데스크톱 프로그램을 실행할 수 있도록 설정된 1세대 Surface RT(Tegra 3)와 Windows RT 8.1입니다. 32비트 x86 Windows 실행 파일을 불러와 명령어를 해석하고, 지원하는 Win32 호출을 기기의 Windows RT에 전달하는 구조를 목표로 합니다. 게스트 Windows를 별도로 설치할 필요가 없습니다.

Surface RT에서 처음 실행한 게스트는 `return42.exe`입니다. 다음으로 검증할 앱 동작은 파일 쓰기, Windows 콜백 수신, 종료 코드 확인입니다. 이후에는 7-Zip으로 압축을 풀고 Notepad2에서 한글 문서를 편집하는 작업을 시험할 계획입니다. [로드맵](ROADMAP.ko.md)

## 기반 코드와 실행 엔진 교체

Rift86은 **mamaich의 Win86emu**와 **satouhinata1이 제출한 미병합 PR #2**의 코드를 기반으로 개발합니다. PE 로딩, Win32 호출과 콜백은 Win86emu의 기존 코드에서 출발합니다. PR은 명령 처리기, 호스트 테스트, 빌드 절차를 개선했습니다. 두 리비전에서 파일을 가져올 때는 출처, 사용 조건, 의존성을 기록합니다. [Win86emu 기준 커밋 71c723f](https://github.com/MakiseKurisu/Win86emu/tree/71c723fcab44d5aae3b6b3c86c87154ad3c4abb5) · [PR #2](https://github.com/MakiseKurisu/Win86emu/pull/2) · [출처 기록](PROVENANCE.md)

원본에서 x86 호출을 전달하는 코드는 DOSBox와 Bochs 엔진 DLL을 불러옵니다. Rift86은 이 실행 경로를 교체하고 두 엔진의 코드, 표, 바이너리, 설정을 빌드와 배포에서 제외합니다. 대체 엔진은 앱이 사용하는 x86 명령을 공개 CPU 명세와 네이티브 x86 실행 결과에 근거해 직접 구현합니다.

## Linux에서 게스트 PE32 파일 실행

저장소 루트에서 실행기를 빌드하고 Python 3으로 작은 i386 테스트 실행 파일을 생성합니다.

```sh
make runner
python3 tests/test_pe_cli.py --write-fixture build/return42.exe
./build/rift86-run build/return42.exe
```

기대 출력은 `42`입니다. 실행기는 PE 헤더와 섹션을 범위가 제한된 게스트 버퍼에 배치합니다. 게스트 주소는 PE에 기록된 기본 이미지 주소에서 시작합니다. 진입점이 실행 가능한 섹션에 있는지 확인한 뒤 `EmuExecute(entry, 0)`을 호출합니다. 해석기는 게스트 메모리의 `MOV EAX, 42`와 `RET`를 실행하고, 실행기는 EAX 값을 출력합니다. 로더는 i386 PE32 콘솔·GUI 실행 파일을 기본 게스트 주소에 매핑합니다. 아래 세 가지 파일 API를 위해 임포트 디렉터리와 임포트 주소 테이블을 지원합니다. 파일 크기와 매핑된 이미지 크기는 각각 64 MiB로 제한됩니다. 이 테스트는 게스트 함수를 직접 호출합니다. 일반적인 Win32 프로세스 초기화는 이후 단계입니다. PE 파일, 어댑터, CPU 테스트는 `make test`로 실행합니다.

## Win32 파일 호출 테스트

`write-file.exe`는 실행기의 현재 작업 디렉터리에 `rift86-output.bin`을 새로 만들고 15바이트를 쓴 뒤 파일을 닫습니다. KERNEL32.dll에서 이름으로 가져오는 함수는 `CreateFileW`, `WriteFile`, `CloseHandle`입니다. Linux에서 `make test`를 실행하면 파일에 기록한 바이트를 비교하고, 기존 파일이 있을 때 `CREATE_NEW`가 내용을 보존하는지도 검사합니다. 직접 실행하려면 `python3 -B tests/test_file_cli.py --write-fixture build/write-file.exe`로 게스트를 생성한 뒤, 출력 파일이 아직 없는 쓰기 가능한 디렉터리에서 `build/rift86-run`에 게스트 파일 경로를 전달합니다.

Surface RT에서 시험하려면 아래 설명에 따라 ARM 컴파일러를 준비하고 `make device-file-test`를 실행합니다. 생성된 `build/Rift86-SurfaceRT-file-test.zip`을 태블릿에서 압축 해제한 뒤 `run-test.cmd`를 실행합니다. 매번 새 작업 디렉터리에서 실행되며 결과는 압축을 푼 최상위 폴더의 `result.txt`에서 확인할 수 있습니다. 스크립트는 같은 디렉터리에서 실행기를 두 번 호출합니다. 첫 번째 호출은 `1`(게스트의 `CloseHandle` 성공 값)을 출력합니다. 두 번째 호출은 기존 파일 때문에 `CREATE_NEW`가 실패해 게스트가 `0`을 반환합니다. 두 호출 모두 실행기의 종료 코드는 `0`이어야 하며 파일 내용은 아래와 같아야 합니다. 스크립트는 `result.txt`의 마지막 줄에 `PASS` 또는 `FAIL`을 기록합니다.

```text
52 69 66 74 38 36 00 77 72 69 74 65 0D 0A FF
```

이 파일 테스트는 Surface RT 실기 검증을 기다리고 있습니다. 아래에 기록한 실기 결과는 앞 단계의 `return42.exe` 실행에 해당합니다.

## 호스트 어댑터 빌드와 테스트

Linux 테스트에는 GNU Make, C11 컴파일러와 Python 3이 필요합니다. 게스트 함수가 스택에서 32비트 인수 두 개를 읽어 더하고 복귀하면 EAX의 결과와 RET 직후의 스택 포인터를 검사합니다. 합이 32비트 범위를 넘어 0이 될 때의 캐리·제로 플래그와 미지원 명령의 게스트 주소·연산 코드도 확인합니다. 32비트 x86 실행을 지원하는 Linux에서 네이티브 결과를 대조하려면 `make test-native`를 실행합니다. 테스트 대상 `test`에는 외부에 공개한 Win86emu 호출 규약 검사도 포함됩니다.

`make adapter`를 실행하면 Linux 공유 라이브러리 `build/libx86_emu.so`가 생성됩니다. 호스트에서는 Win86emu의 기존 진입점을 통해 다음과 같이 게스트 함수를 호출합니다.

1. `EmuInitialize()`로 엔진을 초기화합니다. 쓰기 가능한 버퍼의 첫 `image_size`바이트에 게스트 이미지를 넣습니다. 그 뒤에 스택 공간을 확보합니다. 4바이트 경계로 내림한 스택 상단 아래에 DWORD 아홉 개가 들어가야 합니다.
2. 호출할 스레드에서 `r86_win86_bind(base, bytes, size, image_size)`로 버퍼를 등록하고 1이 반환됐는지 확인합니다. 등록되어 있는 동안 버퍼를 유지합니다. 게스트에서 이 메모리는 `base`부터 시작하는 연속 주소 영역입니다.
3. `EmuExecute(entry, count, ...)`에 함수의 **게스트 주소**, 인수 개수, 그 수에 맞는 `DWORD` 값 0~8개를 전달합니다. 정상 복귀하면 어댑터가 게스트 스택 포인터를 복원하고 EAX를 반환합니다. 실패 시에도 0이 반환될 수 있으므로 같은 스레드에서 `r86_win86_last().result.status`를 확인합니다. 정상 복귀한 경우 상태 값은 `R86_RETURNED`입니다.
4. 버퍼를 재사용하거나 해제하기 전에 같은 스레드에서 `r86_win86_unbind()`를 호출합니다. [Win86emu 진입점](src/x86emul.h) · [메모리 등록과 진단](src/win86_adapter.h)

## ARM32 어댑터 교차 빌드

`armv7-w64-mingw32-clang`이 PATH에 있는 상태에서 `make adapter-arm`을 실행하거나 `ARM_CC`에 해당 컴파일러의 전체 경로를 지정합니다. 이 대상은 GNU Make 4.3 이상에서 DLL(`build/x86_emu.dll`)과 ARM 호출 프로그램을 링크할 때 쓰는 임포트 라이브러리(`build/libx86_emu.dll.a`)를 생성합니다. LLVM-MinGW 20261006 UCRT 도구로 빌드한 DLL에서 PE32/ARMNT 형식, Windows 서브시스템 버전 6.3, 내보낸 함수 `EmuInitialize`와 `EmuExecute`를 확인했습니다. DLL은 KERNEL32와 UCRT API를 가져옵니다. `make runner-arm`은 ARM32 콘솔 실행기 `build/rift86-run.exe`를 이 DLL과 링크합니다. 관리자가 Windows RT 8.1(6.3.9600)을 설치한 Surface RT에서 커밋 `22e719b`의 `rift86-run.exe return42.exe`를 실행했습니다. 실행기는 `42`를 출력하고 종료 코드 `0`으로 끝났습니다. 이 게스트에는 Win32 임포트가 없습니다.

## 라이선스와 기여

Rift86에서 독자적으로 작성한 코드와 문서에는 MIT 라이선스가 적용됩니다. mamaich는 자신의 저작권 표시를 남기는 조건으로 자신이 작성한 Win86emu 소스의 사용을 허락했습니다. 다른 기여자의 코드에는 해당 사용 조건을 유지합니다. [mamaich의 소스 공개 글](https://xdaforums.com/t/beta-win86emu-running-x86-apps-on-winrt-devices.2095934/post-49948525) · [MIT 라이선스](LICENSE) · [기여 지침](AGENTS.ko.md)
