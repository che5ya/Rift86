# Rift86 시험 기록

[README](../README.ko.md) · [English](test-results.md) · [빌드 및 실행](guide.ko.md)

Surface RT 실기와 개발 환경에서 기록한 결과입니다. 시험 빌드에 따라 기능과 실행 조건이 다릅니다.

[런처와 세 앱 사용성 시험](#windows-rt-데스크톱-런처) · [7-Zip](#7-zip-2501-압축과-해제) · [Notepad2](#notepad2-4225-한글-편집-시험) · [SumatraPDF](#sumatrapdf-312-열람-시험)

## Windows RT 데스크톱 런처

### Surface RT 런처 패키지

Windows RT 8.1(ARM32, 빌드 6.3.9600)의 Surface RT에서 런처 `7043baa`와 런타임 `284057b` 조합이 통과했습니다. 환경설정, 실행 기록 복원, 재실행, 잘못된 실행 파일 처리, 실시간 출력, 프로그램 종료, 영어·한국어 화면 네 개를 모두 확인했습니다. 시험 프로그램은 코드 0으로 종료했습니다.

### 세 앱 사용성 시험

`c06b584`에서는 Windows x64의 Rift86과 네이티브 x86이 SumatraPDF 3.1.2 Options 시험을 통과했습니다. 설정 창에 페이지 배치 7개와 확대율 17개가 표시됐습니다. 취소하면 기존 확대율이 유지됐고, 100%를 적용한 뒤 창을 다시 열었을 때 새 값이 표시됐습니다. 데스크톱 파일 열기와 열람 시험도 통과했습니다. Options 창의 Surface RT 검증은 남아 있습니다. [Windows CI](https://github.com/che5ya/Rift86/actions/runs/49103066439)

Windows RT 8.1(ARM32, 빌드 6.3.9600)의 Surface RT에서 `ac19d75`의 7-Zip 두 실행과 복원 파일 해시 검사가 통과했습니다. Notepad2 4.2.25는 자동 시험 8단계를 모두 통과했습니다. 별도의 직접 실행 두 건은 안내와 다른 인수를 사용했고 `USER32!MessageBoxExW`에서 중단됐습니다. SumatraPDF 3.1.2는 직접 열람과 두 번째 문서 확인을 통과했습니다. 설정 창을 열 때는 `USER32!DialogBoxParamW`에서 종료됐고, 자동 시험 로그에서도 2쪽을 표시한 뒤 같은 호출이 기록됐습니다. 통합 보고서 SHA-256은 `e51d2d750bea97d9b68c416cdb00e9ceca98b3147f12d2f275c84ef83beea381`입니다.

`ac19d75`의 PE32 유니코드 클립보드와 GDI 레이아웃 시험은 Windows에서 네이티브 x86과 Rift86 모두 통과했습니다. Notepad2 편집 시험에는 편집 메뉴 초기화도 포함됐습니다. SumatraPDF 데스크톱 시험과 Windows 7-Zip 압축 시험도 통과했습니다. 같은 빌드의 Surface RT 통합 직접 사용 시험은 남아 있습니다. [Notepad2와 데스크톱 API](https://github.com/che5ya/Rift86/actions/runs/49095709134) · [SumatraPDF](https://github.com/che5ya/Rift86/actions/runs/49095709085) · [7-Zip](https://github.com/che5ya/Rift86/actions/runs/49095709117)

Windows RT 8.1(ARM32, 빌드 6.3.9600)의 Surface RT에서 `a728255` 통합 직접 사용 시험은 부분 통과였습니다. 7-Zip 25.01은 런처에서 두 차례 실행됐습니다. 마지막 실행은 코드 1로 종료했고, 보고서에서 압축 파일과 복원 파일이 확인되지 않았습니다. 당시 수집기에는 7-Zip 실행별 오류 원문을 기록하는 항목이 없었습니다. Notepad2 4.2.25는 두 번 모두 `USER32!OpenClipboard`에서 중단됐고, 저장 바이트가 기대한 수정 내용과 달랐습니다. SumatraPDF 3.1.2는 기본 열람을 통과했으나 두 번째 문서 시험은 실패했습니다. 한 실행은 `GDI32!SetLayout`에서 중단됐고 다른 실행은 코드 0으로 종료했습니다. 보고서 SHA-256은 `ae3e91b7be5621a18a479189b3bdda3fa9765b7404d26bd2ec88ed9d5d87bb02`입니다.

Windows RT 8.1(ARM32, 빌드 6.3.9600)의 Surface RT에서 `78f9588`로 SumatraPDF 3.1.2 데스크톱 시험 9단계를 모두 통과했습니다. 파일 메뉴에서 파일 선택 창을 열었다가 취소하고, 도구 모음에서 다시 열어 두 번째 문서의 파란 표시 5,270픽셀을 확인했습니다. 두 번째 창을 닫은 뒤 첫 문서에는 2쪽이 유지됐습니다. 뷰어와 시험 프로그램의 종료 코드는 모두 0이었고 보고서에는 `Samples: passed=1 total=1`이 기록됐습니다. 보고서 SHA-256은 `a5a46f7b7e8e512dbd680a41d5d7f85b9da2ce575d17a010062213e55a78d259`입니다. [Windows CI](https://github.com/che5ya/Rift86/actions/runs/49081958604)

Windows x64의 Rift86과 네이티브 x86에서는 `00c5009`로 파일 메뉴에서 두 번째 PDF를 선택해 표시했습니다. Windows RT 8.1(ARM32, 빌드 6.3.9600)의 Surface RT에서는 SumatraPDF 3.1.2에서 2쪽을 표시하고 도구 모음으로 확대한 뒤 첫 파일 선택 창을 열었다가 취소했습니다. 두 번째 파일 메뉴 단축키로는 메뉴가 열리지 않았습니다. 시험 프로그램은 두 번째 PDF를 선택하기 전에 `[file-open-selected] BLOCKED`를 기록하고 코드 2로 종료했습니다. 뷰어 종료 코드는 0이었습니다. 보고서 SHA-256은 `1443c0dca4f30cb45fe9f4166085bb8cb7b1f6a229db88b4c060f321c4a2171d`입니다. [Windows CI](https://github.com/che5ya/Rift86/actions/runs/49078968682)

SumatraPDF 3.1.2의 `d5a2263` 데스크톱 시험은 Windows x64의 Rift86과 네이티브 x86에서 모두 통과했습니다. 시험 프로그램은 파일 메뉴를 열고 도구 모음으로 페이지를 이동하고 확대했으며, 파일 선택 창을 열었다가 취소했습니다. [Windows CI](https://github.com/che5ya/Rift86/actions/runs/49077234808)

Windows RT 8.1(ARM32, 빌드 6.3.9600)의 Surface RT에서도 같은 `d5a2263` 패키지로 데스크톱 시험 7단계를 모두 통과했습니다. 메뉴 모음에 항목 7개가 표시됐고 파일 메뉴의 열기 항목과 도구 모음의 열기 버튼이 활성 상태였습니다. 도구 모음으로 2쪽을 표시하고 확대하자 녹색 표시가 1,850픽셀에서 2,961픽셀로 커졌습니다. 파일 메뉴에서 Windows 파일 선택 창을 열었다가 취소했고, 뷰어와 시험 프로그램의 종료 코드는 모두 0이었습니다. 보고서에는 `Samples: passed=1 total=1`이 기록됐습니다. `sumatra-ui-check.txt`의 SHA-256은 `43149d6f325a32708f157e4e299c91f04349ca860c653b6e11adeea0c500afd7`입니다.

Windows RT 8.1(ARM32, 빌드 6.3.9600)의 Surface RT에서 `ee37bab` 사용성 시험은 7-Zip 압축·해제와 복원 파일 해시를 통과했습니다. Notepad2와 SumatraPDF는 모두 코드 1로 종료했습니다. 첫 보고서에는 종료 코드와 결과 파일 상태가 기록됐습니다. 개정한 수집기는 최근 게스트 오류, 명령 한도, 안내서의 인수를 사용했는지를 기록하며 이미 실행한 시험 기록도 읽을 수 있습니다.

Linux 호스트에서 Notepad2에 `sample.txt`만 넘겨 시작 실패를 재현했습니다. 설정 파일을 찾는 중 미구현 `KERNEL32!SearchPathW`에 도달했습니다. 새 브리지는 게스트 마운트 안에서 파일을 찾으며, 수정한 Linux 실행기는 같은 인수로 편집기의 메시지 루프까지 도달했습니다. Windows 편집 시험도 편집기의 기본 옵션으로 문서를 열도록 갱신했습니다. [경로 시험](../tests/test_platform_bridge.c) · [Windows 편집 시험](../tests/notepad2_driver.c)

Surface RT에서 런타임 `0067e23`으로 Notepad2 4.2.25를 안내된 인수로 실행했고 종료 코드는 0이었습니다. SumatraPDF 3.1.2는 탭 표시줄을 제목 표시줄로 옮기던 중 두 차례 `USER32!SetParent`에 도달했습니다. 창 브리지가 이제 Windows 창과 게스트 창의 부모 관계를 함께 갱신합니다. 자동 열람 시험에도 탭을 켜서 런처와 같은 설정을 확인합니다. [창 대조 시험](../tests/test_window_instances.c) · [열람 시험](../tests/sumatra_test.cmd)

탭을 켠 SumatraPDF 3.1.2는 Windows x64의 런타임 `2af088e`와 네이티브 x86에서 열람 시험 7단계를 모두 통과했습니다. 양쪽에서 샘플 PDF 3쪽을 확인하고 페이지 이동, 200% 확대, 닫기와 다시 열기를 완료했습니다. [Windows 열람 결과](https://github.com/che5ya/Rift86/actions/runs/48781717420/job/149971568026)

Surface RT(Windows RT 8.1, ARM32, 빌드 6.3.9600)의 `922d4cd` 패키지는 탭을 켠 SumatraPDF 3.1.2로 대조 시험 55건, PDF 열기, 3쪽 표시와 200% 확대를 통과했습니다. 시험 프로그램은 닫기 요청 뒤 5초가 지나 뷰어를 중단했고 다시 열기를 건너뛰었습니다. 개정 시험은 정상 종료를 최대 45초 기다립니다. 보고서에는 `WM_CLOSE` 요청 시점, 게스트의 메시지 수신과 처리, 종료 코드와 소요 시간이 기록됩니다. [열람 시험 프로그램](../tests/sumatra_driver.c)

같은 Surface RT에서 탭을 켠 SumatraPDF 3.1.2의 `4210fe1` 시험이 대조 시험 55건과 열람 7단계를 모두 통과했습니다. 게스트는 `WM_CLOSE`를 받았고 시험 프로그램이 닫기를 요청한 시점부터 6,454ms 뒤 코드 0으로 종료했습니다. 다시 열린 창도 1,671ms에 코드 0으로 종료했고 시험 프로그램의 종료 코드는 0이었습니다. 남은 직접 사용 시험은 런처에서 앱을 열고 조작한 뒤 최근 실행에서 같은 실행을 다시 여는 과정입니다. [직접 사용 시험 안내](../tests/launcher_usability.ko.txt)

같은 패키지를 사용한 Surface RT에서 Notepad2 4.2.25는 문서 제목과 상태 표시줄을 표시했습니다. 편집 영역은 비어 있었고 메뉴와 사용자 입력을 쓸 수 없었습니다. 개정 시험은 저장 바이트를 검사하기에 앞서 편집 영역 크기, 메뉴 명령, 화면의 글자, 클릭에 따른 커서 이동을 확인합니다. `--notepad2-driver`를 지정해 만든 사용성 패키지에는 `check-notepad2.cmd`가 포함되며 `notepad2-check.txt`에 결과를 기록합니다. [Notepad2 시험](../tests/notepad2_driver.c) · [사용성 패키지 생성 도구](../tests/package_launcher_usability.py)

Windows RT 8.1(ARM32, 빌드 6.3.9600)의 Surface RT에서 런타임 `922d4cd`로 실행한 `check-notepad2.cmd`가 Notepad2 4.2.25 시험 8단계를 모두 통과했습니다. 시험 프로그램은 메뉴, 편집 영역 배치, 화면에 그려진 글자와 마우스·키보드에 따른 커서 이동을 확인했습니다. 편집, 실행 취소, 다시 실행, 저장, 닫기, 다시 열기가 완료됐으며 종료 코드는 0이었습니다. UTF-8 BOM과 CRLF를 포함해 저장 파일 27바이트가 기준과 일치했습니다. [Notepad2 시험](../tests/notepad2_driver.c) · [Windows 대조 결과](https://github.com/che5ya/Rift86/actions/runs/48789019071/job/149996807983)

Surface RT에서 런타임 `4210fe1`로 런처를 통해 직접 실행했을 때 Notepad2는 `USER32!GetIconInfo`, SumatraPDF는 `OLE32!CoCreateInstance`까지 도달한 뒤 코드 1로 종료했습니다. SumatraPDF에 전달한 인수는 안내서와 달랐습니다. 개정 런타임은 커서의 비트맵 핸들을 변환하고, 클래스가 등록되지 않은 게스트의 COM 활성화 요청에는 `REGDB_E_CLASSNOTREG`를 반환합니다. 패키지의 `SumatraPDF-arguments.txt`에는 검증에 사용한 인수가 들어 있습니다. [직접 사용 시험 안내](../tests/launcher_usability.ko.txt)

같은 Surface RT에서 런타임 `7157f78`로 Notepad2 4.2.25를 직접 실행한 결과, 런처에서 두 번 모두 코드 0으로 종료했고 저장한 문서의 해시가 기준과 일치했습니다. SumatraPDF 3.1.2는 `0x0047597c`의 `KERNEL32!GetEnvironmentVariableW`에 도달한 뒤 코드 1로 종료했습니다. 실행 인수는 안내서와 달랐다고 기록됐습니다. 새 런타임은 비어 있는 게스트 환경에서 변수가 없다는 오류를 반환합니다. 사용성 패키지에는 자동 열람 시험과 같은 설정도 들어 있습니다. [직접 사용 시험 안내](../tests/launcher_usability.ko.txt) · [환경 변수 조회 대조 시험](../tests/test_process_lookup_cli.py)

Surface RT에서 런타임 `45d87a2`로 SumatraPDF 3.1.2를 직접 실행한 결과, 첫 페이지가 표시되고 종료 코드 0이 기록됐습니다. 도구 모음 영역은 비어 있었고, 창을 최대화해도 문서 영역은 처음 너비를 유지했습니다. 개정 런타임은 창 크기 변경, 키보드·마우스 입력과 소유한 도구 모음의 명령을 전달합니다. 개정 시험은 최대화와 키 입력을 검증하며, `check-sumatra-ui.cmd`는 실기 도구 모음의 표시 여부, 크기와 버튼 수를 기록합니다. [직접 사용 시험 안내](../tests/launcher_usability.ko.txt) · [PDF 시험 프로그램](../tests/sumatra_driver.c)

Windows RT 8.1(ARM32, 빌드 6.3.9600)의 Surface RT에서 `84251c2`로 SumatraPDF 3.1.2 직접 사용 시험을 통과했습니다. 게스트 스레드당 1억 6천만 명령 한도를 사용했습니다. 자동 시험도 최대화, 도구 모음 버튼 14개와 이미지 목록, Page Down, 키보드 확대, 200% 확대, 다시 열기 등 10단계를 통과했습니다. 첫 창은 9,453ms, 다시 연 창은 1,875ms에 종료했습니다. 종전 기본값인 2천만 명령으로 실행했을 때는 명령 한도에 도달했습니다. [직접 사용 시험 안내](../tests/launcher_usability.ko.txt)

Surface RT의 `76a87a1` 첫 성능 측정에서 두 실행 모두 GUI 기본 명령 한도로 10단계를 통과했습니다. SumatraPDF 3.1.2 실행 파일의 SHA-256은 `91808c30b4759fe95b5333ef19ed1657268eb4579850492133fa71c04a1deeb4`입니다. 사용자 모드와 커널 모드의 프로세스 CPU 시간은 첫 실행에서 각각 21,031ms와 1,359ms, 다시 열기에서 10,375ms와 437ms였습니다. Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 한 차례 얻은 측정값입니다. [PDF 시험 프로그램](../tests/sumatra_driver.c)

| Surface RT에서 확인한 조작 | 응답 시간 |
| --- | ---: |
| 첫 페이지 열기 | 5,203ms |
| 최대화와 문서 영역 확인 | 563ms |
| Page Down으로 2쪽 표시 | 359ms |
| 2쪽을 200%로 확대 | 578ms |
| 200% 상태에서 3쪽 표시 | 9,313ms |
| 닫은 뒤 다시 열어 첫 페이지 표시 | 9,719ms |

## Win32 파일 호출 테스트

**기존 Surface RT 실기 결과.** 커밋 `d6399e0`을 clang 23.1.3으로 교차 빌드한 ARM32 실행기를 Windows RT 8.1(6.3.9600)에서 시험했습니다. 첫 번째 실행은 `1`(게스트의 `CloseHandle` 성공 값), 두 번째는 `0`을 출력했고, 실행기 종료 코드는 두 번 모두 `0`이었습니다. 두 실행 직후 각각 `fc /b`로 대조한 15바이트가 모두 일치했고 `result.txt`의 마지막 줄은 `PASS`였습니다.

| 실기 시험 파일 | SHA-256 |
| --- | --- |
| `write-file.exe` (게스트) | `772028ec3b2d0df061f0624e6ee6b41b8c666ce1f5c7e04ad2de48832c76746b` |
| `rift86-output.bin` (출력) | `22c13b2bdb22ad71a89b9acc94f85d8ccf5fa3a230828abc51fdd0e807b5bd90` |

**네이티브 Windows 결과.** Windows Server 2022 x64(10.0.20348.5870)의 WOW64에서 같은 x86 파일을 두 번 실행했습니다. 두 프로세스 모두 종료 코드 `1`로 끝났고 표준 출력은 비어 있었습니다. 두 번 모두 `fc /b`로 대조한 15바이트가 일치했습니다. 두 번째 실행에서도 `CREATE_NEW`는 실패하고 기존 파일 내용은 보존됐습니다. 게스트의 최종 반환값은 `CloseHandle`의 결과입니다. 이 Windows 실행에서는 핸들 값 `0xffffffff`에 대한 호출이 `1`을 반환했습니다. [Windows CI 관측 결과](https://github.com/che5ya/Rift86/actions/runs/47536435717)

**Surface RT 재시험을 통과했습니다.** clang 23.1.3으로 빌드한 커밋 `eb3ea67`의 ARM32 실행기는 Windows RT 8.1(6.3.9600)에서 `write-file.exe`를 두 번 실행해 모두 `1`을 출력했습니다. 네 가지 API의 개별 결과도 네이티브 Windows와 일치했습니다. 중복 생성 시 `CreateFileW`는 `0xffffffff`, 이어지는 `WriteFile`은 `0`, `CloseHandle(0xffffffff)`는 `1`, `CloseHandle(NULL)`은 `0`을 반환했습니다. 여섯 번 모두 실행기의 종료 코드는 `0`이었고, 매번 `fc /b`로 대조한 15바이트가 일치했습니다. 기기에서 수집한 `result.txt`의 마지막 줄은 `PASS`였습니다. [Windows 대조 시험 통과 기록](https://github.com/che5ya/Rift86/actions/runs/47536647631)

## 중첩 창 콜백 테스트

Windows Server 2022 x64(10.0.20348.5870)에서 커밋 `51ba9f0`으로 동일한 게스트(SHA-256 `7cd116474d3dd7df5a16e19f35af1fd3b8b56c66a9c3de815caec755e23ad704`)를 두 방식으로 실행했습니다. 네이티브 i386 프로세스는 표준 출력 없이 종료 코드 `42`로 끝났습니다. Windows SDK로 빌드한 x64 Rift86 실행기는 USER32를 통해 두 메시지를 전달했고, `42`를 출력한 뒤 종료 코드 `0`으로 끝났습니다. 별도의 Linux 어댑터 시험에서는 동시에 실행한 두 스레드가 중첩 콜백 동안 각자의 게스트 상태를 유지했습니다. [Windows CI 결과](https://github.com/che5ya/Rift86/actions/runs/47538878354)

Windows RT 8.1(6.3.9600)을 설치한 Surface RT에서 커밋 `3e7dba2`를 clang 23.1.3으로 빌드한 ARM32 실행기가 정확히 `42\r\n`을 출력하고 종료 코드 `0`으로 끝났습니다. 기기에서 `fc /b`로 대조한 출력 4바이트가 모두 일치했고, `result.txt`의 마지막 줄은 `PASS`였습니다. 회수한 압축 파일에서 x86 게스트와 ARM32 바이너리를 포함한 배포 ZIP의 원본 파일 8개가 바이트 단위로 모두 일치했습니다.

## 7-Zip 25.01 압축과 해제

**Surface RT 실기 검증 결과.** Windows RT 8.1(ARM, 빌드 6.3.9600)에서 clang 23.1.3으로 빌드한 `5d26d56` 실행기로 대조 프로그램 일곱 개를 실행했습니다. 각각 `42`부터 `48`까지 출력하고 종료 코드 `0`으로 통과했습니다. 공식 i386용 7-Zip 25.01은 `i`, `a`, `l`, `t`, `x`를 모두 코드 `0`으로 마쳤으며, 생성한 `corpus.7z`는 457바이트였습니다. 독립적으로 만든 기준 아카이브도 목록 조회·무결성 검사·해제를 통과했습니다. 두 아카이브 모두 복원한 `한글.txt`와 `nested/payload.bin`의 경로, 바이트, SHA-256이 입력과 일치했습니다. 실기 보고서의 최종 판정은 `Rift86 archive workflow: PASS`였습니다. 회수한 `result.txt`의 SHA-256은 `6330d3c2989020a38cb06e589dd1467c70e4a86692e9b8069f68891d1710894d`입니다.

**Linux x86-64 검증 결과.** Rift86가 공식 i386용 `7za.exe`의 임포트 144개를 연결하고 진입점 `0x004a6ae4`를 실행했습니다. 정보 조회·압축 생성·목록 조회·무결성 검사·해제가 모두 코드 `0`으로 끝났고, 추출한 상대 경로와 파일 두 개의 SHA-256이 원본과 일치했습니다. Rift86는 독립적으로 만든 기준 아카이브의 목록 조회·검사·해제도 통과했습니다. 네이티브 Linux용 7-Zip 25.01로 게스트가 만든 아카이브를 풀었을 때도 같은 파일 두 개를 확인했습니다.

Windows Server 2022 x64(10.0.20348.5870)의 Rift86 실행기로도 다섯 명령을 실행하고 두 아카이브의 복원 결과를 확인했습니다.

## Notepad2 4.2.25 한글 편집 시험

**기존 Surface RT 자동 시험 결과.** Windows RT 8.1(ARM32, 빌드 6.3.9600)을 실행하는 1세대 Surface RT에서 clang 23.1.3으로 빌드한 `2b66663` 실행기가 Notepad2 4.2.25(i386) 시험 10개를 모두 통과했습니다. 대조 시험 세 건은 중첩 창 콜백, C++ 문자열, CRT 정렬을 확인했습니다. 시험 프로그램은 Scintilla에 메시지를 직접 보내 문서를 편집한 뒤 저장하고 다시 열었습니다. 종료 코드는 0이었고, UTF-8 BOM과 CRLF 줄바꿈을 포함한 저장 파일 27바이트가 기준 파일과 모두 일치했습니다.

**Linux 호스트**에서 Rift86은 고정된 i386 Notepad2 4.2.25의 가져오기 504개를 연결하고 창 클래스 네 개를 등록한 뒤 Scintilla의 창 생성 콜백을 실행합니다. 선택 기능인 OLE 드롭 등록에 실패 HRESULT를 반환한 후 글꼴 측정, 창 영역 및 스크롤 상태 처리, 도구 모음 비트맵을 이미지 목록으로 변환하는 단계까지 진행했습니다. `6c47e95`에서 Surface RT(Windows RT 8.1 ARM32, 빌드 6.3.9600)는 창 대조 시험을 통과했고 Windows x64 Rift86과 같은 `COMCTL32!CreateStatusWindowW` 호출까지 도달했습니다. 갱신된 Linux 실행기는 공용 컨트롤을 생성한 뒤 문서를 열기 전 MSVCP60의 `std::_Lockit` 생성자까지 진행했습니다. [게스트 실행 파일과 저작권 고지](../PROVENANCE.md#notepad2-4225-test-guest)

`67074d1`에서 1세대 Surface RT(Windows RT 8.1, ARM32, 빌드 6.3.9600)는 중첩 창 시험을 통과했고 Notepad2 시작 중 `OLE32!RegisterDragDrop`까지 도달했습니다. Windows x64용 Rift86도 같은 호출까지 도달했습니다. Windows Server 2022의 WOW64에서 네이티브 x86 기준 시험은 열기·편집·저장·재열기를 모두 통과했습니다. 종료 코드는 0이었고 저장 파일의 SHA-256은 `1a03408e4c9086c5cfeb69d1ed3e0587f9aa4d1e2c7e47d270e0e75333ebdd11`이었습니다. [Windows 기준 시험 결과](https://github.com/che5ya/Rift86/actions/runs/47636216184/job/146039883255)

`b292691`에서 Surface RT(Windows RT 8.1 ARM32, 빌드 6.3.9600)의 창 대조 시험과 Notepad2 4.2.25 시험은 모두 게스트 진입 전에 `0xC0000139`(DLL 함수 진입점 누락)로 종료됐습니다. 이 ARM32 실행 파일은 COMCTL32의 창 서브클래스 함수 네 개를 이름으로 정적 가져오기했습니다. 수정한 실행기는 공용 컨트롤을 만들 때 함수 이름이나 기존 서수로 이를 찾습니다. 기기용 패키지를 만들 때 ARM32 가져오기 테이블도 확인합니다. Surface RT에서 `8df8904`로 다시 시험한 결과 기본 창 시험을 통과했고 Windows x64와 같은 `std::_Lockit` 생성자에 도달했습니다.

현재 실행기는 VC6 잠금과 문자열, CRT 정렬 콜백, 유니코드 파일 열기와 Windows 메시지 큐를 처리합니다. 시험 스크립트는 편집기를 시작하기 전 별도로 C++ 문자열과 CRT 정렬을 확인합니다. Windows x64의 `02f0225`에서 Rift86은 파일 열기·편집·실행 취소·다시 실행·저장을 통과했습니다. `2b66663`의 Windows x64 시험에서는 정상 종료와 재열기까지 통과했습니다. 대조 시험 세 건이 모두 통과했고 최종 파일의 SHA-256도 네이티브 x86 기준판과 일치했습니다. [통과한 Windows 시험](https://github.com/che5ya/Rift86/actions/runs/47665640359/job/146132851067) [Windows 시험](https://github.com/che5ya/Rift86/actions/runs/47665458186/job/146132268871)

## SumatraPDF 3.1.2 열람 시험

Windows에서 `c9819f0`의 네이티브 x86 SumatraPDF는 열람 시험 7단계를 모두 통과했습니다. x64용 Rift86은 대조 시험 두 건을 통과하고 파일에 있는 PE 인증서 테이블을 처리했습니다. 게스트 진입 전 PE 디렉터리 #6(디버그 메타데이터)에서 멈췄습니다. 같은 실행 파일에는 PE TLS 디렉터리도 있습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/47669474175/job/146144978539)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `c9819f0`의 대조 시험 두 건과 공식 ZIP의 SHA-256 검증을 통과했습니다. PowerShell이 `System.IO.Compression.FileSystem`을 불러오지 못해 게스트 준비 중에 멈췄습니다. 수정한 패키지는 .NET 기본 `DeflateStream`으로 검증한 ZIP을 풉니다. 오프라인으로 실행하려면 공식 `SumatraPDF-3.1.2.zip`이나 그 안의 `SumatraPDF.exe`를 `run-test.cmd` 옆에 둡니다. 스크립트는 어느 경우든 고정된 SHA-256을 확인한 뒤 사용합니다.

`120aec3`의 Windows 네이티브 x86 시험은 `DeflateStream`으로 검증된 ZIP을 풀고 열람 시험 7단계를 모두 통과했습니다. Windows x64용 Rift86은 오프라인 실행 파일의 해시를 확인하고 PE 디버그 디렉터리를 처리했습니다. 게스트 진입 전 디렉터리 #9(TLS, 스레드 로컬 저장소)에서 멈췄습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/47712409698/job/146280914010)

Windows RT 8.1(ARM32, 빌드 6.3.9600)을 실행하는 Surface RT에서 `120aec3`으로 다시 시험했습니다. 대조 시험 두 건과 공식 i386 SumatraPDF 3.1.2 ZIP 압축 해제를 통과했고, ZIP과 실행 파일의 SHA-256이 모두 기준과 일치했습니다. Rift86은 게스트 진입 전 Windows x64 시험과 같은 PE 디렉터리 #9에서 멈췄습니다. 보고서에는 `[open] BLOCKED`와 시험 프로그램 종료 코드 2가 기록됐습니다.

SumatraPDF 시험 패키지는 뷰어를 실행하기 전에 `tls-control.exe`도 실행합니다. 첫 게스트 스레드의 TLS 초기 데이터를 확인하고, 시작 콜백 두 개가 순서대로 같은 스레드의 저장소를 갱신한 뒤 진입점에 도달하는지 검사합니다. 같은 PE32 프로그램을 네이티브 x86 Windows와 Rift86 프로세스 모드에서 실행합니다. [TLS 대조 시험](../tests/test_pe_tls.py)

`59302e0`에서 TLS 대조 프로그램은 네이티브 x86 Windows와 x64용 Rift86에서 모두 종료 코드 42를 반환했습니다. 네이티브 뷰어는 열람 시험 7단계를 통과했습니다. Rift86은 SumatraPDF의 PE TLS 디렉터리를 처리하고 게스트 진입 전 PE 로드 구성에서 멈췄습니다. 실행 파일에는 92바이트 로드 구성과 제어 흐름 보호(CFG) 계측을 나타내는 `GuardFlags = 0x100`이 들어 있습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/47829050150/job/146662787237)

Windows RT 8.1(ARM32, 빌드 6.3.9600)을 실행하는 Surface RT에서도 `59302e0`의 대조 시험 세 건이 모두 통과했습니다. TLS 대조 프로그램은 시작 콜백 두 개를 실행하고 종료 코드 42를 반환했습니다. 공식 i386 SumatraPDF 3.1.2 ZIP과 압축을 푼 실행 파일의 SHA-256은 모두 기준과 일치했습니다. SumatraPDF는 Windows x64 시험과 같은 PE 로드 구성에서 게스트 진입 전에 멈췄고, 실기 보고서에는 `[open] BLOCKED`가 기록됐습니다.

SumatraPDF 시험 패키지에는 함수 테이블이 없는 PE32 CFG 대조 프로그램도 들어 있습니다. Win32 x86의 CFG 검사 포인터 호출로 이미지 안의 정상 대상을 확인하고 ECX에 든 대상 주소와 스택이 유지되는지 검사합니다. Rift86 모드의 별도 대조 시험은 널 대상을 호출 전에 거부하는지 확인합니다. [CFG 대조 시험](../tests/test_pe_cfg.py)

`c8e3727`에서 네이티브 x86 Windows는 CFG 대조 시험과 열람 시험 7단계를 통과했습니다. Windows x64용 Rift86은 정상 CFG 대조 시험을 통과하고 널 대상을 거부했습니다. Rift86은 SumatraPDF의 가져오기 602개를 연결하고 CFG 검사 포인터와 정적 TLS를 초기화한 뒤 `0x0064a269`의 앱 진입점에 도달했습니다. 접두사 붙은 근거리 `RET`를 처리한 뒤, 게스트 주소 `0x0064bc6a`에서 `LOCK` 접두사 `F0`로 시작하는 미지원 명령을 보고했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/47836743205/job/146689579548)

Windows RT 8.1(ARM32, 빌드 6.3.9600)을 실행하는 Surface RT에서는 `c8e3727`의 대조 시험 5건이 모두 통과했습니다. 정상 CFG 호출이 성공했고 널 대상은 거부됐습니다. 공식 i386 SumatraPDF 3.1.2 ZIP과 실행 파일의 SHA-256은 기준과 일치했습니다. 실기 실행기는 가져오기 602개를 연결하고 CFG 검사 포인터와 정적 TLS를 초기화한 뒤 앱 진입점 `0x0064a269`에서 실행을 시작해 `KERNEL32!IsProcessorFeaturePresent`를 호출했습니다. 그 뒤 Windows x64와 같은 주소 `0x0064bc6a`의 `LOCK` 접두사(`F0`)에서 멈췄고 `[open] BLOCKED`를 기록했습니다.

`b08f598`에서는 네이티브 x86 Windows와 Windows x64용 Rift86이 `LOCK CMPXCHG`, `LoadLibraryExW`, 동적 TLS 대조 시험을 모두 통과했습니다. Rift86에서는 임계 구역 초기화와 BND 접두사가 붙은 분기를 지나 PDF를 열기 전 `0x00666d85`의 `KERNEL32!GetProcessHeap`에서 멈췄습니다. 네이티브 뷰어는 열람 시험 7단계를 모두 통과했습니다. `--trace`로 실행하면 미지원 명령이 나올 때 실행 코드의 최대 15바이트를 기록합니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/47851821822/job/146742204761)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `6432fa5`의 대조 시험 8건이 모두 통과했습니다. 공식 SumatraPDF 3.1.2 i386 ZIP과 압축을 푼 실행 파일의 SHA-256이 기준과 일치했습니다. Rift86은 가져오기 602개를 연결한 뒤 Windows x64 시험과 같은 `0x00666d85`의 `KERNEL32!GetProcessHeap`까지 진행했습니다. 첫 쪽을 표시하기 전에 `[open] BLOCKED`가 기록됐고, 시험 프로그램은 코드 2로 종료했습니다.

`d7964eb`에서 Windows x64용 Rift86은 대조 시험 10건을 모두 통과했습니다. 힙과 파일 유형 대조 시험은 네이티브 x86 Windows에서도 통과했습니다. Rift86은 `GetProcessHeap`, `LOCK INC`, `GetFileType`, `GetCommandLineA`를 처리했고, PDF를 표시하기 전에 `0x00667f3d`의 `KERNEL32!GetStringTypeW`에서 멈췄습니다. 네이티브 뷰어는 열람 시험 7단계를 모두 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/47865792604/job/146791633365)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `e185e3d`의 대조 시험 10건을 모두 통과했습니다. 공식 ZIP과 압축을 푼 SumatraPDF 3.1.2 i386 실행 파일의 SHA-256이 기준과 일치했습니다. 뷰어는 가져오기 602개를 연결한 뒤 힙과 명령줄 초기화를 진행했습니다. `GetACP`, `GetCPInfo`, `MultiByteToWideChar`를 처리한 후 Windows 시험과 같은 `0x00667f3d`의 `GetStringTypeW`에서 멈췄습니다. 실기 보고서에는 `[open] BLOCKED`와 시험 프로그램 종료 코드 2가 기록됐습니다.

`1fb93ae`에서 Windows x64용 Rift86은 대조 시험 12건을 모두 통과했습니다. 문자 분류, 로캘 변환과 추가된 잠금 명령 대조 시험은 네이티브 x86 Windows에서도 통과했고, 네이티브 뷰어는 열람 시험 7단계를 모두 완료했습니다. Rift86은 `GetStringTypeW`, `LCMapStringW`, `LOCK XADD`를 지난 뒤 첫 페이지를 표시하기 전 `0x0064a073`의 x87 `FNCLEX`(`DB E2`)에서 멈췄습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/47950328161/job/147086438850)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `1355a85`의 대조 시험 12건이 모두 통과했습니다. 공식 ZIP과 SumatraPDF 3.1.2 i386 실행 파일의 해시가 기준과 일치했습니다. Rift86은 가져오기 602개를 연결한 뒤 Windows x64 시험과 같은 `0x0064a073`의 x87 `FNCLEX`에서 멈췄습니다. 보고서에는 `[open] BLOCKED`와 시험 프로그램 종료 코드 2가 기록됐습니다.

`6037c40`에서 Windows x64용 Rift86은 대조 시험 15건을 모두 통과했습니다. x87, ANSI 모듈 경로, SLIST 대조 시험은 네이티브 x86 Windows에서도 통과했습니다. Rift86은 `FNCLEX`, `GetModuleFileNameA`, `InitializeSListHead`를 지난 뒤 첫 페이지를 표시하기 전 `0x0064a310`의 `KERNEL32!CreateEventW`에서 멈췄습니다. 네이티브 뷰어는 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/47953422309/job/147097153793)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `cb26738`의 대조 시험 15건을 모두 통과했고 배포 ZIP과 실행 파일의 해시도 일치했습니다. Rift86은 가져오기 602개를 연결한 뒤 `InitializeSListHead`, `GetEnvironmentStringsW`, `FreeEnvironmentStringsW`를 호출했습니다. 이후 Windows x64와 같은 `KERNEL32!CreateEventW`에서 멈춰 첫 페이지 열기가 차단됐고 시험 프로그램은 코드 2로 종료했습니다.

`f334e6a`에서 Windows x64용 Rift86은 대조 시험 18건을 통과했습니다. 네이티브 x86 Windows도 이벤트 대조 시험 두 건, x87 스택 대조 시험, 열람 시험 7단계를 통과했습니다. Rift86은 `CreateEventW`, `FLDZ`와 x87 실수 저장을 처리한 뒤 `0x004b6055`의 `KERNEL32!CreateThread`에서 멈췄습니다. 첫 페이지 열기는 여전히 차단됐습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48066869176/job/147479057974)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `0a72f7e`로 이름 있는 이벤트, 여러 핸들 대기와 x87 스택을 포함한 대조 시험 18건을 통과했습니다. 배포 ZIP과 실행 파일의 해시가 일치했습니다. SumatraPDF는 가져오기 602개를 연결하고 첫 페이지를 표시하기 전 같은 `KERNEL32!CreateThread`에서 멈췄습니다. 실기 보고서에 `[open] BLOCKED`와 시험 프로그램 종료 코드 2가 기록됐습니다.

`2a333a2`에서 Windows의 두 실행 경로 모두 게스트 스레드와 정적 TLS 대조 시험을 통과했습니다. Rift86은 `CreateThread`, `SetEvent`, `ResetEvent`를 지난 뒤 `0x00669445`의 `KERNEL32!GetUserDefaultLCID`에서 멈췄습니다. 네이티브 뷰어는 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48092319629/job/147568971325)

`4874e33`의 Windows 시험에서 Rift86 대조 시험 23건을 통과했습니다. SumatraPDF는 사용자 로캘 조회를 처리하고 게스트 시스템 디렉터리를 얻었습니다. 시스템 DLL 초기화 중 `LoadLibraryW`가 전체 경로를 거부하자 뷰어는 `0x0042ec74`에서 널 주소에 쓰기를 시도했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48093873756/job/147574578344)

`0055291`에서 Windows x64용 Rift86은 가상 시스템 디렉터리를 통해 `kernel32.dll`과 `ntdll.dll`을 여는 검사를 포함해 대조 시험 23건을 통과했습니다. SumatraPDF는 `0x004b7430`에서 작업 스레드를 시작하고 시스템 DLL 초기화를 마친 뒤 `0x0042d832`의 `KERNEL32!GetTempPathW`에서 멈췄습니다. 첫 페이지 열기는 여전히 차단됐습니다. 네이티브 x86 뷰어는 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48094410464/job/147576499130)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `d658c40`으로 대조 시험 23건을 모두 통과했습니다. 공식 ZIP과 실행 파일의 해시가 기준과 일치했습니다. SumatraPDF는 가져오기 602개를 연결하고 작업 스레드 시작과 시스템 DLL 초기화를 마친 뒤 `0x0042d832`의 `KERNEL32!GetTempPathW`에서 멈췄습니다. 실기 보고서에는 `[open] BLOCKED`와 시험 프로그램 종료 코드 2가 기록됐습니다.

임시 파일과 레지스트리 대조 시험은 네이티브 x86 Windows와 Windows x64용 Rift86에서 통과했습니다. 뷰어는 `GetTempPathW`, `RegOpenKeyExW`, `GetFullPathNameW`, `GetLongPathNameW`를 통과했고 `5496271`에서 `0x004cb63d`의 `KERNEL32!CreateToolhelp32Snapshot`에서 멈췄습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48101496694/job/147601731409)

`8b7d9e3`의 Windows x64용 Rift86은 모듈 스냅샷과 확장 메모리 상태를 포함해 대조 시험 27건을 통과했습니다. SumatraPDF는 모듈 목록과 메모리 정보를 읽은 뒤 `0x004cb565`의 x87 `FILD`에 도달했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48102202748/job/147604262080)

`8515468`의 Windows x64용 Rift86은 대조 시험 28건을 모두 통과했습니다. 네이티브 x86도 새 대조 시험과 열람 시험 7단계를 통과했습니다. Rift86은 `FILD`를 처리한 뒤 첫 페이지를 렌더링하기 전 `0x004cb575`의 x87 `FCHS`(`D9 E0`)에서 멈췄습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48102842058/job/147606502543)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `10828fd`의 대조 시험 28건을 모두 통과했습니다. SumatraPDF는 모듈과 메모리 정보를 읽고 `FILD`를 처리한 뒤 같은 `FCHS`에서 멈췄습니다. 첫 페이지는 표시되지 않았고 시험 프로그램은 코드 2로 종료했습니다.

`b15529f`의 Windows x64용 Rift86은 대조 시험 29건을 통과했습니다. 네이티브 x86은 새 x87 산술 대조 시험과 열람 시험 7단계를 통과했습니다. Rift86은 `FCHS`를 지나 `0x004cb58d`의 x87 `FXCH ST(1)`(`D9 C9`)까지 진행했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48108167645/job/147625522102)

