# Rift86

[English (기준 문서)](README.md) · **한국어**

Rift86은 ARM32 Windows에서 기존 x86용 Windows 데스크톱 앱을 실행하기 위해 개발하는 사용자 모드 x86 에뮬레이터이자 Win32 호환 런타임입니다. 첫 대상 기기는 Surface RT입니다.

## 실행 목표

첫 시험 환경은 타사 데스크톱 프로그램을 실행할 수 있도록 설정된 1세대 Surface RT(Tegra 3)와 Windows RT 8.1입니다. 32비트 x86 Windows 실행 파일을 불러와 명령어를 해석하고, 지원하는 Win32 호출을 기기의 Windows RT에 전달하는 구조를 목표로 합니다. 게스트 Windows를 별도로 설치할 필요가 없습니다.

첫 목표는 작은 x86 앱이 태블릿에서 파일을 쓰고, Windows가 보낸 콜백을 받은 뒤, 예상한 결과로 종료되는 것입니다. 이후에는 7-Zip으로 압축을 풀거나 Notepad2에서 한글 문서를 편집하는 작업을 시험할 계획입니다. 초기 배포본에는 문서와 라이선스가 들어 있습니다. 실행 파일과 실기 검증 결과는 이후 단계에서 제공합니다. [로드맵](ROADMAP.ko.md)

## 프로젝트의 기원과 제거한 구성 요소

Rift86은 **mamaich가 작성한 Win86emu에서 영감을 받아** 시작한 독립 프로젝트입니다. Win86emu는 x86 CPU 에뮬레이션을 Windows의 네이티브 API 호출과 결합해 Windows RT에서 x86 데스크톱 프로그램을 실행할 수 있음을 보여 주었습니다. [원본 XDA 게시물](https://xdaforums.com/t/beta-win86emu-running-x86-apps-on-winrt-devices.2095934/) · [보존된 Win86emu 소스](https://github.com/MakiseKurisu/Win86emu)

**기존 Win86emu에서 사용한 DOSBox·Bochs 관련 코드와 설정 파일은 Rift86 배포본에서 모두 제거했습니다.** 초기 배포본은 빈 소스 트리에서 시작했으며, 기존 프로젝트의 소스 파일, 엔진 DLL, 레지스트리 설정, 설치 파일, 소스 압축본을 포함하지 않습니다. Rift86의 CPU 엔진, PE 로더, Win32 호출 연결부는 공개 명세와 테스트를 바탕으로 독립 구현할 예정입니다.

## 라이선스와 기여

Rift86에서 독자적으로 작성한 코드와 문서에는 MIT 라이선스가 적용됩니다. 위의 Win86emu 링크는 원저작자와 프로젝트의 기원을 밝히기 위한 것입니다. [MIT 라이선스](LICENSE) · [기여 지침](AGENTS.ko.md)
