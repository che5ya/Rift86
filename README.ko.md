# Rift86

한국어 · [English](README.md)

Rift86은 x86 인터프리터와 Win32 호환 런타임을 통해 32비트 x86 Windows 데스크톱 앱을 ARM32 Windows에서 실행하는 프로젝트입니다. 첫 대상은 타사 데스크톱 프로그램을 실행할 수 있도록 설정된 Windows RT 8.1 기반 1세대 Surface RT입니다.

## 시작하기

ARM32 런처 패키지의 압축을 풀고 `Rift86.exe`를 연 뒤, 32비트 x86 실행 파일을 선택하세요. 최근 실행 목록에서 앱을 다시 실행하거나 실행별 로그를 볼 수 있습니다. 런처는 .NET Framework 4.8의 WinForms를 사용합니다. 기본 언어는 영어이며 환경설정에서 한국어로 바꿀 수 있습니다. [빌드 및 실행 안내](docs/guide.ko.md)

## Surface RT에서 확인한 작업

| 앱 | 검증한 작업 |
| --- | --- |
| 7-Zip 25.01 (`7za.exe`) | 7z 압축 생성·목록 조회·무결성 검사·해제. 해제한 파일의 해시가 원본과 일치했습니다. |
| Notepad2 4.2.25 | 한글 텍스트 파일 열기·편집·저장·다시 열기. |
| SumatraPDF 3.1.2 | PDF 열기·페이지 이동·확대·다시 열기. |

최신 SumatraPDF 메뉴·도구 모음·파일 선택 창 시험은 Windows에서 통과했습니다. 해당 시험의 Surface RT 실기 검증은 남아 있습니다.

[시험 기록](docs/test-results.ko.md) · [로드맵](ROADMAP.ko.md)

## 출처와 라이선스

mamaich의 Win86emu와 원본 저장소의 PR #2를 기반으로 하며, x86 인터프리터는 직접 구현했습니다. Rift86에서 새로 작성한 부분에는 MIT 라이선스를 적용하고, 원본의 저작권 표시와 사용 조건을 유지합니다. [출처 기록](PROVENANCE.md) · [라이선스](LICENSE) · [기여 안내](AGENTS.ko.md)