`45ae177`의 Windows x64용 Rift86은 x87 레지스터 교환, 비교, 정수 저장을 포함한 대조 시험 30건을 모두 통과했습니다. SumatraPDF는 `FXCH`를 지난 뒤 첫 페이지를 표시하기 전 `0x0066d45f`의 `FLDLG2`(`D9 EC`)에서 멈췄습니다. 같은 명령 시퀀스 뒤쪽에 `FYL2X`도 확인됐습니다. 네이티브 x86은 새 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48109885386/job/147631683340)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `6e4342c`의 대조 시험 30건이 모두 통과했습니다. 해시 검증을 마친 SumatraPDF 3.1.2 i386 실행 파일은 같은 `FLDLG2`에서 멈췄습니다. 보고서에는 `[open] BLOCKED`와 시험 프로그램 종료 코드 2가 기록됐습니다.

`0fb75eb`의 Windows x64용 Rift86은 대조 시험 31건을 모두 통과했고, 네이티브 x86은 로그 대조 시험과 열람 시험 7단계를 통과했습니다. Rift86에서 SumatraPDF는 `FLDLG2`와 `FYL2X`를 지난 뒤 첫 페이지를 표시하기 전 `0x0066e471`의 x87 `FRNDINT`(`D9 FC`)에서 멈췄습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48113679894/job/147645210029)

