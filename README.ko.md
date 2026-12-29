<p align="center"><img src="themes/Default/mumble.png" width="160" alt="얼라이언스 로고"></p>

<h1 align="center">frtble</h1>

<p align="center">Mumble을 기반으로 만든 macOS·Windows용 얼라이언스 전용 음성 채팅 클라이언트입니다.</p>

<p align="center"><a href="README.md">中文</a> · <a href="README.en.md">English</a> · <a href="README.ja.md">日本語</a> · <a href="README.ru.md">Русский</a> · <a href="README.es.md">Español</a> · <a href="README.fr.md">Français</a> · 한국어</p>

![메인 창](screenshots/main-en.png)

frtble은 [원본 Mumble](https://github.com/mumble-voip/mumble)을 포크하여 얼라이언스의 함대 운영에 맞게 개선한 버전입니다. 일반 Mumble 서버에 그대로 접속할 수 있고, 원본 클라이언트를 쓰는 사람과도 대화할 수 있습니다.

## 설치

최신 버전은 [Releases](https://github.com/deletexiumu/frt-mumble/releases/latest)에서 내려받으세요.

| 운영체제 | 파일 | 요구 사항 |
| --- | --- | --- |
| macOS | `frtble-<버전>.dmg` | Apple 실리콘, macOS 15 이상 |
| Windows | `frtble-<버전>-x64.exe` | 64비트 Windows 10 또는 11 |

- **macOS**: dmg를 열고 frtble을 응용 프로그램 폴더로 끌어다 놓으세요. Apple 공증을 받지 않은 앱이라 처음 실행이 차단되면 시스템 설정 > 개인정보 보호 및 보안에서 "그래도 열기"를 누르세요.
- **Windows**: 설치 프로그램을 실행하세요. 상용 서명이 없으므로 SmartScreen 경고가 나오면 "추가 정보 > 실행"을 누르세요. 원본 Mumble과 별도로 설치되며 서로 덮어쓰지 않습니다.

원본 Mumble의 즐겨찾기 서버, 인증서, 설정을 그대로 이어서 씁니다. 이후 새 버전은 백그라운드에서 내려받고 frtble을 종료할 때 자동으로 설치됩니다.

## 원본 Mumble과 다른 점

### 채널과 메시지

- **내가 있는 곳이 한눈에 보입니다**: 채널 목록 위에 현재 채널과 듣고 있는 채널을 항상 표시합니다. 목록에도 표시가 붙습니다.
- **채널이 저절로 펼쳐지지 않습니다**: 처음에는 나와 관련된 채널만 펼쳐집니다. 직접 펼치거나 접은 상태는 서버별로 기억합니다.
- **자주 쓰는 채널로 한 번에 이동**: 채널을 즐겨찾기에 추가하거나, 자주 들어가고 자주 듣는 채널 중에서 고를 수 있습니다.
- **공지가 묻히지 않습니다**: 서버 공지는 로그 위에 고정됩니다. 나와 관련 없는 입장·퇴장 기록은 숨겨지며, 필요할 때 전체 로그로 바꿔 볼 수 있습니다.
- 검색 결과에서 이름이 같은 채널을 구분할 수 있습니다.

### 음성과 소음 제거

- 기본으로 RNNoise를 사용합니다. 처리 속도가 이전보다 약 4배 빠르고, 목소리까지 지우지 않도록 감쇠량을 제한합니다.
- 주변이 시끄러울 때는 DeepFilterNet3을 고를 수 있습니다.

### 실시간 번역

- 상대가 말하는 동안 번역해서 말한 사람의 이름과 함께 보여 줍니다.
- 버튼을 누른 채 말하면 다른 언어의 글과 음성으로 바꿔 줍니다.
- EVE 용어집이 들어 있습니다. Gemini, OpenAI, Grok, Qwen, 직접 운영하는 서비스를 지원하며 본인의 API 키가 필요합니다. 자세한 내용은 [실시간 번역 안내](docs/LiveTranslation.md)(영어)를 참고하세요.

### 게임 내 오버레이

- macOS에서 다시 동작합니다. 창 모드나 테두리 없는 창 모드의 게임 위에 표시됩니다.

### 수정한 버그

원본에 있는 다음 버그를 고쳤습니다.

| 운영체제 | 버그 |
| --- | --- |
| 공통 | 누군가 나가는 순간 그 사람의 음성이 도착하면 충돌할 수 있음 |
| 공통 | 연결이 끊기는 순간 오디오 스레드가 삭제된 사용자 정보를 계속 써서 충돌할 수 있음 |
| 공통 | 접어 둔 채널이 목록 스크롤 때문에 저절로 펼쳐짐 |
| 공통 | 로그 크기가 바뀌면 새 메시지를 따라가지 않음 |
| Windows | 헤드셋을 뽑았다 다시 꽂으면 재시작할 때까지 소리가 나지 않음 |
| Windows | 오버레이 제외 목록을 바꿔도 적용되지 않음 |
| macOS | 오디오 장치를 연결·분리·전환하면 충돌하거나 소리가 사라짐. 선택한 장치가 없을 때 기본 장치로 바뀌지 않음 |
| macOS | 손쉬운 사용 권한을 허용해도 재시작해야 눌러서 말하기 등 단축키가 동작함 |
| macOS | 중국어 입력기를 켠 상태로 시작하면 단축키가 키 이름 대신 코드로 표시됨 |
| macOS | 메인 창이 보조 화면에 있으면 연결 창이 다른 화면에 열려 멈춘 것처럼 보임 |
| 고해상도(HiDPI) 화면 | 오버레이 설정의 미리보기가 잘리고 위치가 어긋남 |

### 성능

2026년 12월에 측정한 값입니다. 두 버전 모두 같은 설정으로 같은 테스트 서버(채널 200개, 사용자 100명)에 접속했습니다. Mac은 Apple M4 Pro, Windows는 Ryzen 9 9955HX3D와 Windows 11입니다.

| 항목 | Mac 개선 전 | Mac 개선 후 | Windows 개선 전 | Windows 개선 후 |
| --- | --- | --- | --- | --- |
| 접속 중이고 말하지 않을 때의 CPU(코어 1개 기준) | 22% | 1.2% | 4.9% | 0.2% |
| 메모리 | 69 MB | 73 MB | 45 MB | 51 MB |
| 시작 시간 | 1.6 s | 1.2 s | 1.0 s | 1.0 s |
| RNNoise 한 프레임 처리(10ms 음성) | 470 µs | 107 µs | 354 µs | 78 µs |

### 업데이트

- 업데이트를 자동으로 확인하고 설치합니다. 업데이트 파일은 서명으로 검증합니다. 설정 > 네트워크에서 끌 수 있습니다.

### 제거한 기능

- macOS와 Windows 클라이언트만 남겼습니다. 서버나 Linux 버전은 [원본 Mumble](https://github.com/mumble-voip/mumble)을 사용하세요.
- Speex 소음 제거를 없앴습니다. 기존 설정은 자동으로 RNNoise로 바뀝니다.

## 소스에서 빌드하기

[빌드 안내](docs/dev/build-instructions/README.md)와 [업데이트와 릴리스](docs/dev/updates.md)(영어)를 참고하세요.

## 출처와 라이선스

frtble은 [Mumble](https://www.mumble.info/) 1.7을 기반으로 합니다. [Mumble에 기여한 모든 분](https://github.com/mumble-voip/mumble/graphs/contributors)께 감사드립니다.

원본과 같은 BSD 라이선스로 배포합니다. 저작권은 The Mumble Developers와 각 기여자에게 있으며 전문은 [LICENSE](LICENSE)에서 볼 수 있습니다. 얼라이언스 로고는 이 라이선스의 적용 대상이 아닙니다.
