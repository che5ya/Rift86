# Rift86

[English (기준 문서)](README.md) · **한국어**

Rift86은 ARM32 Windows에서 기존 x86용 Windows 데스크톱 앱을 실행하기 위해 개발하는 사용자 모드 x86 에뮬레이터이자 Win32 호환 런타임입니다. 첫 대상 기기는 Surface RT입니다.

## 실행 목표

첫 시험 환경은 타사 데스크톱 프로그램을 실행할 수 있도록 설정된 1세대 Surface RT(Tegra 3)와 Windows RT 8.1입니다. 32비트 x86 Windows 실행 파일을 불러와 명령어를 해석하고, 지원하는 Win32 호출을 기기의 Windows RT에 전달하는 구조를 목표로 합니다. 게스트 Windows를 별도로 설치할 필요가 없습니다.

태블릿에서 처음 검증할 앱 동작은 파일 쓰기, Windows 콜백 수신, 종료 코드 확인입니다. 이후에는 7-Zip으로 압축을 풀고 Notepad2에서 한글 문서를 편집하는 작업을 시험할 계획입니다. [로드맵](ROADMAP.ko.md)

## 기반 코드와 실행 엔진 교체

Rift86은 **mamaich의 Win86emu**와 **satouhinata1이 제출한 미병합 PR #2**의 코드를 기반으로 개발합니다. PE 로딩, Win32 호출과 콜백은 Win86emu의 기존 코드에서 출발합니다. PR은 명령 처리기, 호스트 테스트, 빌드 절차를 개선했습니다. 두 리비전에서 파일을 가져올 때는 출처, 사용 조건, 의존성을 기록합니다. [Win86emu 기준 커밋 71c723f](https://github.com/MakiseKurisu/Win86emu/tree/71c723fcab44d5aae3b6b3c86c87154ad3c4abb5) · [PR #2](https://github.com/MakiseKurisu/Win86emu/pull/2) · [출처 기록](PROVENANCE.md)

원본에서 x86 호출을 전달하는 코드는 DOSBox와 Bochs 엔진 DLL을 불러옵니다. Rift86은 이 실행 경로를 교체하고 두 엔진의 코드, 표, 바이너리, 설정을 빌드와 배포에서 제외합니다. 대체 엔진은 앱이 사용하는 x86 명령을 공개 CPU 명세와 네이티브 x86 실행 결과에 근거해 직접 구현합니다.

## 첫 호스트 테스트 실행

C 컴파일러와 Make가 있는 환경에서 저장소 루트의 `make test`를 실행합니다. 게스트 함수가 스택에서 32비트 인수 두 개를 읽어 더하고 복귀하면 EAX의 결과와 RET 직후의 스택 포인터를 검사합니다. 합이 32비트 범위를 넘어 0이 될 때의 캐리·제로 플래그와 미지원 명령의 게스트 주소·연산 코드도 확인합니다. 32비트 x86 실행을 지원하는 Linux에서 네이티브 결과를 대조하려면 `make test-native`를 실행합니다. Surface RT 앱 검증은 이후 단계입니다.

## 라이선스와 기여

Rift86에서 독자적으로 작성한 코드와 문서에는 MIT 라이선스가 적용됩니다. 외부에서 가져온 코드에는 해당 사용 조건과 저작자 표시를 유지합니다. [mamaich의 소스 공개 글](https://xdaforums.com/t/beta-win86emu-running-x86-apps-on-winrt-devices.2095934/page-20#post-49948525) · [MIT 라이선스](LICENSE) · [기여 지침](AGENTS.ko.md)