`6a4333e`의 Windows x64용 Rift86은 대조 시험 32건을 모두 통과했습니다. SumatraPDF는 `FRNDINT`와 OLE·공용 컨트롤 초기화를 지난 뒤 `0x0041e818`의 `gdiplus.dll!GdiplusStartup`에서 멈췄습니다. 첫 페이지는 표시되지 않았습니다. 네이티브 x86은 반올림 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48114301483/job/147647427888)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `d35d183`의 대조 시험 32건을 모두 통과했습니다. 해시 검증을 마친 SumatraPDF 3.1.2 i386 실행 파일은 x87 로그·반올림 구간을 지나 같은 `GdiplusStartup`에서 멈췄습니다. 보고서에는 `[open] BLOCKED`와 시험 프로그램 종료 코드 2가 기록됐습니다.

`5dd2ede`의 Windows x64용 Rift86은 GDI+ 시작, 알림 함수, 비트맵 그리기를 포함한 대조 시험 34건을 통과했습니다. 네이티브 x86도 새 대조 시험 두 건과 열람 시험 7단계를 통과했습니다. Rift86은 GDI+ 초기화와 창 클래스 등록을 지나 `0x004a950e`의 `KERNEL32!GetFileAttributesExW`까지 진행했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48192327796/job/147923092563)

`c9615de`의 Windows x64용 Rift86은 대조 시험 35건을 통과했습니다. SumatraPDF는 설정 파일을 열어 읽은 뒤 설정을 처리하는 중 `0x004c9552`의 `KERNEL32!SystemTimeToFileTime`에 도달했습니다. 네이티브 x86은 파일 메타데이터 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48193043251/job/147925543150)

`4be5b99`의 Windows x64용 Rift86은 대조 시험 36건을 통과했습니다. SumatraPDF는 UTC 날짜를 변환하고 창 아이콘과 기본 GDI 객체를 불러온 뒤 첫 페이지를 표시하기 전 `0x0041d906`의 `GDI32!CreateBitmap`에서 멈췄습니다. 네이티브 x86은 날짜 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48193494565/job/147927120688)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `a17bc72`의 대조 시험 36건이 모두 통과했습니다. GDI+ 비트맵 그리기와 픽셀 읽기도 통과했습니다. 해시 검증을 마친 SumatraPDF 3.1.2 i386은 첫 페이지를 표시하기 전 같은 `CreateBitmap`에서 멈췄습니다. 보고서에는 `[open] BLOCKED`와 종료 코드 2가 기록됐습니다.

`38fc4b7`의 Windows x64용 Rift86은 대조 시험 37건을 통과했습니다. SumatraPDF는 창 분할기의 비트맵과 패턴 브러시를 만든 뒤 자체 커서를 읽는 `0x0041d9ce`의 `USER32!LoadCursorW`에서 멈췄습니다. 네이티브 x86은 패턴 브러시 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48331502743/job/148400967301)

`a1d5a12`의 Windows x64용 Rift86은 대조 시험 38건을 통과했습니다. SumatraPDF는 메인 창 클래스 `SUMATRA_PDF_FRAME`을 등록하고 커서와 비트맵 리소스를 불러온 뒤, 첫 페이지를 표시하기 전 `0x004148b8`의 `USER32!ShowScrollBar`에 도달했습니다. 네이티브 x86은 창 리소스 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48332528122/job/148404610017)

`fc80462`의 Windows x64용 Rift86은 대조 시험 39건을 통과했습니다. SumatraPDF는 `ShowScrollBar`를 지나 `0x004bdcc1`의 `USER32!CreateMenu`까지 진행했습니다. 첫 페이지는 표시되지 않았습니다. 네이티브 x86은 스크롤바 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48333238630/job/148407156869)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `7d3d294`의 대조 시험 39건이 모두 통과했습니다. 해시 검증을 마친 SumatraPDF 3.1.2 i386은 같은 `CreateMenu` 호출까지 진행했습니다. 시험 프로그램은 `[open] BLOCKED`를 기록하고 이후 열람 시험 6단계를 생략한 뒤 코드 2로 종료했습니다.

`71b4a36`의 Windows x64용 Rift86은 대조 시험 40건을 통과했고 SumatraPDF는 메인 창에 메뉴를 연결했습니다. 뷰어는 첫 페이지를 표시하기 전 `0x004ac0da`의 `gdiplus.dll!GdipCreatePath`에 도달했습니다. 네이티브 x86은 메뉴 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48342954894/job/148442194676)

`a8adc51`의 Windows x64용 Rift86은 대조 시험 41건을 통과했습니다. SumatraPDF는 탭 윤곽을 만들고 경로 데이터를 읽은 뒤, 기본 UI 글꼴을 조회하는 `0x004add91`의 `USER32!SystemParametersInfoW`에서 첫 페이지 표시 전에 멈췄습니다. 네이티브 x86은 GDI+ 경로 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48344507960/job/148447756178)

`a5c5aa9`의 Windows x64용 Rift86은 대조 시험 42건을 통과했습니다. SumatraPDF는 기본 UI 글꼴을 만들고 도구 모음의 이미지 목록에 아이콘을 추가한 뒤, 도구 모음 설정 중 `0x004abc95`의 `SendMessageW`에서 멈췄습니다. 네이티브 x86은 창 설정 대조 시험과 열람 시험 7단계를 모두 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48345403418/job/148450980661)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `290bdc0`의 대조 시험 42건이 모두 통과했습니다. 해시 검증을 마친 SumatraPDF 3.1.2 i386은 같은 명령 주소에서 멈췄습니다. 도구 모음 로그에 `TB_ADDBUTTONSW`(`0x0444`)가 기록됐습니다. 시험 프로그램은 `[open] BLOCKED`를 기록하고 이후 열람 시험 6단계를 생략한 뒤 코드 2로 종료했습니다.

`9e2efed`의 Windows x64용 Rift86은 대조 시험 43건을 통과했습니다. SumatraPDF는 도구 모음에 버튼을 등록하고 도구 모음을 리바에 배치한 뒤 페이지 이동 컨트롤에 글꼴을 지정했습니다. 입력란의 창 프로시저를 교체하는 `0x004ab92b`의 `USER32!SetWindowLongW`에서 첫 페이지 표시 전에 멈췄습니다. 네이티브 x86은 도구 모음 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48349393744/job/148465400030)

`a74f52f`의 Windows x64용 Rift86은 도구 모음과 입력란을 포함한 대조 시험 43건을 통과했습니다. SumatraPDF는 페이지 번호 입력란의 콜백을 등록한 뒤 레이블 크기 계산 중 `0x00427c64`의 `USER32!GetWindowDC`까지 진행했습니다. 네이티브 x86은 열람 시험 7단계를 모두 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48349897987/job/148467224798)

`1740522`의 Windows x64용 Rift86은 대조 시험 43건을 통과했습니다. SumatraPDF는 페이지 레이블의 크기를 계산하고 컨트롤을 배치한 뒤, 검색 입력란의 커서를 지정하는 `0x004aa7a4`의 `USER32!SetClassLongW`에 도달했습니다. 첫 페이지는 표시되지 않았습니다. 네이티브 x86은 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48350394589/job/148468995037)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `60d985e`의 대조 시험 43건이 모두 통과했습니다. 해시 검증을 마친 SumatraPDF 3.1.2 i386은 같은 `SetClassLongW` 호출에서 멈췄습니다. 시험 프로그램은 `[open] BLOCKED`를 기록하고 이후 열람 시험 6단계를 생략한 뒤 코드 2로 종료했습니다.

`410606b`의 Windows x64용 Rift86은 대조 시험 44건을 통과했습니다. SumatraPDF는 검색 입력란의 커서를 설정하고 `HideCaret`을 호출한 뒤 `0x0042ce14`의 `USER32!DefWindowProcW`에 도달했습니다. 네이티브 x86은 커서 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48352956982/job/148478270586)

`bc223f2`의 Windows x64용 Rift86은 대조 시험 44건을 통과했습니다. SumatraPDF는 기본 창 메시지 처리를 지나 `0x0065a30d`의 `BTS [ESP], EAX`에 도달했습니다. 시험 프로그램은 `[open] BLOCKED`를 기록했습니다. 네이티브 x86은 창 제목과 커서 대조 시험, 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48353874815/job/148481585647)

`b101eb2`의 Windows x64용 Rift86은 대조 시험 45건을 통과했습니다. SumatraPDF는 레지스터가 지정하는 비트 연산을 실행한 뒤 첫 페이지 표시 전 `0x0067265c`의 x87 `FSQRT`에 도달했습니다. 네이티브 x86은 비트 명령 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48354829341/job/148485021236)

`5b40d3b`의 Windows x64용 Rift86은 대조 시험 46건을 통과했습니다. SumatraPDF는 `FSQRT`를 실행한 뒤 여러 창을 한 번에 배치하는 `0x00418d76`의 `USER32!BeginDeferWindowPos`에 도달했습니다. 첫 페이지는 표시되지 않았습니다. 네이티브 x86은 제곱근 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48355812610/job/148488601526)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `c83459e`의 대조 시험 46건이 모두 통과했습니다. 해시를 검증한 SumatraPDF 3.1.2 i386은 같은 `BeginDeferWindowPos` 호출에 도달했습니다. 시험 프로그램은 `[open] BLOCKED`를 기록하고 이후 6단계를 생략한 뒤 코드 2로 종료했습니다.

`f0c6c7e`의 Windows x64용 Rift86은 대조 시험 47건을 통과했습니다. SumatraPDF는 창 일괄 배치 호출을 마치고 `0x004a5669`의 `SendMessageW`에서 검색 입력란의 수정 상태를 설정하는 `EM_SETMODIFY`에 도달했습니다. 네이티브 x86은 일괄 배치 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48546578386/job/149152216002)

`1279d99`의 Windows x64용 Rift86은 대조 시험 48건을 통과했습니다. SumatraPDF는 `EM_SETMODIFY`를 지나 `0x004aa741`의 `USER32!SetWindowLongW`에 도달했습니다. 첫 페이지는 표시되지 않았습니다. 네이티브 x86은 입력란 수정 상태 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48547351934/job/149154903421)

`fdab9bb`의 Windows x64용 Rift86은 대조 시험 49건을 통과했습니다. SumatraPDF는 창 스타일을 바꾸고 입력 커서를 다시 표시한 뒤 `0x004b3361`의 `USER32!PostMessageW`에 도달했습니다. 시험 프로그램은 첫 페이지를 표시하기 전에 `[open] BLOCKED`를 기록했습니다. 네이티브 x86은 창 스타일 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48547999616/job/149157180000)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `7ac3fc2`의 대조 시험 49건이 모두 통과했습니다. 해시를 검증한 SumatraPDF 3.1.2 i386은 같은 `PostMessageW` 호출에 도달했습니다. 시험 프로그램은 `[open] BLOCKED`를 기록하고 이후 6단계를 생략한 뒤 코드 2로 종료했습니다.

`4e3a2d0`의 Windows x64용 Rift86은 작업 스레드에서 메시지 전용 창으로 메시지를 보내는 시험을 포함해 대조 시험 50건을 통과했습니다. SumatraPDF는 그 창을 만드는 콜백의 `0x0042f94f`에서 간접 점프로 `DefWindowProcW`에 도달했습니다. Rift86은 스택 불균형을 기록하고 첫 페이지 표시 전에 멈췄습니다. 네이티브 x86은 메시지 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48550201596/job/149164844608)

`c11a7a0`의 Windows x64용 Rift86은 메시지 전용 창의 stdcall 꼬리 점프를 포함한 대조 시험 50건을 통과했습니다. SumatraPDF는 작업 창을 만들고 `PostMessageW`를 지나 `0x0043121b`의 `KERNEL32!RaiseException`에서 첫 페이지 표시 전에 멈췄습니다. 네이티브 x86은 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48550781036/job/149166890382)

`28da536`의 Windows x64용 Rift86은 대조 시험 50건을 통과했습니다. SumatraPDF는 스레드 이름 알림을 지나 `0x00430122`의 `SHLWAPI!PathIsNetworkPathW`에 도달했습니다. 시험 프로그램은 첫 페이지를 표시하기 전에 `[open] BLOCKED`를 기록했습니다. 네이티브 x86은 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48551401952/job/149169101237)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `8c3d2d8`의 대조 시험 50건이 모두 통과했습니다. 해시를 검증한 SumatraPDF 3.1.2 i386은 같은 `PathIsNetworkPathW` 호출에서 멈췄습니다. 시험 프로그램은 `[open] BLOCKED`를 기록하고 이후 6단계를 생략한 뒤 코드 2로 종료했습니다.

`30d41f4`의 Windows x64용 Rift86은 대조 시험 51건을 통과했습니다. SumatraPDF는 문서 경로를 판별하고 메시지 루프에 진입한 뒤, 다시 그리기 요청을 처리하는 `0x004b346f`의 `USER32!KillTimer`에 도달했습니다. 첫 페이지는 표시되지 않았습니다. 네이티브 x86은 경로 대조 시험과 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48556795134/job/149188112110)

`95beb1e`의 Windows x64용 Rift86은 창 타이머 교체와 전달을 포함해 대조 시험 52건을 통과했습니다. SumatraPDF는 `KillTimer`를 지나 실행을 유지했습니다. 시험 프로그램은 첫 페이지의 색 표식을 기다리다가 제한 시간에 도달해 `[open] BLOCKED`를 기록했습니다. 네이티브 x86은 열람 시험 7단계를 통과했습니다. [Windows 시험 결과](https://github.com/che5ya/Rift86/actions/runs/48557816740/job/149191714761)

`523efe3`의 Windows x64용 Rift86은 대조 시험 52건을 통과했습니다. SumatraPDF는 `WM_PAINT`를 받아 그리기 컨텍스트를 얻고 `FillRect`를 호출했습니다. 첫 페이지를 표시하기 전 `0x004b18cb`의 `GDI32!CreatePen`에서 멈췄습니다. 그리기 컨텍스트와 비트맵 전송을 확인하는 Windows 시험도 통과했습니다. [Windows 열람 시험](https://github.com/che5ya/Rift86/actions/runs/48559235991/job/149196763743) · [Windows GDI 시험](https://github.com/che5ya/Rift86/actions/runs/48559308182/job/149197023160)

`78b0be1`의 Windows x64용 Rift86은 대조 시험 52건을 통과했습니다. SumatraPDF는 페이지 테두리를 그리고 `BitBlt`로 캔버스 버퍼를 복사한 뒤 `EndPaint`를 호출했습니다. 이어 작업 스레드가 `0x004811c1`의 `KERNEL32!CreateFileMappingW`에서 멈췄습니다. 첫 페이지의 색 표식은 표시되지 않아 시험 프로그램이 `[open] BLOCKED`를 기록했습니다. 네이티브 x86은 열람 시험 7단계를 통과했습니다. [Windows 열람 시험](https://github.com/che5ya/Rift86/actions/runs/48559807956/job/149198769179)

1세대 Surface RT의 Windows RT 8.1(ARM32, 빌드 6.3.9600)에서 `e3fc692`의 대조 시험 52건이 모두 통과했습니다. 해시를 검증한 SumatraPDF 3.1.2 i386은 `0x00427b65`의 `USER32!DrawTextW`에서 멈췄습니다. 시험 프로그램은 `[open] BLOCKED`를 기록하고 이후 6단계를 생략한 뒤 코드 2로 종료했습니다.

`14028fb`의 Windows x64용 Rift86은 대조 시험 54건을 통과했습니다. SumatraPDF는 첫 페이지를 표시했고 네이티브 x86 기준과 같은 빨간 표식 픽셀 1,850개가 검출됐습니다. 다음 페이지 표시를 기다리는 동안 렌더링 스레드가 명령 한도에 도달했습니다. [Windows 열람 시험](https://github.com/che5ya/Rift86/actions/runs/48565260997/job/149218168500)

`dc86848`의 Windows x64용 Rift86은 게스트 스레드당 1억 6천만 명령 한도로 대조 시험 54건과 열람 시험 7단계를 모두 통과했습니다. SumatraPDF는 1쪽을 표시하고 전체 3쪽을 확인했으며, 2쪽과 3쪽으로 이동하고 200%로 확대했습니다. 정상 종료한 뒤 다시 열었을 때 1쪽이 표시됐고 시험 프로그램은 코드 0으로 종료했습니다. [통과한 Windows 열람 시험](https://github.com/che5ya/Rift86/actions/runs/48565645872/job/149219530458)

Windows RT 8.1(ARM32, 빌드 6.3.9600)의 Surface RT에서도 `284057b` 패키지로 대조 시험 54건과 SumatraPDF 3.1.2 열람 시험 7단계를 모두 통과했습니다. 각 쪽과 200% 확대 상태의 색 표식을 확인했고, 닫기와 다시 열기를 마친 뒤 시험 프로그램이 코드 0으로 종료했습니다.

## 7-Zip 25.01 기동 시험 이력

시험 게스트는 공식 `7z2501-extra.7z` 최상위의 i386용 `7za.exe`(858,112바이트)입니다. 커밋 `eb100c4`에서 Linux 실행기(런타임 소스는 `3e7dba2`와 동일)에 `./build/rift86-run /path/to/7za.exe`로 파일을 전달했을 때 게스트 진입점에 도달하기 전에 종료 코드 `1`로 끝났습니다. 진단 메시지는 `PE32 load: unsupported nonempty PE data directory`였습니다. 당시 로더가 처음 거부한 항목은 2번 리소스 디렉터리(RVA `0xd8000`, 크기 `0x7d0`)였습니다. 당시 실행기는 실행 파일 경로만 인수로 받았습니다. [시험에 사용한 릴리스 파일](../tests/sevenzip_release.json)

Windows RT 8.1(ARM, 빌드 6.3.9600)을 실행하는 Surface RT에서 clang 23.1.3으로 빌드한 `053eb00` 실행기는 표준 출력 없이 코드 `1`로 종료했습니다. 오류 메시지는 위 Linux 결과와 일치했고, 실기 기록은 게스트 진입 전 `BLOCKED`였습니다. [실기 결과 기록 c861fae](https://github.com/che5ya/Rift86/commit/c861fae1891b9ee711d8a5272feb4963097684a8)

Windows Server 2022(빌드 20348)에서 네이티브 i386용 7-Zip 25.01로 압축(`a`)과 해제(`x`)를 실행했고, 두 명령 모두 종료 코드 `0`을 반환했습니다. 복원한 두 파일 `한글.txt`와 `nested/payload.bin`의 상대 경로와 SHA-256 해시가 원본과 일치했습니다. [네이티브 Windows 대조 결과](https://github.com/che5ya/Rift86/actions/runs/47542610556)

로더는 2번 리소스 디렉터리 전체가 한 섹션의 초기화된 바이트 범위에 있고 루트 헤더와 항목 표가 디렉터리 안에 들어가는지 확인한 뒤 리소스를 데이터로 매핑합니다. 커밋 `5dc9423`의 Linux 실행기와 Windows Server 2022 x64(10.0.20348.5870) 실행기에서 `resource-control.exe`가 리소스 데이터의 4바이트 값을 직접 읽었고, 실행기는 `42`를 출력한 뒤 종료 코드 `0`으로 끝났습니다. 같은 `7za.exe`는 표준 출력 없이 게스트 진입 전에 코드 `1`로 종료했습니다. 진단은 `PE32 load: unsupported nonempty PE data directory #5`로, 5번은 기준 주소 재배치 디렉터리입니다. 리소스 트리의 하위 항목 탐색과 Win32 리소스 API는 아직 미구현입니다. Windows에서 대조 프로그램을 직접 실행하면 출력 없이 종료 코드 `42`를 반환했습니다. [Windows 배치 및 네이티브 실행 결과](https://github.com/che5ya/Rift86/actions/runs/47543610087)

같은 Surface RT(Windows RT 8.1, 빌드 6.3.9600)에서 clang 23.1.3으로 빌드한 `5dc9423` ARM32 실행기는 리소스 대조 프로그램의 값 `42`를 출력하고 코드 `0`으로 종료했습니다. 7-Zip 실행 시에는 표준 출력 없이 코드 `1`로 종료했고, Linux 및 Windows x64와 같은 5번 디렉터리 오류를 기록했습니다. 실기 판정은 대조 프로그램 `PASS`, 7-Zip 게스트 진입 전 `BLOCKED`였습니다.

현재 로더는 게스트의 기본 이미지 주소에서 5번 디렉터리를 검증합니다. ABSOLUTE 항목은 패딩으로 처리하고 HIGHLOW 항목은 대상 4바이트의 범위를 확인합니다. 기본 주소와의 차이가 0이므로 대상 바이트는 그대로 유지됩니다. 커밋 `cd0e082`의 Linux 및 Windows Server 2022 x64(10.0.20348.5870) 실행기는 `resource-control.exe`에서 `42`, `relocation-control.exe`에서 `43`을 출력했고, 두 번 모두 표준 오류 없이 코드 `0`으로 종료했습니다. 같은 7-Zip은 게스트 진입 전에 표준 출력 없이 코드 `1`로 종료했고, 진단은 `PE32 load: unresolved PE import: OLEAUT32.dll!#10`이었습니다. Windows 시험 스크립트의 종료 코드는 `0`이었습니다. Windows에서 직접 실행한 두 대조 프로그램은 출력 없이 각각 코드 `42`, `43`으로 종료했습니다. 네이티브 7-Zip의 압축(`a`)과 해제(`x`)도 모두 종료 코드 `0`이었고, 복원된 경로와 파일 해시가 일치했습니다. [Windows CI 결과](https://github.com/che5ya/Rift86/actions/runs/47546475860)

Surface RT(Windows RT 8.1 ARM, 빌드 6.3.9600)에서 clang 23.1.3으로 빌드한 `cd0e082` 실행기는 리소스와 재배치 대조 프로그램에서 각각 `42`, `43`을 출력했고, 두 번 모두 표준 오류 없이 코드 `0`으로 종료했습니다. 7-Zip은 게스트 진입 전 `OLEAUT32.dll!#10` 임포트에서 표준 출력 없이 코드 `1`로 종료했습니다. 실기 기록은 대조 프로그램 2건 `PASS`, 7-Zip 기동 `BLOCKED`였습니다.

브리지는 `OLEAUT32.dll!#10`을 `VariantCopy`로 연결하며 같은 함수를 이름으로도 찾습니다. 원본과 초기화된 대상의 형식이 각각 `VT_EMPTY` 또는 `VT_I4`일 때 16바이트 x86 VARIANT를 복사합니다. 커밋 `c5bb2dd`의 Linux 및 Windows Server 2022 x64(10.0.20348.5870) 실행기는 세 대조 프로그램에서 차례로 `42`, `43`, `44`를 출력했고 모두 표준 오류 없이 코드 `0`으로 종료했습니다. 같은 Windows에서 i386 대조 프로그램을 직접 실행하면 출력 없이 각각 종료 코드 `42`, `43`, `44`를 반환했습니다. 같은 7-Zip은 게스트 진입 전에 `PE32 load: unresolved PE import: OLEAUT32.dll!#4`(`SysAllocStringLen`)에서 멈췄습니다. 종료 코드는 `1`이었고 표준 출력은 비어 있었습니다. [VariantCopy 대조 프로그램](../tests/test_variant_cli.py) · [Windows 대조 결과](https://github.com/che5ya/Rift86/actions/runs/47611267721)

Surface RT(Windows RT 8.1 ARM, 빌드 6.3.9600)에서 clang 23.1.3으로 빌드한 `c5bb2dd` 실행기는 리소스, 재배치, `VariantCopy` 대조 프로그램에서 각각 `42`, `43`, `44`를 출력했습니다. 세 번 모두 표준 오류 없이 코드 `0`으로 종료했습니다. 원본 `7za.exe`는 게스트 진입 전 `OLEAUT32.dll!#4`(`SysAllocStringLen`) 임포트에서 멈췄고, 실행기는 표준 출력 없이 코드 `1`로 종료했습니다. 실기 판정은 대조 프로그램 3건 `PASS`, 7-Zip 기동 `BLOCKED`였습니다.

브리지는 `OLEAUT32.dll!#4`를 `SysAllocStringLen`으로 연결하며 이름으로도 찾습니다. 요청한 개수만큼 UTF-16 코드 단위를 게스트 메모리에 복사하므로 중간의 NUL도 보존합니다. BSTR은 4바이트 길이 필드 바로 다음 주소를 가리킵니다. 길이는 바이트 단위이며 끝에 NUL이 붙습니다. 로더는 이미지와 스택 사이에 문자열용으로 최대 64 KiB를 확보합니다. 해제된 공간은 다시 할당할 수 있으며, 이미지를 해제하면 이 영역 전체를 반환합니다. 커밋 `ab32de8`의 Linux 및 Windows Server 2022 x64(10.0.20348.5870) 실행기는 네 대조 프로그램에서 차례로 `42`, `43`, `44`, `45`를 출력했고 모두 표준 오류 없이 코드 `0`으로 종료했습니다. Windows에서 i386 대조 프로그램을 직접 실행하면 출력 없이 각각 종료 코드 `42`, `43`, `44`, `45`를 반환했습니다. 두 실행기에서 같은 7-Zip은 게스트 진입 전 `PE32 load: unresolved PE import: OLEAUT32.dll!#2`(`SysAllocString`)에서 멈췄습니다. 종료 코드는 `1`이었고 표준 출력은 비어 있었습니다. [BSTR 대조 프로그램](../tests/test_bstr_cli.py) · [Windows 대조 결과](https://github.com/che5ya/Rift86/actions/runs/47612619943)

Surface RT(Windows RT 8.1 ARM, 빌드 6.3.9600)에서 `ab32de8` 실행기는 같은 네 대조 프로그램에서 차례로 `42`, `43`, `44`, `45`를 출력했고 모두 표준 오류 없이 코드 `0`으로 종료했습니다. BSTR 대조 프로그램은 `한`, U+0000, `글`을 복사한 뒤 원본을 바꿔도 복사본의 길이(6바이트), 내용, 끝의 NUL이 유지되는지 확인했습니다. 7-Zip 25.01을 불러올 때 실행기는 게스트 진입 전 `OLEAUT32.dll!#2`(`SysAllocString`)에서 멈췄고 표준 출력 없이 코드 `1`로 종료했습니다.

브리지는 `SysAllocString`을 이름 또는 `OLEAUT32.dll!#2`로 연결합니다. 이 함수는 인수 하나를 받아 UTF-16 문자열의 첫 NUL 앞까지 복사합니다. 입력이 널 포인터면 NULL을 반환합니다. 빈 문자열의 주소를 전달하면 할당 성공 시 바이트 길이가 0인 BSTR을 반환합니다. 다섯 번째 대조 프로그램 `sysalloc-control.exe`는 두 경우와 UTF-16 코드 단위 세 개(U+0100, 한, A)로 된 문자열의 복사본이 원본과 독립적인지 확인합니다. 커밋 `09469f5`의 Linux 및 Windows Server 2022 x64(10.0.20348.5870) 실행기는 다섯 대조 프로그램에서 차례로 `42`, `43`, `44`, `45`, `46`을 출력했고 모두 표준 오류 없이 코드 `0`으로 종료했습니다. 두 실행기에서 같은 7-Zip은 게스트 진입 전 `PE32 load: unresolved PE import: OLEAUT32.dll!#6`(`SysFreeString`)에서 멈췄습니다. 종료 코드는 `1`이었고 표준 출력은 비어 있었습니다. Windows에서 i386 대조 프로그램을 직접 실행하면 출력 없이 각각 종료 코드 `42`부터 `46`까지 반환했고, 7-Zip은 압축(`a`)과 해제(`x`)에 성공했습니다. [대조 프로그램 생성 코드](../tests/test_bstr_cli.py) · [Windows 대조 결과](https://github.com/che5ya/Rift86/actions/runs/47616153574)

Surface RT(Windows RT 8.1 ARM, 빌드 6.3.9600)에서 clang 23.1.3으로 빌드한 `09469f5` 실행기는 다섯 대조 프로그램에서 차례로 `42`, `43`, `44`, `45`, `46`을 출력했습니다. 다섯 시험 모두 표준 오류 없이 종료 코드 `0`으로 통과했습니다. 원본 `7za.exe`는 게스트 진입 전 `OLEAUT32.dll!#6`(`SysFreeString`)에서 멈췄고, 실행기는 표준 출력 없이 코드 `1`로 종료했습니다.

브리지는 `SysFreeString`을 이름 또는 `OLEAUT32.dll!#6`으로 연결합니다. 여섯 번째 대조 프로그램 `sysfree-control.exe`는 먼저 NULL을 전달합니다. 이어 UTF-16 코드 단위 20,000개를 할당한 뒤 해제하고 같은 크기로 다시 할당합니다. 그동안 별도로 유지한 BSTR의 바이트 길이와 내용도 확인합니다. 두 할당의 누적 요청량은 실행기의 64 KiB BSTR 영역보다 큽니다. 커밋 `e459ec2`의 Linux 및 Windows Server 2022 x64(10.0.20348.5870) 실행기는 여섯 대조 프로그램에서 차례로 `42`부터 `47`까지 출력했고 모두 표준 오류 없이 코드 `0`으로 종료했습니다. 두 실행기에서 원본 7-Zip은 게스트 진입 전 표준 출력 없이 코드 `1`로 종료했고, 진단은 `PE32 load: unresolved PE import: OLEAUT32.dll!#7`(`SysStringLen`)이었습니다. Windows에서 i386 대조 프로그램을 직접 실행하면 출력 없이 각각 종료 코드 `42`부터 `47`까지 반환했습니다. 네이티브 7-Zip의 압축과 해제는 모두 코드 `0`으로 끝났고, 복원된 경로와 파일 해시가 원본과 일치했습니다. [SysFreeString 대조 프로그램](../tests/test_sysfree_cli.py) · [Windows 대조 결과](https://github.com/che5ya/Rift86/actions/runs/47624284516)

Surface RT(Windows RT 8.1 ARM, 빌드 6.3.9600)에서 clang 23.1.3으로 빌드한 `e459ec2` 실행기는 여섯 대조 프로그램에서 차례로 `42`부터 `47`까지 출력했습니다. 여섯 시험 모두 표준 오류 없이 종료 코드 `0`으로 통과했습니다. 원본 7-Zip 25.01은 게스트 진입 전 `OLEAUT32.dll!#7`(`SysStringLen`)에서 멈췄고, 실행기는 표준 출력 없이 코드 `1`로 종료했습니다.
