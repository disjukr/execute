# 풀무 실행 경로 검증표

[로드맵](ROADMAP.md)의 각 항목을 구현 위치와 회귀 검사에 연결한다. 수치와 비교 조건은 [실험 기록](PROGRESS.md)에 남긴다. 아래 표는 확인한 사례와 추가 검증이 필요한 차이를 구분한다.

이관 전 기준은 kwemu ABI 10(`81da182`), Execute의 패치 41개와 Zig 풀무, [이전 MoonBit 실행기](reference/interpreter)다. 패치 설명과 Zig 구현은 이관 전 커밋에서 `git show 9a26bdb0:lib/kwemu/README.md`와 `git show 9a26bdb0:lib/pulmu/README.md`로 확인할 수 있다. 원본에 흡수된 패치는 원본 표에 번호를 적었다. 현재 빌드는 `vendor/unkernel`의 Vulkan 구현을 사용한다.

[안정화 결과](STABILITY.md)는 `108d6476`에서 시작한 재현 사례, 수정 후 전체 검사와 A01 반복 주행을 기록한다. 기본 Windows 빌드의 제외 항목과 네이티브 x87 대조의 허용 범위도 구분했다.

## 검사 위치

본문의 검사명은 해당 파일에서 검색할 수 있는 이름 또는 일부 문자열이다.

- [Tier 0](../lib/tests/pulmu-engine.mjs)의 `a ready PE32 branch`와 `PE32 resumes pending`은 JIT 대기·취소, 짧은 예산, 분기 목적지 읽기와 CALL의 스택 쓰기 오류를 검사한다. 원래 진입점과 중간 PC에서 같은 관측 이력을 읽고, 실제로 완료한 분기만 남는지 확인한다.
- [프로세스의 실제 매핑](../lib/tests/guest-memory.mjs)의 `checkLiveTranslations`는 네 티어에서 PE32의 단독·공유 경로와 AMD64 공유 경로를 실행한다. RX 읽기와 쓰기 거부, 4 GiB 간격의 주소 충돌, 해제와 재할당, RWX 쓰기, 두 페이지에 걸친 명령 인출과 데이터 접근을 확인한다. `raceCodePage`는 다른 워커가 명령 뒷부분의 실행 권한을 바꾸거나 바이트를 교체하는 동안 기존 실행 구간과 다음 구간에서 각각 어떤 결과가 나오는지 확인한다.
- [컴파일 워커](../lib/tests/pulmu-workers.mjs)의 `the compiler delivers code`, `cache writes`, `profile shutdown`, `profiles and delivered code`, `an unavailable disk cache`는 코드 전달과 저장 완료 순서, 중복 통지, 워커 오류, 진행 중이거나 예약된 프로필 저장과 공통 종료 시간 제한을 검사한다. [브라우저](../lib/tests/pulmu-browser-fixtures.mjs)에서는 같은 진입점과 페이지의 코드를 디스크에서 복원해 실제로 명령을 완료해야 한다. `slower` 판정이 있으면 일시적으로 복원을 막는지 확인하고 임시 프로필에서 그 판정만 만료시킨 뒤 다시 실행한다.
- [x87](../lib/tests/pulmu-x87.mjs)의 `C1 across EFLAGS`, `underflow after precision`, `missing operands`, `x87 split store permissions`, `FWAIT retry`와 명령별 경계값 검사는 두 ISA의 참조 실행기와 네 티어에 같은 입력을 준다. `trigonometric reduction`과 [저장값 검사](../lib/tests/pulmu-moonbit.mjs)의 `x87 sine, cosine and tangent`는 큰 각도와 축 근처에서 x87로 저장한 binary64 값을 대조한다.
- [승급 검사](../lib/tests/pulmu-moonbit.mjs)는 `pathAnalysisClock`으로 분석 비용을 제어한다. `a private worker`, `expensive foreground analysis`, `adaptive links drop spent jobs`는 컴파일이 끝날 때까지 게스트가 처리한 작업량과 경로·호출을 분석한 비용을 각각 바꿔 본다. 두 조건이 허용할 때만 설치해야 하고 기각해도 레지스터와 저장 결과가 같아야 한다.

- [공통 실행 모듈](../lib/tests/pulmu-engine.mjs)에서 디코딩과 예산, 캐시, 분기 및 소유권을 검사한다.
- [컴파일러와 JIT](../lib/tests/pulmu-moonbit.mjs)에서 같은 CPU 프레임으로 실행 전후를 대조한다. [별도 명령·블록 생성기](../lib/tests/pulmu-differential.mjs)와 [워커 검사](../lib/tests/pulmu-workers.mjs)도 사용한다.
- [SSE](../lib/tests/pulmu-sse.mjs)와 [BCD](../lib/tests/pulmu-decimal.mjs)도 하드웨어에서 얻은 기대값을 사용한다. [PE 체크포인트](../lib/tests/pulmu-checkpoints.mjs)는 참조 인터프리터와 공유하는 오류를 잡는다.
- [DLL 팩 대조](../lib/tests/pulmu-dll-differential.mjs)는 배포 모듈의 각 진입점에서 짧은 예산과 긴 예산으로 Tier 0과 Tier 3을 참조 실행기와 비교한다.
- [호출 경계 비교](../dev/bench-pulmu-boundaries.mjs)는 로컬 Zig로 PE32·AMD64 게스트와 독립 DLL을 빌드한다. `node dev/bench-pulmu-boundaries.mjs --runtime <빌드 경로> --calls 120000 --rounds 18 --out <결과 파일>`로 같은 함수 본문을 직접 호출하거나 포인터와 실제 IAT를 통해 호출한다. 두 번 예열한 뒤 각 쌍의 순서를 뒤집는다. 출력의 `ns`는 호출당 시간 중앙값, `delta`는 같은 회차에 `from` 조건을 뺀 차이의 중앙값이다. 짧은 서비스는 프로세스 ID·힙 핸들 조회와 인자 세 개를 쓰는 힙 크기 조회로 구분한다. 이 차이에는 서비스의 실제 처리도 포함된다.
- `--trace`는 서비스와 CPU의 경과 시간을 별도 실행에서 확인하는 용도다. `counters` 각 행은 `fields` 순서로 한 구간의 합계를 담는다. 같은 실행 중 구간 경계를 표시하는 콘솔 출력 1회와 분기 비용을 포함한다. `amd64LeafCalls`는 확인된 내장 진입 횟수이고 `fastReturns`에는 출력 함수의 복귀도 포함될 수 있다. 워커 RPC와 게임 시각은 이 도구의 측정 범위 밖이다.
- `node dev/bench-pulmu-boundaries.mjs --runtime <빌드 경로> --verify`는 고정 시계로 게스트 호출과 서비스의 대응을 검사한다. 표시용 출력 비용을 제외하고 서비스당 한 틱이 집계되어야 한다. 32비트의 프로세스 ID·힙 핸들·힙 크기 조회와 64비트의 힙 크기 조회에서 실행기 호출 수가 5만 명령 단위의 실행 예산과 맞는지 함께 확인한다. `--verify`로 얻은 수치는 시간 비교에서 제외한다.
- [x87 하드웨어 대조](../lib/tests/pulmu-x87.mjs)는 두 ISA의 참조 실행기와 Tier 0~3을 별도로 검사한다.
- `x87 compare status before copying and popping`은 FCOM·FCOMP·FCOMPP 뒤에 `FNSTSW AX`와 `FSTP ST(i)`가 이어지는 768개 입력을 각 실행기와 ISA에서 검사한다. 실제 CPU의 첫 FNSAVE에서 AX 기대값을 얻고, 그 상태를 복원해 FSTP 이후의 태그·TOP·상태와 pop한 슬롯을 포함한 80비트 셀 여덟 개를 고정했다. `PULMU_X87_ORACLE`을 지정하면 입력별로 대조한다.
- `x87 power results and hardware stores`는 두 ISA의 FYL2X·FYL2XP1·F2XM1에서 참조와 Tier 0~3의 80비트 결과, pop한 셀과 상태를 매번 정확히 대조한다. [네이티브 프로그램](../lib/tests/fixtures/x87-native.c)을 다시 빌드해 `PULMU_X87_ORACLE`로 지정하면 중간 결과에서 가수의 최하위 단위 한 칸과 C1만 차이를 허용한다. 이 허용 범위는 실제 CPU의 초월 함수와 비교할 때에만 적용한다. 뒤따르는 FSTP의 단정도 저장값, 태그, TOP과 상태는 실제 CPU 및 고정 기대값과 완전히 일치해야 한다.
- `SSE and both VEX widths`는 SSE와 VEX.128·256을 섞은 두 JIT의 결과를 명령마다 대조한다. 두 ISA에서 MXCSR, YMM 상위 절반, 각 제수 레인의 예외 PC를 확인한다. `scalar SSE sequences`는 단정밀도·배정밀도에서 직전 결과 읽기, 쓰기 전 읽기, 같은 레지스터에 연속 쓰기와 부분 예산을 검사한다.
- [내장 함수와 서비스](../lib/tests/pulmu-leaves.mjs), [브라우저 프로세스](../lib/tests/pulmu-browser-fixtures.mjs)는 패키지에서 실제 진입과 개수, 무효화를 확인한다.
- [게임 구간 재생](bench/replay.mjs)의 `--checkpoints`로 짧은 예산과 분기 전후, 외부 쓰기 경계에서 네 티어와 참조 실행기의 128개 슬롯과 전체 페이지를 대조한다. [회귀 검사](../lib/tests/pulmu-replay.mjs)는 분할 접근과 예외, 혼합 티어, 재개 지점에 따른 AOT 구성도 확인한다.
- [공통 경로](tier2/trace/hot_path.mbt)는 `Tier 2 follows either`, `a frequent prefix`, `prices individual nested callees`, `stable Tier 1 transfers`로 검사한다. 두 ISA에서 조건 분기의 양쪽 경로, 중첩 호출별 비용과 복귀 주소 변경, 연산 도중의 예외, 예산이 정확히 소진되는 마지막 분기를 비교한다.
- `two busy arms`와 `a split callee`는 명령 수가 다른 양쪽 분기로 같은 루프에 복귀할 때 블록마다 예산을 검사한다. 한쪽만 실행한 뒤 되돌아가거나 저장 직전 오류가 나도 참조 실행기와 같은 프레임과 메모리를 남겨야 한다. 호출 지점 외에 스택에 실제로 기록한 복귀 주소도 바꾼다. `a second cycle`은 내부에서 한 번 더 도는 반복과 인덱스로 지정한 주소의 저장 횟수를 대조한다.
- `installing a private path`와 `short slice tails`는 설치가 늦어지면 잔여 횟수에 따라 같은 제안을 기각하는지, 짧은 예산만 받은 구간이 이후의 시간 비교에 필요한 기회를 소모하지 않는지 검사한다.
- `a losing private pair`는 손실이 반복돼 원래 진입점으로 돌아간 다음의 분기 방향을 바꾼다. 같은 전이에 대한 중복 요청은 없어야 한다. 새 목적지에서 다시 손해를 본 뒤에는 어느 쪽도 재승급하지 않는다.
- [기록한 경로 선택](bench/hot-path.mjs)은 `node dev/replay-pulmu.mjs --runtime DIR --hot-path --checkpoints --memory exclusive --rounds 0 SEGMENTS`와 `--memory shared`로 검사한다. 기록된 불변 페이지마다 Tier 1 본문을 준비하고 한 번 실행해 완료된 블록의 방문·분기 수와 연속 RET의 실제 목적지를 읽는다. 주소 기록과 외부 진입 수로 페이지 사이의 전이 후보를 정한다. 기록에 서비스 응답이 있으면 응답 양쪽 모두 경로가 있는 경우만 고른다. 각 경로의 호출과 x87 수는 선택한 코드에만 해당한다. `--loop-repeats`로 완전한 순환의 실행 시간을 비교할 때는 준비·컴파일 비용을 별도로 보고한다.
- [연속 복귀와 경로 이탈](../lib/tests/pulmu-moonbit.mjs)은 두 ISA에서 첫 번째 또는 두 번째 RET의 주소가 달라지거나 스택에 접근할 수 없는 상황을 대조한다. 내부 반복은 처음 들어온 부분을 한 번만 실행해야 한다. [워커 검사](../lib/tests/pulmu-workers.mjs)는 복귀를 관측하는 Tier 1 본문과 일반 본문의 캐시, 반환 목적지가 다른 Tier 2 요청을 구분한다.
- `a third measured owner`는 세 Tier 1 본문을 넘나드는 루프의 단일 진입점과 실제 복귀 주소를 확인한다. 컴파일을 기다리는 사이 새로 빌린 페이지만 해제해도 승급이 취소되고 정확한 주소에서 중단돼야 한다. `path demand expands`로 후보 탐색 한도와 순환·저빈도 처리도 검사한다.
- `another private path`는 승급한 진입점에 남은 Tier 1 관측을 빌려 네 페이지를 연결한다. 예전 RET 목적지와 현재 주소가 다를 때 정확히 한 번씩 저장하고, 대기 중 빌린 진입점의 매핑을 해제하면 해당 결과를 설치하지 않아야 한다.
- `private x87 joins`, `private x87 rotations`, `private x87 exits`는 i386·AMD64에서 정밀도·제어 워드가 다른 분기, 저장 뒤 다음 접근의 실패와 80비트 저장을 짧은 명령 예산마다 참조 실행기와 비교한다. TOP의 여덟 위치, 빈 셀 사이의 태그, 환경 저장과 복원, pop 뒤 남은 가수·지수와 메모리 변경을 포함한다.
- `a private prefix keeps`는 더 큰 루프가 성립하지 않을 때 두 본문 밖의 경계까지 실행한 상태를 확인한다. 같은 가중치라도 원래 본문에 속한 진입점이 다르면 작업을 구분한다. 다른 진입점을 거치지 않는 내부 순환에는 전이를 제거한 이득을 부여하지 않는다.
- `--loop-repeats` 결과의 `loopWindow.timings`에서 양쪽 `jobsDuringTiming`이 모두 0인 쌍만 실행 시간 비교에 사용한다. 같은 기록의 여러 구간은 SHA-256과 구간 순번으로 대응시킨다. 실제 앱 비교에는 준비와 컴파일 도중의 실행도 포함한다.
- 두 게임의 `worker`·`loop`·`paths` 정책은 같은 자산을 사용한다. 상세 추적 실행은 [본문별 실행 시간](../dev/pulmu-body-times.mjs)을 `pulmu-drive-costs.json` 또는 `pulmu-start-costs.json`과 `pulmu-board-costs.json`에 저장한다. 표본 수와 보정한 시간을 스레드·티어별로 비교한다. 프레임 시간과 FPS 실측에는 추적을 끈다.
- [호출 루프](tier2/trace/call_loop.mbt)의 두 경로와 복귀 주소는 `PE32 call loop`, `sampled Tier 2 call loop`, `published call loop`로 확인한다. 같은 함수를 두 번 호출할 때의 각 복귀 주소, 다른 경로로 덮어쓴 복귀 주소, 경로별로 다른 ESP, 예외 직전의 플래그와 x87 물리 레지스터를 포함한다. [스택 비교 검사](compiler/backend/wasm/encoding_wbtest.mbt)는 정확한 범위와 읽기 명령이 일치할 때만 플래그 계산을 건너뛰는지 확인한다.
- `a call loop waits`는 중첩 호출의 목적지나 복귀 지점이 아직 Tier 1에 없으면 승급을 미루는지 확인한다. 일반 경로 선택기가 먼저 같은 진입점을 차지해서도 안 된다. `a recorded loop can name`은 프로필에 목적지가 있고 해당 페이지를 방문하지 않은 경우에 기록된 코드만 사용하는지 확인한다.
- [기록한 호출 루프 재생](bench/call-loop.mjs)에 `--checkpoints`를 지정하면 두 본문 구성에서 같은 진입 상태를 복원해 가장 짧고 긴 순환의 모든 명령 예산을 검사한다. `loop budget checks`는 진입 시점과 순환 도중에 외부 쓰기가 있는 경우도 확인한다.
- `--loop-repeats N`은 외부 쓰기를 건너지 않는 온전한 순환만 이어서 실행한다. `recorded PE32 entries`와 `loop budget checks`는 첫 진입과 재개 위치, 명령 수와 실행 횟수를 검증한다. 매번 상태를 초기화하고 실행 시간만 잰 뒤 모든 프레임 슬롯과 페이지를 대조한다.
- [후보 경합](tier2/promotion/candidates.mjs)은 `a growing handoff`와 `newly observed successors`에서 두 ISA의 제출·설치 순서, 먼저 실행된 본문, 늦거나 비싼 결과와 페이지 변경을 검사한다. `path candidates`는 보관 개수와 확장 횟수, 추가 이익 계산을 검사한다. 첫 설치와 교체 후에 Tier 2 명령 수, 레지스터와 저장 후 메모리를 별도로 비교한다.
- `--loop-profile FILE --call-loop HEAD,SITE --early-body ID`는 같은 스레드의 이전 Tier 1 `bodyId`를 사용한다. 두 기존 본문을 유지하고 이전 경계로 생성한 일반 경로를 복귀 PC에 설치한 `early`와, 큰 루프도 함께 설치한 `overlap`을 각각 확인한다. 이전 경계로 후보를 만들지 못한 구간은 제외한다. 이 비교로 후보 자체의 비용을 확인하고, 실제 설치 순서·지연과 회수는 별도 실행에서 확인한다.
- `--compare-tier2 DIR`을 `--hot-path`나 `--call-loop`와 함께 쓰면 두 빌드가 같은 코드와 분기 기록으로 준비한 Tier 2 본문을 한 실행 환경에서 비교한다. 진입점, 블록 구성과 주 전이가 달라지면 비교를 중단한다. `--loop-repeats N`은 두 본문만 순서를 바꿔 실행하고 참조·일반 티어와 짧은 예산 대조는 유지한다. `parts[].comparison`의 생성 시간은 준비 중 한 번의 측정치다. 설치 시간은 `regions[].pathInstallMs`로 별도 기록하고 실제 앱에서 시작과 주행을 다시 비교한다.
- `--fold-region`은 비교 대상에만 영역 단위의 정수식 재사용과 조건부 상수 전파를 적용한다. `--compare-tier2`를 생략하면 같은 컴파일러로 대조한다. `--hot-path`나 `--call-loop` 중 하나가 필요하다. `parts[].comparison`의 `regionExpressions`, `regionDeadNodes`, `regionBranches`는 각각 재사용한 식, 줄어든 IR 노드와 상수로 확정한 분기 수다. 게임 실행과 일반 재생의 기본값에는 적용하지 않는다.
- `--prune-stores`는 같은 방식으로 단독 스택의 x87 저장 생략만 비교한다. `--fold-region`과 함께 사용하면 결합한 결과를 비교한다. `deadStores`는 생략할 수 있는 정적 저장 위치 수다. 실제 실행 횟수는 단독 접근 조건과 페이지 확인 결과에 따라 달라진다.
- [A01 비교](../dev/compare-trackmania.mjs)의 `--check-reference`는 게임 시각·속도·거리를 161시점에서 대조한다. 카메라 검사는 시간을 재는 실행과 분리한다. [주행 도구](../dev/graphics-targets.mjs)에 `--tm-views`를 지정하고 `--check-reference`의 `views` 결과가 실제로 존재하는지 확인한다. 두 빌드의 기록은 `--compare-views`로도 비교한다. 시점마다 16워드, 총 2,576워드가 같아야 한다. 화면 수치와 카메라만으로 차량 물리 상태 전체를 증명할 수 없다.
- `node dev/compare-trackmania.mjs --policies REPORT...`에는 같은 빌드의 `tm.json` 18개를 실제 실행 순서대로 준다. A는 `worker`로 비동기 Tier 1, B는 `loop`로 호출 루프, C는 `paths`로 범용 승급을 허용한다. `ABC BCA CAB CBA ACB BAC` 여섯 라운드를 한 묶음으로 반복한다. 각 정책에서 설치가 한 번도 없던 주행도 포함한다. 추적을 켠 보고서, 중복된 관측, 다른 빌드와 속도·거리 기준이 달라진 입력은 거부한다. `pairs`의 `rates`는 게임 시간과 실제 시간의 비율이다. 40ms 고정 간격에서는 25를 곱해 FPS로 환산한다. `fpsPercent`, `wins`, `byOrder`에서 같은 라운드의 증감률, 개선 횟수와 두 실행 순서를 확인한다.
- `node dev/compare-trackmania.mjs --builds 3 REPORT...`에는 같은 CPU 정책의 세 빌드를 위 여섯 순서로 실행한 보고서를 준다. 네 빌드는 `--builds 4`와 `ABDC BCAD CDBA DACB`를 사용한다. 예를 들어 A는 기준, B는 그래픽, C는 오디오, D는 두 가지 변경을 함께 포함한다. 첫 라운드의 해시로 각 빌드를 식별하고 이후에도 같은 순서 규칙과 HUD 기준을 적용한다. 세 빌드에서 A → B와 B → C가 한 가지씩 바뀌었다면 A → C는 두 변경의 결합 효과다.
- [헬테이커](../dev/helltaker-frames.mjs)의 `boardMs`, `leftMs`, `downMs`는 해당 타일을 확인한 화면 시각이다. `leftInputMs`, `leftReleaseMs`와 `leftNextFrameMs`는 브라우저가 키를 받은 시각과 뗀 시각, 누른 뒤 첫 비트맵 시각으로 같은 시계를 쓴다. 아래쪽 이동은 `down` 접두사를 쓴다. `Ms`를 `Frame`으로 바꾸면 입력·해제·확인 당시의 누적 화면 수를 볼 수 있다. 키를 보낸 다음 위치를 검사하기 전까지 대기하는 화면이 있다. 첫 비트맵과 위치 확인 시각만으로 이동이 처음 반영된 화면을 특정할 수 없다.

- `a worker can reuse baseline groups`와 `changing one instruction`은 [워커가 보관하는 원본 블록](tier1/baseline/reuse.mbt)에서 같은 범위의 명령과 인자를 가져오고, 바이트·다음 페이지 접두부·실행 모드·분기·블록 경계가 달라진 부분을 재분석하는지 검사한다. [범위 검증](compiler/ir/image.mbt)과 [승급 프로필](tier2/promotion/profile.mjs)은 코드와 관측값의 수명을 구분한다.
- [컴파일 워커 검사](../lib/tests/pulmu-workers.mjs)에서 `compiler inputs require`는 확인된 코드 창, 누락과 재전송을, `baseline subscribers share`는 서로 다른 구독자의 시작점과 ABI를 검사한다. `busy compilers`는 준비 통지를 기다리지 않는 워커의 수명, `guest pressure`와 `a compiler cap`은 스레드 생성·종료와 동시성 제한을 다룬다.
- [실제 게임 비교](../dev/bench-cpu.mjs)에서는 같은 초기 프로필로 순서를 바꾼다. 별도 추적에서 워커별 대기와 전송, CPU별로 설치한 본문과 최초 완료한 명령을 확인한다. 대기·컴파일 비용에는 동시 작업이 포함되며 설치 후 사용하지 않은 바이트는 본문마다 한 번만 센다.

## 같은 계산의 순환당 시간

[순환 비교](../dev/bench-pulmu-cycle.mjs)는 한 구간의 전체 PC 기록을 먼저 참조 실행기로 확인한다. 다음은 로컬 입력을 사용한 예다. 게임 빌드가 바뀌면 기록에서 해당 주소와 순환 길이를 다시 찾는다.

```sh
node dev/bench-pulmu-cycle.mjs --runtime DIR --loop-profile TRACE --call-loop 0x9cc130,0x9cec2b --lengths 58,79 --calculation plane --rounds 0 --limit 1 A01.json
node dev/bench-pulmu-cycle.mjs --runtime DIR --lengths 7 --calculation scan SCAN.json
node dev/bench-pulmu-cycle.mjs --runtime DIR --page-loop 0xec4c50 --lengths 155 --calculation stereo STEREO.json
```

- `--limit 1`은 각 순환의 끝에서 스택의 비활성 셀까지 포함한 전체 프레임과 모든 페이지를 확인한다. 지정을 생략하면 같은 진입점까지의 연속 순환을 최대 128개씩 묶는다. 진행 중 외부 쓰기는 허용하지 않는다. 계산의 가정이나 메모리 검증이 실패하면 중단한다.
- `--rounds 42 --warmup 768 --repeats 256`으로 준비된 호출과 실제 디스패처를 교대해 비교한다. `timings[].ns`는 유용한 순환 하나당 시간이다. `audit`은 시간 측정 후 별도 실행에서 집계한 처리 티어와 완료 명령 수다. `--save-wasm NEW_DIR`은 진단용 모듈을 새 디렉터리에 쓴다. 기록과 생성한 코드는 로컬에만 둔다.
- `--slots`는 [프레임 접근 검사](bench/slots.mjs)를 추가한다. 원본 모듈에서 시간을 잰 다음 `pulmu:layout`을 복사한 계수용 모듈을 따로 실행한다. `audit`의 호출 수·처리 티어·완료량·미스·예산·복구·정적 입출력 수와 결과가 모두 같아야 한다. `slots`의 `reads`와 `writes`는 슬롯별 동적 횟수다. `--limit 1`과 연속 실행을 나누고 T1·통상 T2·고정 본문과 `--compare-runtime`의 같은 세 조건을 비교한다.
- [독립 계산](bench/calculation.mjs)은 참조 결과를 생성 코드에 넣지 않는다. 모든 입력의 주소 범위를 검증하고 같은 값과 분기, 동일한 메모리 결과를 요구한다. 정상 경로에 한정하므로 이 실행 속도를 제품에서 보장할 수 있는 상한으로 사용하지 않는다.
- 선택적으로 `zig cc -std=c11 -O3 -ffp-contract=off -fno-fast-math pulmu/bench/calculation.c -o build/cycle.exe`로 로컬 네이티브 대조군을 만들고 `--native build/cycle.exe`를 지정한다. little-endian x64에서 직접 빌드한 실행 파일만 사용한다. 같은 입력과 기대 상태를 별도 프로세스에 전달한다. `native.ns`는 입력 전달·복원과 결과 비교를 제외한 시간이다.

### 준비된 JIT와 직접 작성한 Wasm의 격차

`--calculation plane|triangle|vector|sweep|scan|stereo`는 검증한 [계산 구현](bench/calculation.mjs)을 대조군과 같은 라운드에 넣는다. `--compare-runtime`을 함께 주면 같은 실행 모듈을 가진 두 컴파일러를 한 번에 비교한다. `--loop-profile`은 원래 추적의 `entries` 또는 [재생 보고서](../dev/replay-pulmu.mjs)에 저장된 `callLoop` 순서를 받는다. 같은 공개 PC 집합도 정렬 순서가 다르면 다른 모듈이 생성될 수 있다.

```sh
node dev/bench-pulmu-cycle.mjs --runtime BEFORE --compare-runtime AFTER --loop-profile PROFILE --call-loop 0x9cc130,0x9cec2b --lengths 58,79 --calculation plane --memory exclusive --rounds 52 --warmup 768 --repeats 192 --out plane.json A01.json
node dev/bench-pulmu-cycle.mjs --runtime BEFORE --compare-runtime AFTER --loop-profile PROFILE --call-loop 0x9cc130,0x9cec2b --lengths 58,117,340,341,346,347,352,353 --calculation triangle --memory exclusive --rounds 52 --warmup 768 --repeats 192 --out triangle.json A01-020.json
node dev/bench-pulmu-cycle.mjs --runtime BEFORE --compare-runtime AFTER --lengths 7 --calculation scan --memory shared --rounds 52 --warmup 768 --repeats 192 --out scan.json SCAN.json
node dev/bench-pulmu-cycle.mjs --runtime BEFORE --compare-runtime AFTER --page-loop 0xec4c50 --lengths 155 --calculation stereo --memory exclusive --rounds 52 --warmup 768 --repeats 192 --out stereo.json STEREO.json
```

- [집계 코드](bench/gap.mjs)는 `timings[].ns`에서 같은 번호의 라운드를 짝짓는다. `gap.directNs`는 직접 구현, `gap.baseline`과 `gap.candidate` 아래의 `tier1`·`tier2`·`fixed`는 각 조건에서 잰 준비 본문, 디스패처 포함, 본문/직접 배율, 본문−직접 ns, 디스패처 포함−본문 ns의 중앙값과 MAD를 담는다. `gap.change`는 후보−대조군의 쌍별 변화와 단축 횟수다. 음수 경계 비용도 그대로 표시한다. 서로 다른 인스턴스와 V8 최적화·시계 변동이 함께 들어간 추정치다.
- 13조건이면 26라운드마다 첫 순서를 한 칸씩 회전한 순방향과 역방향이 모두 한 번씩 나온다. `gap.clock`은 같은 인자 수의 빈 Wasm 호출과 시계 비용을 별도로 측정한다. `perTripNs`는 호출 묶음 수/순환 수를 곱한 값이다. 이를 빼서 비율을 보정하지 않는다. `--limit 1`과 연속 순환, 단독·공유 메모리를 각각 비교한다. 컴파일·설치·첫 호출·입력 복원·결과 검사는 준비 본문 측정에서 제외한다.
- `inputSha256`, `groupsSha256`, 컴파일러와 각 본문·직접 Wasm의 `sha256`으로 입력·코드 일치 여부를 확인한다. `audit`은 실제 처리한 티어·호출 수·완료량을 확인한다. 직접 계산이 없거나 비용 분해 중이면 `gap`을 만들지 않는다. `--rounds 0`이면 직접 구현의 이름과 해시만 남긴다. 직접 구현은 검증한 정상 입력에서만 게스트의 결과와 일치한다. 사전 확인한 매핑·권한·정밀도, 동시 접근 조정, 도중 중단·예외·무효화와 복구 비용의 차이를 개별 실험에 기록한다.
- `--fixed-lengths`는 호출 루프의 고정 Tier 2를 구성할 때만 쓰는 순환 길이다. 020에서 `--lengths 117 --fixed-lengths 58,117,340,341,346,347,352,353`으로 전체 그래프를 유지한 채 거리 상한 분기만 잰다. 선택한 길이는 모두 외부 입력 없이 완료한 실제 순환이어야 하며 측정 범위를 포함해야 한다. 전체와 부분에서 고정 코드 해시가 같은지 대조한다. `--fixed-lengths`를 생략하면 측정할 순환만으로 고정 그래프를 만든다.

### A01에서 호출까지 포함한 상자 순회

- `--calculation sweep --lengths 52,53,73,74,94,95,115,116,140,141,159,160`으로 [직접 작성한 순회](bench/sweep.wat)와 [상자 판정](bench/vector.wat)을 함께 검사한다. 별도 루프 지정 없이 해당 녹화의 준비된 Tier 1에서 순환을 찾는다. 직전 반환 결과로 한 노드를 전진하거나 하위 트리를 건너뛰고, 배열 길이·종류를 읽어 다음 상자를 고른다. 위치와 이동 벡터의 주소를 밀어 넣고 CALL, 판정, `RET 8`까지 마친다. 인덱스 종료, 다른 종류의 물체, 중첩 호출과 외부 응답이 있는 순환에는 이 기준을 사용하지 않는다.
- 각 입력을 한 순환씩 실행해 두 갈래의 길이와 실제 반환값을 대조하고, 같은 구간을 묶어서도 프레임·비활성 x87 셀·전체 페이지·완료량을 검사한다. 묶음 안에서 덮인 저장까지 확인하려면 `--limit 1 --check-cuts`로 각 명령에서 이탈하고 재개한 결과를 비교한다. [테스트](../lib/tests/pulmu-replay.mjs)의 `vector call control`은 이전 적중과 실패, 인자와 복귀 주소의 실제 쓰기, 중간 분기와 메모리 겹침 거부를 포함한다. `pruning a weighted loop`는 고정 경로에서 제거한 진입점의 양쪽에 있는 조건 분기와 관측 횟수의 대응을 검사한다.

```sh
node dev/bench-pulmu-cycle.mjs --runtime DIR --lengths 52,53,73,74,94,95,115,116,140,141,159,160 --calculation sweep --memory exclusive --check-cuts --limit 1 --rounds 0 --warmup 0 --out sweep.json A01-022.json
```

### 고정된 x87 셀과 정밀 복구

- `--frame-cells`를 `--call-loop` 재생에 추가하면 같은 빌드 안에서 비교 대상의 비공개 Tier 2 영역에만 셀 고정을 요청한다. 비교 전후의 Tier 1 해시, 범용·경로 고정 Tier 2 해시와 진입 횟수를 함께 확인한다. 기본 승급 경로에서는 셀 고정을 요청하지 않는다.
- `--defer-tags`는 새로 push한 값만 읽는 경로에서 셀을 고정하고 FTW를 이탈까지 유지한다. `--frame-cells --defer-tags`를 함께 주면 기준 쪽도 셀 위치를 고정하므로 FTW 처리만 비교할 수 있다. `--float-arms`와 함께 쓸 경우 두 본문에 같은 호출자와 두 반환 경로를 넣는다. 게임 비교에서는 워커의 `createPulmuOptimizer`에 `{frameCells:"transient"}`를 준다.
- [스택 소유 검사](compiler/optimize/region_x87.mbt)의 `owns_top`은 최종 상태와 부분 저장 경계마다 깊이 0~7의 연속된 새 셀을 요구한다. 입력 태그에 대한 push의 빈자리 검사는 그대로 둔다. 스택이 균형을 되찾으면 물리 태그가 처음과 일치한다. 이탈 시 남은 셀에 한해 80비트 이미지를 먼저 배치하고 정규수와 두 부호의 0을 구분해 태그를 복구한다. TOP과 예외 플래그는 명령 순서에 따라 갱신한다.
- `temporary x87 cells`는 TOP 전체와 두 주소 폭에서 단독 FNSTSW와 FCOMP 직후의 FNSTSW AX, 이후 pop의 관측 순서를 구분한다. `--limit 1 --check-cuts --rounds 0 --warmup 0`으로 [순회](#a01에서-호출까지-포함한-상자-순회), 리프와 삼각형의 각 명령 예산을 참조 실행기와 대조한다. 실제 측정에서는 `--check-cuts`와 `--slots`를 끈다.
- [상대 TOP 분석](compiler/optimize/region_x87.mbt)은 독립 진입점에서의 회전량을 0으로 두고, 내부 호출·검증한 복귀·합류·역방향 간선에서 8을 법으로 한 회전량이 모두 일치하는지 확인한다. 정적 상대 위치만 결정하므로 진입 시점의 실제 TOP은 임의의 값이다. 스택 원본을 관찰하는 명령, 지원하지 않는 x87 식, 높이가 다른 합류와 x87 단일 블록 자기 순환은 기존 생성 경로를 쓴다.
- [셀 복구](compiler/backend/wasm/region_cells.mbt)는 활성·비활성 셀의 80비트 이미지, 지연한 단정도 값과 배정도 값, 진입 위치에서 벗어난 회전량을 다룬다. 입력 위치로 복귀한 경우 변경된 셀만 내보낸다. 중간 종료에서 회전이 남았으면 덮어쓰기 전에 모든 원본을 확보한다. TOP과 태그, 저장의 커밋 순서와 수치 가드는 그대로 검사한다.
- `moon -C pulmu test --target wasm`과 `wasm-gc`, `native`의 [분석 반례](compiler/optimize/region_x87_wbtest.mbt), [생성 코드 검사](../lib/tests/pulmu-moonbit.mjs)의 `private x87`, `pending x87 word`를 실행한다. 12명령 식 경계, 독립 로드, 서로 다른 빈 셀의 비트, 0이 아닌 TOP, 음의 0, 배정도와 단정도의 교대, 저장 직후의 실패와 중간 예산을 참조 실행기에 대조한다.
- [순환당 시간](#준비된-jit와-직접-작성한-wasm의-격차)의 평면 입력에서 `--slots --rounds 0 --warmup 0`으로 측정 코드와 분리해 프레임 접근을 센다. `--limit 1`로 순환마다 다시 진입하는 경우를 따로 검사한다. [적용 범위와 입력별 해시](PROGRESS.md#wasm-gap-216)를 보존한다.
- `a PE32 call loop rebases one private stack span and rechecks the lease`는 매핑을 바꿀 수 있는 스칼라 읽기·쓰기, 페이지 서비스, 세대 콜백에서 단독 접근을 반납한다. 새 매핑으로 복귀하는 경우와 후속 POP이 실패하는 경우에 이전 저장, 스택 포인터, 반환 PC와 완료 명령 수를 확인한다. `--costs`의 `lease`는 조건 분기 횟수다. Wasm `select`로 검사 결과를 반영하면 이 수치에는 포함되지 않는다.
- [삼각형 대조군](bench/triangle.wat)은 [평면](bench/plane.wat)의 앞부분에 거리 상한과 투영한 삼각형 외부 판정을 잇는다. 020 기록의 닫힌 42바퀴에서 순서대로 한 바퀴씩 실행한 완료량을 확인하고, 묶음 실행과 개별 실행의 프레임 전체와 페이지를 참조 실행기에 대조한다. 호출·복귀가 쓴 스택과 pop 이후 남은 80비트 셀까지 확인한다. 투영한 점이 내부에 있는 경우와 순환에서 벗어나는 입력은 범위 밖이다.
- 검증할 때마다 변경 불가능한 코드 페이지에서 상수의 위치를 구하고, 단정도 최근접 반올림, 이미 설정된 정밀도 예외 비트, 매핑·권한·페이지 경계, 입력과 임시 저장 공간의 비겹침을 확인한다. 곱셈·덧셈·나눗셈마다 반올림하고 0과 유한한 정규값만 허용한다. [독립 입력 검사](../lib/tests/pulmu-replay.mjs)의 `projected triangle control`에서 거리와 세 모서리의 거절 조건, 경로 순서·별칭·정밀도·재배치 반례를 확인한다. 이 대조군은 측정 중에 주소 변환, 공유 동기화, 순환 도중의 중단·복구 비용을 생략한다.

### 단일 헤더의 Region SSA 본문과 정밀 재개

- [루프](compiler/optimize/loop_body.mbt)는 같은 블록으로 돌아오는 AMD64의 배열 접근과 단정도 SSE 연산을 대상으로 한다. 공통 리프터가 만든 단편을 Region SSA에 넣고 헤더의 합류값과 마지막 출력을 연결한다. 중간에 배리어, 외부 이벤트, 지원하지 않는 수치 연산이나 증명할 수 없는 메모리 관계가 있으면 이 변환을 생략한다.
- [수치 범위](compiler/optimize/loop_floats.mbt)는 단정도 값의 절댓값 상한과 2의 거듭제곱으로 나타낸 최소 간격을 추적한다. 독립 XMM 입력의 절댓값은 2⁻³⁵ 이상 4 이하, MXCSR은 최근접 반올림과 마스킹된 누적 정밀도 예외를 검사한다. 정수 변환·덧셈·뺄셈·곱셈의 각 결과를 원래 순서로 반올림한다. 작은 수끼리 곱해 비정규수가 가능해지거나 나눗셈 등이 나타나면 일반 경로를 유지한다.
- [Wasm 생성](compiler/backend/wasm/loop_body.mbt)에서 반복 한 번의 전체 예산, 단독 매핑 수명, 고정 구간의 권한·물리적 겹침, 인덱스 기반 읽기의 페이지와 쓰기 영역을 확인한다. 이전 저장을 덮는 쓰기는 중간 읽기에 도달하는 값을 먼저 연결한 뒤 제거한다. 마지막 검사까지 모든 결과를 로컬에 두며 실패하면 현재 반복의 첫 PC·남은 예산·메모리를 그대로 둔 채 정밀 경로에서 실행한다. 완료 뒤의 분기와 중단은 기존 디스패처 규약을 쓴다.
- [분석 검사](compiler/optimize/loop_body_wbtest.mbt)와 [실행 검사](../lib/tests/pulmu-moonbit.mjs)의 `Region SSA loop commits`는 부분 겹침, 동일 물리 페이지, 저장 이후 읽기 실패, 읽기 전용, 페이지 끝, 도중 회수, 예외 마스크·반올림·범위 양 끝과 바로 바깥, NaN·무한대·부호 있는 0과 1~33명령을 검사한다. Tier 1과 Tier 3 바이트 동일성, 계수기가 없는 일반 빌드와 별도 계수 빌드를 확인한다.
- 재생의 `--loop-bodies`는 같은 컴파일러에서 비교할 Tier 2에만 적용한다. `--count-loops`로 대체하고 `--rounds 0 --warmup 0`을 주면 독립 호출의 첫 실행과 재사용 때 실제 커밋한 횟수가 `timings[].trips`에 남는다. 강제 이탈과 시간 측정은 분리한다. `--loop-profile`을 빼면 일반 페이지, `--memory shared`는 공유 조건이다.

```sh
node dev/bench-pulmu-cycle.mjs --runtime "$RUNTIME" --page-loop 0xec4c50 --loop-profile "$PROFILE" --calculation stereo --lengths 155 --limit 128 --memory exclusive --loop-bodies --check-cuts --slots --rounds 0 --warmup 0 "$RECORD"
node dev/bench-pulmu-cycle.mjs --runtime "$RUNTIME" --page-loop 0xec4c50 --loop-profile "$PROFILE" --calculation stereo --lengths 155 --limit 128 --memory exclusive --count-loops --rounds 0 --warmup 0 "$RECORD"
node dev/bench-pulmu-cycle.mjs --runtime "$RUNTIME" --page-loop 0xec4c50 --loop-profile "$PROFILE" --calculation stereo --lengths 155 --limit 128 --memory exclusive --loop-bodies --rounds 52 --warmup 768 --repeats 192 "$RECORD"
```

[검사·측정 결과](PROGRESS.md#whole-loop-247)는 008·012·014·016에서 매 명령의 상태와 이어서 남은 구간의 결과까지 확인했다. 이 경로의 직접 Wasm 구현은 비교용이다.

### 단일 루프 승급과 설치

- [PagedCpu](runtime/js/paged.mjs)는 비동기 `hotPaths` 작업에서 `loopBodies: true`일 때 AMD64의 단일 공개 헤더를 검사한다. 기존 T1의 완료·역방향 횟수와 메모리 요약, 승급 예산과 CPU 표본을 쓴다. 배포 기본은 꺼져 있다. 별도의 일반 페이지 승급은 필요하지 않다.
- [워커](runtime/js/optimize.mjs)는 받은 코드에서 단일 블록과 새 본문을 모두 증명해야 설치할 수 있다. [브로커](tier1/baseline/broker.mjs)는 다른 분기 기록 및 일반 영역의 작업을 구분한다. 설치하기 직전에 세대와 T1 소유자를 확인하고, 느리면 기존 시험 정책에 따라 첫 진입을 원래 T1에 돌린다.
- [단위 검사](../lib/tests/pulmu-moonbit.mjs) `a private self loop`는 활성·비활성, 증명 실패, 대기 중 매핑 회수, 요청·설치·첫 호출 시각, T1의 실제 전이 수와 재개 결과를 확인한다. [작업 구분 검사](../lib/tests/pulmu-workers.mjs) `single-loop proofs`는 서로 다른 입력과 불완전한 요청을 다룬다.
- 상세 추적의 `cache: "loop"` 및 [pathTiming](../lib/browser/launch.ts)에서 요청·설치·첫 완료와 승급 전 횟수를 읽는다. 이 값은 설치한 모듈 전체에 해당한다. 상세 추적은 단독 매핑의 빠른 경로를 끈다. 정상 반복을 따로 세려면 계수 빌드에서 Wasm 인스턴스의 `q.value`를 커밋 후 읽는다. [실제 설치 결과](PROGRESS.md#self-loop-248).

### 공유 매핑의 단일 반복 커밋

- [Wasm 본문](compiler/backend/wasm/loop_body.mbt)의 `loopBodies: "shared"`는 매핑을 고정한 상태에서 기존 페이지 태그와 권한을 검사한다. [세대 검증](compiler/backend/wasm/loop_snapshot.mbt)은 각 페이지에서 첫 값을 읽기 전 짝수 세대를 기록한다. 홀수나 포화된 세대는 거절한다. 쓰기 직전에 서로 다른 쓰기 잠금을 관측한 세대에서 한 번씩만 비교·교환하고 모든 읽기 세대를 재검사한다. 같은 잠금을 공유하는 페이지도 구분한다.
- 경합하면 기다리지 않고 확보한 잠금을 역순으로 원래 세대에 돌린다. 커밋 성공 시에만 변경된 세대를 게시한다. 일반 경로가 처음부터 다시 수행할 때 이전 쓰기나 잠금이 남지 않는다. 단독 매핑 중에는 데이터 동기화를 생략한다.
- [Region SSA loop commits](../lib/tests/pulmu-moonbit.mjs)에서 잠금 마스크 0·64·128·448, 포화, 입력 중 변경, 첫째·둘째 잠금 실패, 쓰기와 무관한 읽기 세대 불일치, 중복 잠금과 실제 페이지 별칭을 검사한다. 계수기와 별도로 게스트 메모리, 프레임, 남은 예산, 세대와 잠금 해제를 검사한다.
- [단일 헤더 재생](#단일-헤더의-region-ssa-본문과-정밀-재개)에서 `--loop-bodies` 대신 `--shared-loop`를 주고 두 매핑에서 확인한다. `--loop-baseline private`를 더하면 단독 조건만 지원하는 본문과 비교한다. `--count-loops`는 예열과 라운드 수를 0으로 지정하고 따로 사용한다. [재생과 설치 결과](PROGRESS.md#shared-loop-249).

### 페이지 안의 순환 묶음

- [범위와 반복](compiler/backend/wasm/loop_window.mbt)은 고정된 단일 페이지와 읽기 세대가 유효한 동안 포인터를 유지한다. 보폭이 다른 두 구간이 같은 물리 페이지에 있고 쓰기가 있으면 한 번만 사용한다. 다음 주소가 이전 페이지를 벗어나거나, 역방향 분기가 끝나거나, 한 번에 필요한 예산이 부족하면 마지막 완료 상태로 돌아간다.
- [공유 세대](compiler/backend/wasm/loop_snapshot.mbt)는 읽기 전용 데이터를 반복마다 재검사한다. 쓰기 잠금은 공유 중 최대 1,024명령까지 유지한다. 한 순환이 155명령인 보간은 최대 6회다. 입력 페이지를 바꿔야 하면 잠금을 모두 풀고 새 범위를 검사한다. 계산 중 바뀌는 실수 가드가 있으면 반복별로 다시 검사한다.
- [실행 검사](../lib/tests/pulmu-moonbit.mjs)의 `Region SSA loop commits`는 11명령 루프에서 92~94회 및 185~187회의 잠금 세대와 검증 횟수를 확인한다. 이동하는 출력의 별칭, 정방향과 역방향 경계, 입력 페이지 이탈, 분할 접근에서 완료한 접두 구간과 Tier 0 재개 뒤 오류 주소까지 대조한다.
- [보간 검사](#단일-헤더의-region-ssa-본문과-정밀-재개)에서 `--loop-window --loop-baseline shared`로 반복별 공유 검사와 비교한다. `--count-loops`와 `--check-cuts`는 시간을 재는 실행과 분리한다. [결과](PROGRESS.md#loop-window-250).
- [고정 필드](compiler/optimize/loop_body.mbt)는 원래 읽은 범위에서만 값을 추출한다. `--loop-pass fields --loop-baseline window`는 같은 단어의 읽기 제거, `--loop-pass carry --loop-baseline fields`는 반복 사이 전달을 추가한 경우다. 부분 갱신, 같은 물리 페이지의 별칭, 세대 변경, 예산 소진과 정상적인 영역 종료도 검사한다. [결과](PROGRESS.md#loop-cells-251).

### 단일 반복의 독립적인 실수 계산

- [SLP 분석](compiler/optimize/loop_vectors.mbt)은 같은 반복의 인접한 4바이트 저장 네 개에서 독립적인 단정도 식을 찾는다. 중간의 스칼라 소비, 상이한 연산자, 다른 구간과 불연속 출력은 [단위 검사](compiler/optimize/loop_vectors_wbtest.mbt)로 걸러낸다.
- [Wasm 생성](compiler/backend/wasm/loop_vectors.mbt)은 입력 폭과 주소 검사를 유지하고 레인 순서대로 변환·산술을 수행한다. [실행 검사](../lib/tests/pulmu-moonbit.mjs) `Region SSA loop commits`에서 3·4·5개 출력, 미정렬과 페이지 경계, 공유 충돌, 단독 매핑, 정밀도 가드, 최종 XMM과 예산을 대조한다.
- [보간 재생](#단일-헤더의-region-ssa-본문과-정밀-재개)에 `--loop-pass slp --loop-baseline window` 또는 `--loop-pass slp-carry --loop-baseline carry`를 추가한다. 같은 컴파일러에서 두 모듈을 저장해 `--targets tier2,candidateTier2,stereo`로 [V8 진단](#비용-분해와-v8-진단)이 가능하다. 시간 측정과 진단은 분리한다. [결과](PROGRESS.md#loop-slp-252).

### 보간의 실제 자동 승급 확인

- [단일 헤더 승급](runtime/js/paged.mjs)에 실험 옵션 `loopBodies: "window"`를 지정한다. [페이지 검증을 재사용하는 본문](#페이지-안의-순환-묶음)을 생성할 수 있는 헤더만 설치한다. `count-window`에서는 Wasm 인스턴스의 `q.value`로 일반 경로와 분리해 성공한 반복을 센다. 계수는 진단에서만 사용한다.
- 헬테이커에서 155명령 보간 헤더의 요청·설치·첫 실행과 평가 뒤 유지, 첫 퍼즐과 두 차례 이동 이후의 누적 완료를 확인했다. A01은 대상 밖인 PE32 회귀 대조군이다. 두 게임에서 같은 컴파일러로 프로필을 매번 비우고 네 쌍씩 교차 비교했다. [수치와 적용 판정](PROGRESS.md#loop-window-games-252).

### 분기가 있는 x87 함수

- [함수 분석](compiler/optimize/float_leaf.mbt)은 PE32에서 첫 블록에 x87이 있고 한 코드 페이지에 닫히는 비순환 함수의 흐름을 따라간다. 모든 반환에서 비어 있는 가상 스택, 비교 상태와 분기별 최종 셀, 동일 폭 저장과 전달된 값, 정확한 명령 수를 구한다. [분석 검사](compiler/optimize/float_leaf_wbtest.mbt)는 경로 누락과 부분 겹침을 거부한다.
- [생성기](compiler/backend/wasm/float_leaf.mbt)는 제어 워드와 누적 PE, TOP 0과 빈 태그, 주소·권한·비겹침과 버전, 원래 값의 범위와 정확한 단정도 변환, 선택한 반환까지의 예산을 검사한다. 쓰기 권한을 확보하고 읽은 버전이 일치할 때만 최종 스택 바이트와 CPU 상태를 반영한다. 조건이 깨지면 원래 진입의 정밀 경로를 사용한다.
- [실행 검사](../lib/tests/pulmu-moonbit.mjs) `Whole x87`은 예산, 제어·상태어, 부호 있는 0과 범위 경계, 비정상 입력, 포인터 별칭, 읽기와 쓰기의 세대 충돌 및 중단 후 재개를 대조한다. [재생 검사](../lib/tests/pulmu-replay.mjs) `whole function replay`는 두 길이의 호출에서 완료와 중단 시 프레임·메모리·예산, T1과 고정 경로 바이트를 확인한다.
- [재생 도구](../dev/bench-pulmu-cycle.mjs)의 A01 022·032 녹화에 `--page-call 0x9b73d0,0x9b74ac,0x9b757e --lengths 36,57,78,99,124,143 --calculation vector --float-functions --limit 128`을 사용한다. `--memory exclusive`와 `--memory shared` 각각에서 시간 측정과 별도로 `--check-cuts --slots`를 검사하고 `--float-functions` 대신 `--count-functions`로 실제 완료를 센다. [실험 기록](PROGRESS.md#vector-leaf-253).
- 같은 녹화와 Tier 1에서 수집한 `--loop-profile FILE --leaf-site 0x569a92`를 지정하고 `--lengths 57,78,99,124,143`로 제한한다. [일반 경로](tier2/trace/hot_path.mbt)가 진입 시 검사하는 호출자 예산을 포함해 38명령이 필요하다. [비교 도구](bench/leaf.mjs)는 36명령 호출처럼 양쪽이 같은 예산으로 실행할 수 없는 입력을 거부한다. [관측과 프레임 비교](PROGRESS.md#vector-entry-254).
- 실험용 `jit.fpFunctions`를 켜면 비동기 컴파일 중인 PE32 경로에서 전체 함수 본문을 시도한다. `"count"`는 상세 추적에서 반환까지 완료한 횟수를 `functionCommits`로 기록한다. [워커 검사](../lib/tests/pulmu-workers.mjs)에서 일반 작업·함수 작업·계측 작업의 분리와 실행 모드 검증을 확인한다. 기본값은 꺼져 있다.

- [두 게임 비교](PROGRESS.md#vector-games-255)는 `paths` 자동 승급에서 함수 옵션만 바꾸고 `installedLoops`의 진입점·형태·용량·시각을 대조한다. 별도의 `"count"` 추적에서 `pulmu.json`의 `functionCommits`와 주행 중 [진입점별 CPU 표본](../dev/pulmu-body-times.mjs)을 확인한다. 설치 로그만으로 완료 횟수를 추정하지 않는다.

### 객체 순회와 x87 호출을 한 루프로 실행

- [경로 복원](tier2/trace/hot_path.mbt)과 [호출부 분석](compiler/optimize/float_prefix.mbt)은 기존 Tier 1 관측에서 직접 호출과 복귀 지점이 닫힌 PE32 순환을 찾는다. 복귀 뒤 한 경로나 한 번의 분기·합류를 거쳐 같은 호출에 도달할 때만 다음 노드와 스택 인자를 피호출자의 값에 연결한다. 분석 예산 안에서 피호출자의 모든 반환을 확인해야 한다.
- [생성기](compiler/backend/wasm/float_leaf.mbt)는 반복마다 실제로 선택한 경로의 명령 수와 예산, 가정, 페이지 권한, 주소 별칭과 세대를 확인한다. 같은 스택 워드를 읽는 연산에는 이미 계산한 값을 전달하고 호출이 남길 최종 바이트를 보존한다. 첫 CALL에서 시작한 경우 이미 수행한 이전 판정을 다시 실행하지 않는다. 복귀 레이블은 호출을 끝낸 **같은 실행**에서만 다시 진입할 수 있다.
- [분석 검사](compiler/optimize/float_prefix_wbtest.mbt)와 [재생 검사](../lib/tests/pulmu-replay.mjs)의 `an observed caller`는 두 반환, 두 진입점, 도중에 깨진 수치 가정, 덮어쓴 반환 주소, 입력과 실제 스택의 별칭 및 세대 변경을 검사한다. [워커 검사](../lib/tests/pulmu-workers.mjs)의 `PE32 function jobs`는 일반 경로와 분석·계수용 경로의 요청을 구분한다.
- [순환 재생](../dev/bench-pulmu-cycle.mjs)에서 A01 022·032·023에 `--lengths 52,53,73,74,94,95,115,116,140,141,159,160 --calculation sweep --inline-functions --limit 128`을 적용한다. 복귀 지점부터 한 순환을 실행하고, 같은 구간을 `--caller-entry 0x9cec52,0x9b73d0,0x9cec60`으로 첫 CALL부터도 비교한다. 매핑별 시간, `--check-cuts --slots`, `--count-functions`는 별도 실행이다. [복구 검증과 직접 Wasm 비교](PROGRESS.md#sweep-caller-259).

### 객체 순회에서 로컬 상태 유지와 재시도

- [루프 진입](compiler/backend/wasm/call_loop.mbt)은 호출부와 두 x87 반환을 [공통 상태](compiler/backend/wasm/region.mbt)에 연결한다. 유효한 블록별 예산 검사가 있는 영역에서 공개 진입과 내부 복귀 레이블의 플래그를 모두 요구한다. 성공한 연산의 비어 있는 x87 셀은 정밀 코드와 같은 형식으로 기록하고, 선택 경로에서 갱신하지 않은 셀은 이전 값을 보존한다. 세대가 바뀌면 완료한 경로의 PC와 예산으로 즉시 이탈한다.
- `--local-functions --inline-baseline`은 한 번만 시도하면서 상태 전달만 바꾼다. `--retry-functions --local-baseline`은 실패한 반복을 정밀 코드로 처리한 뒤 실제 역방향 간선에서 다시 시도한다. 일반 T2와 비교할 때는 기준 옵션을 생략한다. [측정](PROGRESS.md#sweep-retry-260)에서는 각자 계수와 시간 측정을 분리했다.
- `an observed caller`는 기존의 프레임 전달·로컬 전달·재시도 세 경우에서 강제 이탈, 숫자 범위를 벗어난 반복 뒤의 처리량, 숨은 복귀 레이블로 외부에서 진입할 때 0명령과 부작용 없음을 확인한다. 단일 페이지와 워커의 키 검사는 독립 함수 모듈의 불변성과 선택 조건을 대조한다.

### 중첩된 PE32 호출을 포함한 한 순환

- [순환 분석](compiler/optimize/float_cycle.mbt)은 확인된 호출 루프의 현재 명령과 누적 예산, 다음 PC가 일치할 때만 주 경로를 만든다. [공통 생성기](compiler/backend/wasm/float_leaf.mbt)가 스택 쓰기와 x87 값을 가상 상태로 연결한다. 내부 RET는 전체 워드 전달을 증명하거나 실제 목적지를 검사한다. 마지막에 예상한 호출자와 실제로 같은 헤더로 이어질 때만 한 순환을 기록한다.
- [그래프 검사](compiler/optimize/float_cycle_wbtest.mbt)는 어긋난 예산과 간선, 저장된 인자에 대한 부분 겹침을 거부한다. [실행 검사](../lib/tests/pulmu-replay.mjs)의 `call loop inlining`은 내부 CALL 직후 같은 스택 주소로 읽는 입력, 다른 RET, 세대 변경, 루프 종료, 수치 가드와 짧은 예산에서 PC·명령 수·종료 사유·모든 프레임과 메모리를 대조한다.
- [재생 도구](../dev/bench-pulmu-cycle.mjs)에서 `--loop-profile FILE --call-loop 0x9cc130,0x9cec2b --spine-functions --calculation triangle --limit 128`과 020의 `--lengths 58,117,340,341,346,347,352,353` 또는 022·023의 `--lengths 58,79,346`을 사용한다. 020에서 거리 상한과 투영을 따로 볼 때도 `--fixed-lengths 58,117,340,341,346,347,352,353`로 대조군을 고정한다. 평면은 `--calculation plane --lengths 58,79`다. 예열·라운드 0에서 `--count-functions`로 첫 실행과 예열 후의 완료를 비교하고, `--slots --check-cuts`와 [시간 측정](PROGRESS.md#triangle-spine-261)을 따로 실행한다.

### 게임의 호출자 승급과 본문별 완료 수

- [수집기](../lib/tests/pulmu-trace.ts)에서 `functionCommits`의 부재와 0회를 구분한다. [구간별 결과](../dev/pulmu-body-times.mjs)의 `functions`는 같은 스레드의 같은 본문에 속한 진입들이 공유하는 카운터를 한 번만 차분한다. 계수가 없던 과거 실행의 완료 수는 복원하지 않는다. `4f76eae7`과 `0ed1d2d7`의 구간 검사 21건, 워커 관련 검사 2건, `pnpm check`와 `pnpm exec tsc -p lib/tsconfig.json --noEmit`를 통과했다.
- [두 게임 비교](PROGRESS.md#sweep-games-260)에서 완료 계수는 `jit.fpFunctions="count-retry"`와 상세 추적을 켠 별도 실행으로 확인한다. 시간 측정에서는 계수를 끄고 `installedLoops`에서 실제 헤더와 설치 시점·닫힌 블록 수·용량을 본다. 호출자의 인라인 경로와 피호출자부터 시작하는 다른 순환을 별도로 기록한다.

### 삼각형 판정의 두 평면 분기

- [호출 순환](compiler/optimize/float_cycle.mbt)에서 이미 디코딩한 내부 라벨과 호출별 반환 주소로 같은 역방향 간선을 닫는 대체 경로를 찾는다. 공통 접두부 뒤의 두 상태는 독립적이다. 고른 쪽의 조건과 예산이 모두 맞아야 쓰기를 커밋한다. 한쪽을 증명하지 못하면 컴파일할 때 주 경로만 남긴다.
- [분기 검사](compiler/optimize/float_cycle_wbtest.mbt)는 두 방향의 서로 다른 명령 수, 복원한 32비트 주소와 별도 포인터, x87 스택이 남는 잘못된 경로를 검사한다. [실행 검사](../lib/tests/pulmu-replay.mjs)는 두 반환 모두에서 명령별 중단과 재개, 세대 변경, 예상과 다른 RET와 스택 별칭을 검사한다. [요청 분류](tier2/specialize/function-options.mjs)는 메인 실행기와 컴파일 워커에 공유한다.
- 위 37블록 입력의 `--spine-functions`를 `--cycle-pass fork`로 바꾸고 첫 경로와 직접 비교하려면 `--cycle-baseline spine`을 추가한다. [녹화별 계수와 비교표](PROGRESS.md#triangle-fork-262)에서 58·79명령 47회와 117명령 이상의 나머지 25회를 구분했다.

### 삼각형 거리 상한의 수치 가드와 복귀

- [x87 값 그래프](compiler/optimize/float_leaf.mbt)에서 단정도 나눗셈과 범위를 정적으로 증명하지 못한 덧셈·뺄셈·곱셈을 결과의 지수·영 여부로 검사한다. 최근접 24비트와 이미 설정된 정밀도 비트, 비어 있는 물리 스택 등 공통 가정이 필요하다. 0으로 나누기, 오버플로, 0으로 반올림된 비영 곱과 곱셈·나눗셈의 최소 정규값 경계는 기존 경로에서 실행한다. 검증된 입력의 부호 있는 0은 유지한다.
- [합성 실행 검사](../lib/tests/pulmu-replay.mjs)의 `call loop inlining checks`는 서로 다른 세 경로와 짧은 예산을 단독·공유 매핑에서 검사한다. 부분 커밋에서는 같은 위치에서 기존 Tier 2의 PC, 이탈 사유, 오류 정보, 레지스터와 메모리까지 일치해야 한다. Tier 0 재개 후에는 참조 실행기와 비교한다.
- [37블록 녹화](PROGRESS.md#triangle-checked-263)에서는 `--cycle-pass checked --cycle-baseline fork`로 두 평면 분기와 비교한다. `--count-functions --rounds 0 --warmup 0`으로 전체 순환과 평면만 고른 부분집합의 완료 수를 따로 확인한다.

### 분기에 따라 달라지는 호출 순환의 메모리 검증

- [값 그래프](compiler/optimize/float_leaf.mbt)는 각 종료점까지 쓰는 범위, 주소가 의존하는 상위 입력, 모든 쓰기 범위를 기록한다. [코드 생성기](compiler/backend/wasm/float_leaf.mbt)는 모든 분기에서 공통으로 쓰는 범위를 먼저 검사하고 나머지는 선택한 분기에서 연다. [스냅샷](compiler/backend/wasm/loop_snapshot.mbt)의 쓰기 커밋 때는 이번 반복에서 실제로 읽은 페이지의 세대만 재확인한다.
- [실행 검사](../lib/tests/pulmu-replay.mjs)의 `call loop inlining checks products and division`은 같은 입력을 즉시 검사와 분기별 검사로 실행한다. 분모가 매핑되지 않았거나 페이지를 넘거나 스택과 겹쳐도 짧은 분기는 실행할 수 있다. 분모를 사용하는 긴 분기에서의 오류는 기존 Tier 2의 중단 상태와 대조한다.
- [37블록 녹화](PROGRESS.md#triangle-deferred-264)에서 `--cycle-pass deferred --cycle-baseline checked`를 사용한다. 평면 분기만 고른 020은 `--lengths 58`, 022와 023은 `--lengths 58,79`를 지정한다. 계수와 시간 측정을 분리한다.

### 긴 투영 경로와 같은 리프의 여러 반환 위치

- [경로 구성](compiler/optimize/float_cycle.mbt)은 루프 안에서 같은 함수를 다시 호출할 때 블록과 복귀 PC의 쌍을 구분한다. 48블록, 384명령, 총 384회 탐색, 그래프 생성 2,048명령, 최대 20경로로 제한한다. 반환은 실제 스택 값 또는 별칭이 배제된 앞선 CALL 저장에서 검증한다. 신규 계산을 증명하지 못하면 더 작은 경로 집합을 시도한다.
- [값 분석](compiler/optimize/float_leaf.mbt)은 32비트 상수 인덱스를 변위로 흡수하고 서로 다른 페이지의 절대 상수를 별도 입력으로 취급한다. 정수 나눗셈은 모든 예외 조건이 거짓이고 결과와 쓰이는 나머지가 상수로 접힐 때만 허용한다. [컴파일 검사](compiler/optimize/float_cycle_wbtest.mbt)는 0으로 나누기, 부호 있는 오버플로, 런타임 피제수와 잘못된 반환을 거부한다. [실행 검사](../lib/tests/pulmu-replay.mjs)의 `call loop inlining distinguishes different returns`는 같은 중첩 함수를 두 위치에서 호출하고 각 명령에서 중단·재개한다.
- [37블록 녹화](PROGRESS.md#triangle-complete-265)의 `--cycle-pass complete --cycle-baseline deferred`가 긴 경로의 추가 효과를 비교한다. `--cycle-pass deep`은 최대 7경로를 선택한다. `--cycle-baseline deep`으로 같은 입력에서 그 차이를 확인한다.

### 긴 투영 경로의 설치와 순환 완료

- [독립 재생](PROGRESS.md#triangle-complete-265)과 별도로 같은 빌드의 `paths`와 `jit.fpFunctions="complete"`를 비교한다. [헬테이커](../dev/bench-helltaker.mjs)는 첫 퍼즐과 두 번 이동 후 3초, [A01](../dev/graphics-targets.mjs)은 `--tm-engine paths --tm-roundtrip --tm-fixed-step`으로 새 프로필을 사용했다. 게임마다 교대 실행 12회와 비교 전후 기준 실행 각 1회를 확인했다.
- [고정 입력 검증](../dev/compare-trackmania.mjs)의 `--check-reference`로 주행 161시점, 메뉴 복귀와 종료 코드 0을 확인했다. 계수는 `"count-complete"`와 `--trace-pulmu`에서만 읽었다. 자세한 관측은 실행 조건을 바꿔 시간 비교에서 제외했다.
- 실행 중인 데모 번들의 [수집기](../lib/tests/pulmu-trace.ts)가 본문별 `functionCommits`의 0과 양수를 전달해야 한다. 재사용한 패키지에서 CPU 파일만 갱신하면 이전 수집기가 남을 수 있다. [구간 차분](../dev/pulmu-body-times.mjs)의 `functions`에서 같은 본문에 연결된 여러 PC를 한 번만 센다. [실게임 측정](PROGRESS.md#triangle-games-265)에서 확인한 값은 37블록 본문의 모든 성공한 순환을 합친 것이다.

### 한 반복 안에서 두 읽기가 매핑을 공유하는 조건

- [페이지 후보](compiler/optimize/leaf_pages.mbt)는 모든 분기에서 먼저 확인한 읽기 가능 구간만 고른다. [생성기](compiler/backend/wasm/leaf_pages.mbt)가 실제 두 PE32 베이스의 동등성과 합산 폭, 또는 SP에서 얻은 포인터의 유효 주소와 스택 페이지 일치를 확인한다. 주소 덧셈에는 32비트 순환을 먼저 적용한다. 불일치하면 해당 접근만 원래 방식으로 검사한다. 고정 변위를 접어도 부분 겹침은 이동 전의 실제 물리 구간으로 검사한다.
- 이 구간에서 매핑을 고정한 실행기는 메타데이터 조회만 호출할 수 있다. 페이지 서비스나 재진입 전에 이탈하며 일반 반복은 매번 첫 구간을 재검증한다. 페이지와 잠금 주소를 재사용해도 데이터 세대는 매번 새로 읽고 쓰기 직전에 재검증한다. [단위 검사](compiler/optimize/leaf_pages_wbtest.mbt)는 쓰기 전용, 다른 반환에서만 유효한 구간과 범위를 넘는 필드를 제외한다. [공유 실행 검사](../lib/tests/pulmu-replay.mjs)의 `verifySecondRead`는 재매핑, 스택과의 물리 별칭, 권한 철회, 다른 객체, 페이지 끝, 첫 잠금 직전 데이터 갱신을 강제한다.
- [같은 15경로 비교](PROGRESS.md#leaf-pages-268)는 `--cycle-baseline complete --cycle-pass reuse`와 `--cycle-baseline reuse --cycle-pass offset`을 분리한다. [동적 조회 검사](bench/mapping-probes.mjs)는 `--count-functions --count-mappings --rounds 0 --warmup 0`일 때 별도 모듈에서 실행한다. x87 진입 조건을 통과한 후부터 커밋까지의 수다. 정밀 경로 전체의 비용은 시간 측정에 포함한다.

### 반복 안의 분기별 실제 완료량

- 진단용 `count-` 모드의 [완전한 호출 루프](compiler/backend/wasm/arm_counts.mbt)에만 분기 순서별 길이와 계수를 붙인다. 고정된 명령 수를 증명한 경우에만 사용한다. `r`은 최단 예산 통과, `s`는 마지막 쓰기·세대 검사 도달, `q`와 분기 계수는 성공적으로 끝난 뒤 증가한다. 승인되지 않은 쓰기나 선택만 하고 이탈한 반환을 완료로 세지 않는다.
- [프로세스 수집기](runtime/js/paged.mjs)와 [구간 차분](../dev/pulmu-body-times.mjs)은 스레드와 본문 ID로 중복 진입점을 합친다. 명령 수가 같은 분기도 순서로 구분한다. [보고서 검사](../dev/report-pulmu.test.mjs)에서 누계 역행, 구성 변경, 분기 합과 총계 불일치, 없는 구간·교체와 이전 형식을 확인한다. [강제 이탈](../lib/tests/pulmu-replay.mjs)에서 소유권 획득 직전의 페이지 변경이 완료 계수에 들어가지 않는지 확인한다. [실주행 표](PROGRESS.md#triangle-arms-269)의 분기 번호는 해당 본문에서만 유효하다.

### 연속 반복 안에서 고정된 매핑만 유지하는 조건

- [호출 루프 생성기](compiler/backend/wasm/float_leaf.mbt)는 `--cycle-pass translations`에서 내부 반복에 처음 들어갈 때 태그를 지운다. [페이지별 조회](compiler/backend/wasm/array_walk.mbt)는 매번 폭을 확인하고 실제 PE32 페이지 번호와 필요한 권한이 모두 일치할 때만 물리 프레임과 잠금 주소를 재사용한다. 하나의 진입에서 태그를 재사용할 수 있는 범위는 페이지 서비스와 스케줄링이 없는 내부 반복까지다. [매핑 읽기 구간](../lib/browser/threads.js)은 매핑 작성자와 겹치지 않는다. 태그가 달라지거나 범위를 벗어나면 원래 조회·정밀 실행을 따른다.
- [공유 경로](compiler/backend/wasm/loop_snapshot.mbt)는 반복마다 새 데이터와 세대를 읽고 쓰기 전 검증 뒤 잠금을 해제한다. 단독 실행은 하위 인덱스를 우선하며 조회가 실패한 구간에서만 이 태그를 사용한다. [차등 검사](../lib/tests/pulmu-replay.mjs)의 `count-translations`는 커밋 직후 다음 입력과 세대를 바꿔 두 번째 분기와 최종 프레임이 달라지는지 확인한다. 두 번째 반복에서 매핑 없는 페이지로 넘어가면 첫 반복과 정밀 실행의 일부 효과만 남아야 한다. 같은 본문에서 재매핑, 읽기 철회와 가드 실패도 검사한다. [동적 조회와 시간 비교](PROGRESS.md#cycle-translations-270)를 따로 진행한다.

### 최종 쓰기 전 이탈 분류

- [생성기](compiler/backend/wasm/arm_counts.mbt)의 계수 전용 분기에서 실패한 가드 하나만 기록한다. 제어 상태, 폭과 경계, 매핑과 권한, 물리 겹침, 변환과 입력 크기, 경로 조건, 예산, 세대와 코드 변경을 나눈다. 마지막 쓰기·검증 실패는 따로 센다. 일반 본문은 기존 직접 분기를 유지한다.
- [구간 차분](../dev/pulmu-body-times.mjs)에서 시도 − 최종 검사 도달이 선행 실패 원인의 합과 같아야 한다. 최종 검사 도달 − 완료는 확정 직전 이탈 수다. 시작점과 끝점의 누계 및 구간별 차분을 각각 검사한다. [보고서 검사](../dev/report-pulmu.test.mjs)는 분류 누락과 역행을 거부하고 분류 없는 옛 기록을 지원한다. [실제 A01 구간](PROGRESS.md#triangle-guards-271)에서는 정밀 재개에 영향을 준 첫 원인의 비중을 본다.

### 공유 매핑에서 PE32 상주 페이지를 읽는 조건

- [페이지 인덱스](../lib/process/memory.c)는 매핑 작성자가 갱신한다. 0이 아닌 항목은 이미 상주하고 쓰기가 반영된 일반 읽기·쓰기 페이지의 물리 프레임이다. 이미지, 섹션, 빌린 페이지, 쓰기 감시와 실행 페이지는 제외한다. [매핑 읽기 구간](../lib/browser/threads.js)이 끝나기 전에는 매핑을 교체할 수 없다. 읽기 구간은 데이터의 독점 사용을 보장하지 않는다.
- `--cycle-pass resident`는 [PE32 범위 검사](compiler/backend/wasm/leaf_pages.mbt)를 거쳐 [페이지 조회](compiler/backend/wasm/array_walk.mbt)를 수행한다. 현재 가상 페이지와 필요한 권한이 이전 반복과 다르면 먼저 상주 인덱스를 읽는다. 인덱스가 없거나 항목이 0이면 원래 권한 태그와 정밀 경로가 처리한다. 어느 쪽이든 물리 프레임에서 동기화 주소를 구한다. 공유 실행은 매번 세대 확인과 쓰기 확정을 수행한다.
- [차등 검사](../lib/tests/pulmu-replay.mjs)에서 `count-resident`를 실행한다. 일반 읽기·쓰기 페이지의 태그 조회가 0이고 읽기 전용 페이지는 태그를 거친다. 같은 가상 주소의 물리 페이지 교체, 스택 별칭, 권한 철회, 쓰기 직전 데이터 변경, 커밋 사이 입력 교체와 다음 페이지의 오류를 대조한다. [스레드 검사](../lib/tests/pulmu-engine.mjs)로 매핑 작성자와 읽기 구간의 배타성을 확인한다. [별도 계수와 성능](PROGRESS.md#cycle-resident-272)에서 변화한 실제 완료 횟수를 함께 본다.

### Tier 1에서 호출과 복귀가 한 본문 안에 있는 경우

- PE32의 `paths`에서 `jit.fpFunctions="resident"`와 `jit.internalCalls=true`를 조합한다. [관측 선택](tier2/trace/demand.mjs)이 같은 Tier 1 본문에서 목적지가 안정된 반환과 그 복귀 위치, 다른 페이지의 직접 호출 목적지를 찾는다. 세 카운터가 각각 4,096 이상인 후보 중 최솟값이 큰 하나만 제안한다. 여러 반환의 방문 수를 더하지 않는다. 바이트의 E8과 변위는 예비 확인이다. [호출 루프 분석](tier2/trace/call_loop.mbt)이 실제 명령, 반환과 닫힌 루프를 검증한다.
- [후보 보관](tier2/promotion/candidates.mjs)과 [설치](runtime/js/paged.mjs)에서 호출 목적지만 공개 진입점으로 요구한다. 비공개 복귀 위치에 링크를 만들지 않는다. 요청이 밀리거나 외부 레이블이 더 필요하면 소유자와 관측을 다시 읽고, 응답이 도착하면 코드 세대·추가 입력·공개 바인딩·잔여 실행량·결과 본문을 확인한다. 같은 본문 사이의 디스패치 절감은 0으로 두고 기존 후보를 밀어내지 않는다.
- [관측 단위 검사](../lib/tests/pulmu-workers.mjs)는 방문 수 부족·다른 소유자·다른 반환의 높은 빈도·재시도·무효화를 포함한다. [실행 검사](../lib/tests/pulmu-moonbit.mjs)의 `an internal call`은 두 페이지를 걸친 Tier 1과 외부 하위 호출을 만든다. 옵션을 끈 경우, 실제 Tier 2로 진입한 경우, 응답 전에 실행량을 소진한 경우와 페이지를 해제한 경우에 명령 수·PC·레지스터·메모리·승급 결과를 확인한다. [앱 검증](PROGRESS.md#internal-calls-276)에서는 설치, 실제 완료, 계측을 끈 시간 측정을 분리한다.

### 비교와 복사만 하는 x87 입력의 범위

- `jit.fpFunctions="comparisons"`로 PE32 호출 루프를 컴파일한다. [입력 분류](compiler/optimize/float_leaf.mbt)의 `leaf_operands`는 모든 분기의 사칙연산에서 출발해 SSA 정의를 역순으로 따라간다. 부호 반전이나 저장값 전달을 거쳐 산술에 기여하는 입력도 기존 범위인 0 또는 절댓값 2⁻³²~2²⁴를 유지한다.
- [가드](compiler/backend/wasm/float_leaf.mbt)의 `leaf_inputs`는 비교·복사·셀 복원만 필요한 경우 양쪽 부호의 0과 모든 binary32 정규수를 허용한다. binary64 입력은 binary32로 변환한 뒤 다시 binary64로 되돌려 원값과 일치해야 한다. 사용 결과가 죽은 읽기도 비정규수·무한대·NaN이면 원래 명령에서 다시 실행한다.
- [두 분기와 세 분기 검사](../lib/tests/pulmu-replay.mjs)에서 `count-comparisons`로 최소·최대 정규수, ±0, 비정규수, 무한대와 두 종류의 NaN을 넣는다. 비교 결과, 저장 바이트, 비워진 x87 셀까지 참조 프레임과 대조한다. 다른 분기에서 산술에 사용하는 값은 짧은 반환을 택해도 범위 검사를 유지한다. [재생과 실제 완료량](PROGRESS.md#cycle-comparisons-273)에 결과를 기록한다.

### 한 번의 커밋에서 같은 물리 잠금의 검증 공유

- PE32 `jit.fpFunctions="stamps"`에서 [페이지 관계](compiler/optimize/leaf_pages.mbt)가 모든 반환에 포함되는 선행 범위를 찾는다. [세대 검사](compiler/backend/wasm/loop_snapshot.mbt)의 `distinct_stripe`는 두 범위의 실제 잠금 워드 주소가 같은 경우에만 뒤의 표본과 재검사를 함께 생략한다. 선행 읽기는 마지막에 다시 검증하고 쓰기는 관측한 짝수 세대로 잠금을 얻어야 한다. 반복을 넘어 데이터 세대를 재사용하지 않는다.
- 게스트 주소나 물리 페이지가 달라도 해시 충돌로 잠금 워드가 같을 수 있다. 이때 같은 검증을 공유하더라도 두 데이터의 주소 변환, 읽기와 물리 범위 겹침은 각각 검사한다. 분기에서 선택하지 않은 포인터나 직전 반복의 워드는 근거로 쓰지 않는다.
- [`verifyReadStripes`와 `verifySecondRead`](../lib/tests/pulmu-replay.mjs)는 서로 다른 페이지, 같은 스택 페이지, 서로 다른 가상 주소의 물리 별칭과 강제 잠금 충돌을 검사한다. 읽고 나서 잠금 획득 전에 분모만 바꾸면 계산을 취소하고 새 값으로 재개해야 한다. [동적 횟수와 시간](PROGRESS.md#cycle-stamps-274)을 각각 측정한다.

### 호출 루프의 불변 주소 검사

- PE32 `jit.fpFunctions="pinned"`에서 [모든 반환의 출처](compiler/optimize/float_leaf.mbt)를 대조한다. 상수 주소와 모든 경로가 하위 32비트를 복원하는 단일 기준 레지스터만 허용한다. 선행 범위에서 변환을 빌리는 입력과 조건부로만 쓰는 주소는 제외한다.
- [호출 루프 본문](compiler/backend/wasm/float_leaf.mbt)은 매핑 읽기 권한을 유지하는 동안 첫 회에 고정 범위의 페이지 안 너비, 변환, 권한과 상호 겹침을 확인한다. 움직이는 주소는 매회 고정된 쓰기와의 겹침을 검사한다. 메모리 내용과 세대를 다시 읽고 정밀 경로에서 재진입하면 첫 회부터 시작한다.
- [호출 루프 검사](../lib/tests/pulmu-replay.mjs)의 세 갈래가 같은 스택 포인터로 돌아오는 입력에서 본문 11회와 조건부 분모 3회에 걸친 검사 횟수가 25 → 15회다. [실제 입력의 동적 검사 수와 재생](PROGRESS.md#cycle-pinned-277)도 확인한다.

### 호출 루프의 스택 쓰기 공개

- PE32 `jit.fpFunctions="publish"`에서 [쓰기 범위 선택과 공개](compiler/backend/wasm/float_leaf.mbt)는 모든 분기가 같은 SP로 돌아오고, 한 곳만 쓰고, 각 분기의 명령 수가 고정이며 최장 분기가 공개 간격의 절반 이내일 때만 적용한다. 매핑을 보유한 실행 안에서 다음 최장 분기까지 1,024명령 이내로 끝날 수 있을 때만 단일 쓰기 잠금을 유지한다.
- [커밋 직전 검사](compiler/backend/wasm/loop_snapshot.mbt)는 다른 워드에 속하는 읽기를 매회 검증한다. 같은 워드를 가리키면 첫 커밋에서 획득한 잠금으로 보호한다. 다른 쓰기 잠금이나 서비스 응답을 기다리지 않는다. 코드 세대 변경·예산 소진·가드 실패·정상 종료 때는 완료한 접두부를 공개하고 정확한 PC에서 계속한다.
- [`verifyStackWindow`](../lib/tests/pulmu-replay.mjs)는 외부 호출 없이 각 커밋 직후의 세대를 기록한다. 최장 31명령, 19명령짜리 128회에서 53·106회와 종료 때만 공개하는지 확인한다. 첫 회 뒤 코드 세대를 바꾸거나 다음 긴 분기까지 예산이 1명령 모자라게 설정해 복구와 반납을 대조한다. [공유 재생과 별도 관측 워커](PROGRESS.md#cycle-publish-279)의 시간은 분리한다.

### 자동 선택한 PE32 x87 호출과 반복

- [반환 경로 보완](compiler/backend/wasm/cycle_callee.mbt)은 단일 CALL이 시작 위치로 돌아오고, 구독 중인 다른 코드 페이지의 피호출자에서 조건 분기가 빠진 경우에만 시도한다. 48블록 안에서 누락된 블록을 비공개로 분석한다. 원래 진입 레이블과 정밀 경로는 유지하고 RET가 읽은 주소까지 확인한다.
- [입력 증명](compiler/optimize/leaf_window.mbt)은 스택 읽기를 불변 값, 첫 값과 비교해야 하는 값, 바로 전 반복에서 전달하는 값으로 분류한다. 모든 분기의 스택 출력이 4바이트 단위로 겹치지 않고 실제로 같은 진입점에 돌아와야 한다. [묶음 실행](compiler/backend/wasm/leaf_batch.mbt)은 결과와 남은 예산을 로컬에 보관한 뒤 세대와 쓰기 권한을 검증하고 공개한다.
- [두 페이지 읽기](compiler/backend/wasm/leaf_pages.mbt)는 8바이트보다 큰 읽기 전용 필드 묶음에서 PE32 주소의 끝을 넘지 않고 두 페이지의 권한과 물리적으로 이어진 프레임을 확인할 수 있을 때만 허용한다. 두 번째 세대와 이전에 밀려난 세대가 같은 예비 슬롯을 사용한다. 슬롯이 부족하면 이미 완료한 부분을 검증해 공개하고 재시도한다. 첫 반복에도 부족하면 정밀 경로를 사용한다.
- [회귀 검사](../lib/tests/pulmu-replay.mjs)의 `weighted return loops`, `split field group`, `checked x87 value calls`는 분기 양쪽, 공개 진입점, 예산별 복구, 물리 순서 역전, 두 번째 매핑 누락과 세대 변경, 4GiB에서 감기는 별도 읽기, 같은 반복에서 경계를 넘는 두 입력을 확인한다. [A01 대조](../dev/game-logic/A01-AUDIT.md)는 완료 계수와 시간을 별도 모듈에서 구한다.

### 쓰기 공개 전의 읽기 전용 태그 검사

- [`probe_page`](compiler/backend/wasm/scalar.mbt)는 이미 보유 중인 매핑의 태그와 권한을 확인하고 엔진 전용 카운터를 갱신한다. 새 페이지 요청이나 잠금 대기 없이 끝나므로 [스택 쓰기 공개](#호출-루프의-스택-쓰기-공개) 도중에도 호출할 수 있다. 태그가 없거나 권한이 일치하지 않으면 먼저 완료분을 공개한 뒤 정밀 경로가 접근한다.
- [`verifyReadStripes`](../lib/tests/pulmu-replay.mjs)에서 짧은 분기 다음에 처음 읽는 분모를 별도 읽기 전용 페이지에 둔다. 태그가 유효하면 두 분기를 모두 완료한다. 두 번째 계산 뒤 커밋 전에 분모와 세대를 강제로 바꾸면 첫 번째만 완료하고 새 값으로 재개한다. CPU 상태·메모리와 스택 잠금 반납을 검사한다. [재생 결과](PROGRESS.md#cycle-tag-282)에 처음과 예열 뒤 완료를 구분했다.

### 분기별 x87 메모리 피연산자

- PE32 `jit.fpFunctions="fields"`는 [호출 경로 분석](compiler/optimize/float_leaf.mbt)에서 실제 x87 명령이 읽은 피연산자를 반환 경로별로 수집한다. 나중에 결과가 죽는 읽기도 포함한다. 피연산자가 64개를 넘거나 정확한 대응이 없으면 기존 범위 단위 검사를 쓴다.
- [Wasm 본문](compiler/backend/wasm/float_leaf.mbt)은 선택한 모든 경로에서 공통으로 읽는 값부터 검증한다. 분기 뒤에는 필요한 범위를 먼저 열고 이미 열린 범위의 새 피연산자도 한 번 검사한다.
- [세 갈래의 비정상 분모 검사](../lib/tests/pulmu-replay.mjs)는 짧은 분기에서 읽지 않는 비정규 수·신호 NaN과 실제 나눗셈에서 읽는 비정규 수·조용한 NaN·신호 NaN·무한대·범위 밖 유한값을 구분한다. 단독·공유의 완료량, 예산별 이탈과 참조 상태를 대조한다. [A01 재생과 실주행 계수](PROGRESS.md#cycle-fields-280)에는 별도 효과가 없었다.

### 서로 다른 보폭의 페이지 경계

- [배열 분석](compiler/optimize/array_walk.mbt)은 AMD64 Region SSA의 `loopBodies="window"`에서 각 배열의 양수·음수 보폭을 보존한다. 기존 포인터 순회는 공통 보폭 조건을 유지한다.
- [Wasm 본문](compiler/backend/wasm/loop_window.mbt)은 권한과 수명, 물리 별칭을 먼저 확인하고 배열마다 마지막 유효 시작 주소를 포함한 반복 수로 제한한다. 같은 페이지 안의 유효한 범위만 묶는다.
- [단위 검사](compiler/optimize/loop_body_wbtest.mbt)와 [재생 검사](../lib/tests/pulmu-replay.mjs)의 `mixed.stride`에서 12·4바이트 보폭, 양쪽 경계와 역행, 중복 매핑, 단일·복합 읽기 분할 직전의 CPU와 쓰기 및 재개 결과를 대조한다. [측정 조건과 별칭 비용](PROGRESS.md#mixed-strides-275)을 함께 확인한다.

### 분할 루프의 공개 진입점

- [공통 블록 탐색](compiler/optimize/array_walk.mbt)의 `close_trips`가 같은 페이지에서 분기 없는 연속 블록을 최대 4개 찾는다. 합친 루프의 [Region SSA 증명](compiler/optimize/loop_body.mbt)이 성립한 경우만 헤더를 교체한다. 개별 진입점과 각 PC의 가정은 보존한다. 합친 길이와 추가 명령 수의 한도는 각각 192다.
- [단위 검사](compiler/optimize/loop_body_wbtest.mbt)에서 헤더 순서 변경, 잘못된 간선과 지원 범위 밖의 SSE 나눗셈을 확인한다. [실행 검사](../lib/tests/pulmu-moonbit.mjs)에서는 헤더와 두 중간 진입점, 예산 1~33, 두 종류의 메모리 접근, 분할 읽기·쓰기와 충돌에 대한 정밀 복구를 확인한다.
- [재생 도구](../dev/bench-pulmu-cycle.mjs)에서 `--page-loop 0xec4c50 --lengths 155 --calculation stereo --loop-window --loop-baseline window`와 이전·현재 컴파일러를 사용한다. `--check-cuts`와 완료 횟수는 시간 측정과 나눈다. [보간 녹화 네 건](PROGRESS.md#split-entries-278)에서 경로 고정 Tier 2만 바뀌었다.

### 세 페이지의 중첩 호출과 반환

- [재생 명령](../dev/bench-pulmu-cycle.mjs)에서 `--nested-entry 0x569a20,0x9b73d0,0x569a92,0x56c0dd --lengths 111,132,153,178,199 --calculation bounds --memory shared`로 A01 `a01-diag15-b/segments/022.json` 등을 비교한다. 단독은 `exclusive`, 한 순환은 `--limit 1`, 중간 이탈은 `--rounds 0 --warmup 0 --check-cuts`로 나눈다.
- [호출 구동기](bench/cycle.mjs)가 원래 진입 PC와 두 호출에 해당하는 세 개의 T1 모듈, 중간 반환 PC를 확인한다. 범용 T2는 실제 T1 전이에서 선택한다. [직접 구현의 검사](bench/calculation.mjs)는 호출·반환 PC와 분기별 명령 수, 각 읽기·쓰기와 물리 별칭을 확인하고 단일 순환과 묶음 실행에서 참조 프레임과 모든 페이지를 대조한다.
- [합성 검사](../lib/tests/pulmu-replay.mjs)의 `a third baseline page`에서 중간 반환이 잘못된 경우와 3개 페이지를 구분할 수 없는 경우도 거부한다. [기준 측정과 제외 조건](PROGRESS.md#bounds-281)을 따른다.

### 여러 갈래의 호출 순환

- PE32의 `jit.fpFunctions="regions"`는 [기존 호출 루프](compiler/optimize/float_cycle.mbt) 외에 Tier 1 관측에서 선택한 [다중 경로 영역](tier2/trace/hot_path.mbt)도 사용한다. 후보 블록 안에서 호출 지점별 반환 주소 스택과 경로별 실제 명령 수를 복원한다. 단일 복귀 대상이 알려진 외부 호출에도 실제 복귀 주소 검사를 남긴다.
- 경로와 상태를 증명하지 못하면 기존 정밀 레이블을 유지한다. 별도 진입점이나 변경된 호출 규약이 필요하지 않다. [브로커](../lib/tests/pulmu-workers.mjs)에서는 일반 생성과 완료 계수를 구분하고 잘못된 모드의 활성화를 막는다.
- [세 페이지 재생](#세-페이지의-중첩-호출과-반환)에 `--compare-runtime`과 `--cycle-pass regions`를 더한다. 별도 실행에서 `--count-functions`와 예산별 이탈, [인위적으로 바꾼 반환 주소](../lib/tests/pulmu-replay.mjs)에서 유지된 PC·명령 수·쓰기 상태를 확인한다. [첫 진입점의 적용 실패](PROGRESS.md#weighted-cycles-283)도 기록한다.

### 호출 직후부터 시작하는 중첩 순환

- [세 페이지 순환](#세-페이지의-중첩-호출과-반환)을 `--nested-entry 0x56c0dd,0x569a20,0x9b73d0,0x569a92 --lengths 111,113,132,153,178,180,197,199 --calculation bounds`로 실행한다. 네 PC를 실행 순서대로 넘긴다. [원래 기준과 호출자 기준의 결과](PROGRESS.md#bounds-latch-285)를 분리한다.
- [전이 선택](bench/hot-path.mjs)은 같은 페이지 안의 분기를 거쳐 처음 나간 페이지의 도착 PC와 실제 진입 수를 사용한다. [직접 Wasm](bench/bounds.wat)은 호출 결과를 프레임에서 읽고 다음 반환에서 멈춘다. 모든 단계의 페이지 주소와 연산 범위를 검증한 뒤 순환마다 분기 길이와 결과를 대조한다.
- `--cycle-pass regions`의 시간과 완료 계수를 따로 구한다. [세 모듈 합성 검사](../lib/tests/pulmu-replay.mjs)는 양쪽 시작 PC, T1의 호출·복귀 4회, 같은 유효 작업량과 예산별 재개를 확인한다.

### 실제 쓰기 범위와 인라인 반환 뒤의 경로

- [중첩 호출 순환](#여러-갈래의-호출-순환)과 [호출자 진입](#호출-직후부터-시작하는-중첩-순환)에 `--cycle-pass writes`와 `--cycle-pass feasible`을 적용한다. `writes`는 [스택 별칭 검사](compiler/optimize/leaf_pages.mbt)에서 하나의 스택 구간만 쓸 때 모든 반환 경로의 4바이트 저장을 덮는 구간을 사용한다. 매핑·권한·세대 검사와 시간순 저장값 전달은 전체 범위에서 유지한다.
- `feasible`은 [선택 경로](compiler/optimize/float_cycle.mbt) 안의 호출 직후에 실제로 계산한 PC가 알려진 후속 블록의 상수일 때 도달할 수 없는 분기를 버린다. 최대 20개 대안을 시도하고 한 경로 384명령, 후보 한 번의 분석에 2,048명령 방문 제한을 유지한다. 증명에 쓰인 조건과 동적 복귀 주소를 계속 검사한다.
- [단위 검사](compiler/optimize/float_cycle_wbtest.mbt)와 [세 페이지 실행](../lib/tests/pulmu-replay.mjs)의 `weighted PE32`는 한 경로에서만 확정되는 분기, 같은 주소와 다른 가상 주소를 통한 물리 별칭, 1바이트·한 워드 겹침과 경계 직후 읽기, 변경한 RET, 매 명령 예산에서 참조 상태를 대조한다. [독립 재생과 조건별 완료 수](PROGRESS.md#bounds-feasible-288)를 함께 확인한다.

### 중첩 호출과 실주행 시작점

- [같은 컴파일러의 두 설정](PROGRESS.md#bounds-games-288)으로 A01 고정 입력 4쌍과 비교 전후 실행에서 속도·거리 161시점, 조향 뒤 화면, 메뉴 복귀와 종료를 확인했다. 추가 실행은 [카메라 기준](../dev/compare-trackmania.mjs)과도 일치했다. 헬테이커는 첫 퍼즐 뒤 두 키의 누름·해제, 다음 표시와 이동 확인을 분리했다. 중첩 호출의 실주행 이득은 확정하지 않았다.

### 같은 순회를 CALL·함수 진입·반환 지점에서 시작

- [순환 비교](../dev/bench-pulmu-cycle.mjs)에서 [객체 순회 입력](#객체-순회와-x87-호출을-한-루프로-실행)에 `--cycle-pass feasible --cycle-baseline pinned`를 사용한다. 시작점 옵션을 생략하면 반환 직후, `--caller-entry 0x9cec52,0x9b73d0,0x9cec60`은 CALL을 포함한 블록, `--callee-entry 0x9b73d0,0x9cec60`은 스택에 인자와 복귀 주소를 넣은 직후부터 같은 횟수의 판정을 완료한다. `--cycle-baseline retry`는 이전 호출자 결합과 비교한다. 같은 패스를 두 컴파일러에서 비교할 때는 `--compare-runtime`에 두 번째 빌드를 준다.
- [함수 진입](bench/cycle.mjs)은 녹화 전체에서 지정한 호출자로 복귀하는 연속 구간을 찾는다. [준비 실행](bench/replay.mjs)은 시간 측정에 선택한 명령 길이·묶음 상한과 독립적으로 그 구간을 Tier 1으로 실행해 실제 전이와 복귀를 수집한다. 단일 순환 길이 512명령 제한과 외부 입력 경계는 유지한다. 관측한 복귀 횟수와 실행기의 일반 정책을 확인하고 수동으로 RET 간선을 주입하지 않는다.
- [직접 본문](bench/sweep.wat)은 이미 적재된 인자로 첫 벡터를 계산한다. [확인용 실행](bench/calculation.mjs)은 CALL 명령과 복귀 위치, 양쪽 반환 결과, 순서와 최종 상태를 대조한다. [회귀 검사](../lib/tests/pulmu-replay.mjs)의 `resume at the callee`는 짧은 첫 예산, 바뀐 반환 주소, 존재하지 않는 복귀 위치와 묶음 상한 변경을 포함한다. [세 진입점별 재생과 시간](PROGRESS.md#sweep-entries-290)을 함께 확인한다.

### 호출자 분기에서 닫히는 공개 진입점

- [경로 열거](compiler/optimize/float_cycle.mbt)의 `feasible`은 관측한 경로에서 CALL·RET 자체로 순환이 끝나지 않아도 실제 CALL을 거쳐 대기 중인 반환이 모두 해소된 뒤 진입점으로 분기하면 그 경로를 다룬다. 한쪽은 즉시 진입점으로 돌아가고 다른 쪽은 추가 블록을 지나는 분기도 구분한다. 실제 PC와 선택한 경로의 예산을 확인하기 전에는 결과를 공개하지 않는다.
- [IR 검사](compiler/optimize/float_cycle_wbtest.mbt)는 미복귀 호출, 다른 목적지와 길이가 다른 두 경로를 확인한다. [실행 검사](../lib/tests/pulmu-replay.mjs)의 `a weighted CALL leaves`는 0~3회 처리한 뒤 호출자의 종료 조건을 강제한다. 최종 이탈량과 PC, 참조 CPU 상태와 각 메모리 페이지를 대조한다. [실제 94회 비교](PROGRESS.md#caller-latch-291)는 같은 `--caller-entry`와 `--cycle-pass feasible --cycle-baseline feasible`로 두 빌드를 사용한다.

### 중첩 루프에서 이탈할 때 복원하는 정수 플래그

- [계산식 추출](compiler/optimize/leaf_recovery.mbt)은 모든 반환 경로에서 산술 플래그 6개를 모두 만들고 이전 플래그를 읽지 않는지 확인한다. 경로마다 SSA 번호가 달라도 연산과 입력 위치가 같으면 식을 공유한다. 부작용이나 새 예외가 가능한 계산은 옮기지 않는다. 이미 읽은 값과 분기마다 달라지는 값은 최대 네 개까지 보존한다.
- [Wasm 생성](compiler/backend/wasm/float_leaf.mbt)은 `--cycle-pass restore`에서만 이 복원식을 시도한다. 결과 저장과 세대 검사가 끝난 뒤 입력을 확정한다. 다음 순환 준비 중 임시값이 바뀌어도 확정한 로컬은 덮어쓰지 않는다. 첫 순환이 실패하면 원래 플래그를 유지한다. 완료한 순환이 있으면 정밀 경로 합류와 무효화 양쪽에서 [공통 플래그 생성기](compiler/backend/wasm/region_flags.mbt)를 사용한다.
- [IR 검사](compiler/optimize/float_cycle_wbtest.mbt)는 일부 경로의 이전 CF 의존성과 가드 사용을 거른다. [실행 검사](../lib/tests/pulmu-replay.mjs)의 `weighted PE32`는 실제 저장 뒤 코드 세대를 바꾸고 다음 순환의 읽기 실패도 강제한다. PC·완료량·플래그·x87·메모리와 재개 결과를 확인한다. [A01 독립 재생](PROGRESS.md#deferred-eflags-289)에서는 같은 빌드의 `feasible`을 대조군으로 쓴다.

### x87 순환에서 각 입력에 허용되는 지수 범위

- [역순 분석](compiler/optimize/leaf_bounds.mbt)은 정적 증명이 필요한 연산마다 0이 아닌 결과의 최소 격자와 절댓값 상한을 입력으로 거슬러 올라간다. 합·차는 한 비트의 여유를 두며 곱은 두 피연산자가 동시에 한계에 올 수 있다고 가정한다. 같은 값의 사용처가 여럿이면 모두 만족하는 교집합을 쓴다. FABS·FCHS는 크기를 유지한다. 증명할 수 없는 식에서는 기존 검사로 돌아간다.
- [입력 검사](compiler/backend/wasm/float_leaf.mbt)는 `--cycle-pass ranges`에서 이 분석을 쓴다. ±0을 따로 허용하고 비정규·무한·NaN은 거른다. 배정밀도 원본은 정확한 왕복이 가능한지 검사한다. 결과 검사로 안전성을 확보하던 곱과 나눗셈은 입력 크기를 완화해도 결과의 0·최소 정상값·범위 밖 반올림을 계속 구분한다.
- [IR 검사](compiler/optimize/float_cycle_wbtest.mbt)의 `binary32 proof`는 같은 값의 여러 용도와 미지원 값의 전파를 검사한다. [실행 검사](../lib/tests/pulmu-replay.mjs)의 `x87 input bounds`는 두 메모리 방식에서 제곱과 나눗셈의 경계 안팎을 바꾸고 이탈 이유, 완료량, 저장 전 상태와 Tier 0 재개 뒤의 프레임·메모리를 참조 실행기와 대조한다. [실제 입력 비교](PROGRESS.md#input-bounds-293)는 같은 컴파일러의 `--cycle-baseline feasible`을 쓴다.

### CALL 진입과 RET 확정 시점 분리

- [순환 선택](compiler/optimize/float_cycle.mbt)의 `--cycle-pass continuation`은 공개 CALL 블록에서 진입해 중첩 깊이가 0으로 돌아오는 RET와 실제 반환 PC를 검사한다. 반환 후의 호출자 분기는 다음 판정의 입력이다. 관측 경로들이 같은 반환 지점을 공유하고 [호출자 준비 코드](compiler/optimize/float_prefix.mbt)를 합칠 수 있는 경우만 적용한다. 다른 경로에서는 `ranges`와 같은 분석을 쓴다.
- 첫 진입은 이미 준비된 레지스터를 사용한다. 두 번째부터는 호출자 쪽 경로를 선택한 뒤 해당 경로의 실행량을 더한다. [진단용 계수](compiler/backend/wasm/arm_counts.mbt)는 첫 회·후속 회와 분기별로 실제 완료한 명령 수를 사용한다. 가능한 길이를 20개 이내로 표현할 수 없으면 길이별 계수만 생략한다.
- [IR 검사](compiler/optimize/float_cycle_wbtest.mbt)는 분기 합류와 길이가 다른 두 호출자 경로를 검사한다. [실행 검사](../lib/tests/pulmu-replay.mjs)의 `a weighted CALL leaves`와 `a weighted two-page caller`는 바로 종료하는 경우, 여러 번 돈 뒤 종료하는 경우, 짧은 예산과 계수의 합을 확인한다. [A01 재생](PROGRESS.md#commit-at-ret-294)은 동일한 CALL 진입점과 메모리 입력으로 `--cycle-baseline ranges`와 `--cycle-baseline retry`를 따로 비교한다.

### DLL 녹화와 REP STOSB의 중단 경계

- [A01 녹화](../dev/graphics-targets.mjs)의 기존 고정 주행에 `--record-pulmu --record-image d3d9.dll --record-page 0xa92e --record-stride 2048`을 더한다. 이미지 이름과 상대 위치로 고른다. 녹화 구간에서만 실행 예산을 나눠 슬라이스 중간의 DLL 진입도 찾는다. 한 구간에 들어가기 전의 작업을 다시 실행하지 않는다. 녹화와 추적은 시간 비교에서 끈다. 개인 녹화는 커밋하지 않는다.
- [순환 재생](../dev/bench-pulmu-cycle.mjs)에 `--page-loop 0x6790a92e --calculation fill --lengths 1 --limit 4096 --memory shared --byte-fills`와 해당 로컬 녹화를 준다. PC는 실제 녹화에 맞춘다. `--check-cuts --rounds 0 --warmup 0`으로 모든 예산을 따로 검사하고 `exclusive`에서도 반복한다. 재생 대조군은 개별 바이트로 유지한다. 실험은 비교 쪽의 준비된 T1·일반 T2·경로 고정 T2 모두에 적용한다.
- [실행기](runtime/js/paged.mjs)는 자동 패스가 활성화된 PE32의 T1 페이지와 병합 영역에 범위 쓰기를 요청한다. 단일 명령 안에서 수천 바이트를 써도 T2가 요구하는 다음 진입 표본은 거의 늘지 않는다. [브로커](tier1/baseline/broker.mjs)는 이 요청을 기존 페이지와 별도 키로 관리한다. T2와 64비트 요청은 기존 설정을 유지한다.
- [직접 구현](bench/fill.wat)은 평탄한 ES와 순방향 PE32, 충분한 ECX, 쓰기 가능한 매핑을 검사하고 페이지별로 채운다. 한 바이트가 한 역방향 간선인 부분만 비교한다. 마지막 완료, 보호 페이지 예외, 코드 변경과 동시 쓰기의 처리는 일반 실행기에 남는다.
- [생성기](compiler/backend/wasm/string_fill.mbt)는 첫 바이트에서 기존 주소 변환·권한 검사·잠금과 커서 갱신을 거친다. 나머지는 물리 페이지 끝, 게스트 커서 경계, 남은 횟수와 명령 예산, 공유 쓰기 공개 간격의 최솟값으로 제한한다. 코드 별칭이면 첫 쓰기 직후 중단한다. [검사](../lib/tests/pulmu-replay.mjs)는 생성된 `memory.fill` 직전의 범위·잠금과 최대 크기를 확인하고 참조 CPU와 대조한다. i386·AMD64와 주소 크기 변경, ES 기준값, 방향, 0회, 상위 비트, 순환, 보호 페이지와 재개를 포함한다.

<a id="pass-selection"></a>

### 함수별 분석 예산과 생성 결과 확인

- 브라우저의 `tier2: "auto"`와 [벤치마크](../dev/bench-cpu.mjs)의 `auto`는 비동기 Tier 1의 전이와 반복을 사용한다. `tier2: true`와 `loop`, `paths`는 독립 대조군이다. 일회성 진입은 승급하지 않는다. 반복되는 내부 루프는 그 루프의 카운터로 판단한다.
- [요청](tier2/specialize/function-options.mjs)에 버전, 분석 예산, 선택 이유를 담는다. [브로커](tier1/baseline/broker.mjs)와 [컴파일러](runtime/js/optimize.mjs)는 명시적 실험이나 공유 페이지 요청과의 혼용을 거부한다. [IR 선별](tier2/specialize/selection.mbt)은 일반 경로를 기본으로 두고 PE32 닫힌 x87 호출 순환은 `resident` 또는 중첩·긴 경로와 가중 그래프의 `feasible` 증명을 시도한다. AMD64 단일 루프는 읽기와 쓰기가 있고 호출·복귀·x87이 없을 때 `window`를 검토한다. 각각 기존 증명과 가드, 공개 진입점과 복구 코드를 쓴다. 실패한 호출 특수화는 일반 경로로 제한하고 전용 루프의 증명 실패는 설치하지 않는다.
- Wasm의 `pulmu:passes` 사용자 정의 섹션은 버전·예산·IR 속성·시도·생성한 구성의 5바이트다. [설치](runtime/js/paged.mjs) 직전에 요청과 대조한다. [워커 검사](../lib/tests/pulmu-moonbit.mjs)의 `automatic path requests`는 실제 워커 응답에 다른 예산을 돌려주는 반례를 포함한다. `a private self loop`는 짧은 예산으로 빠진 경우의 실행량과 CPU·메모리를 확인한다.
- [독립 재생](../dev/bench-pulmu-cycle.mjs)에 `--auto-passes`를 더해 같은 컴파일러의 일반 T2와 비교한다. A01에서는 기존 닫힌 경로·가중 호출 그래프를, 헬테이커에서는 `--loop-profile`로 선택한 실제 역방향 간선을 고정한다. `--check-cuts --rounds 0 --warmup 0`으로 중단·복귀를 별도 검증한다. 이 비교에서 후보와 입력은 고정되어 있으므로 [실제 선택 빈도와 비용](PROGRESS.md#selector-300)은 앱에서 따로 확인한다.

<a id="pass-costs"></a>

### 전이 실측과 추가 패스의 수익성

- [실행 시간](runtime/dispatch/timing.mbt)과 [표본](tier2/promotion/trial.mbt)은 기존 T1 시계 구간을 쓴다. 8,192명령 이상, 시작점의 실행량이 1/8 이상, 정상 종료로 같은 다음 PC가 여덟 번 이상 나온 구간만 전이 가격에 쓴다. 3개 이상 구간의 중앙값을 원래 T1과 목적지가 그대로일 때만 쓴다. 중간 호출도 포함하는 왕복 시간이라 양쪽 끝의 값을 더하지 않는다. 짧은 구간·다른 대상·표본 부족은 구조 추정치로 처리한다.
- [승급 판단](tier2/promotion/budget.mjs)은 기존 연결을 유지하는 선택, 일반 경로, 추가 증명이 필요한 구성의 순이익을 비교한다. 관측한 분기 방향, 유효 읽기·쓰기 검사 수, 완료한 블록 길이, 반환 목적지와 반복 횟수를 사용한다. 한 T1 본문 내부의 호출은 디스패치 절감액이 0이다. 완성된 구성이 없으면 추가 절감도 0이다.
- 요청 시 워커 점유, 예상 설치 지연, 다른 구독과의 경합을 추정하고 도착 시 실제 카운터 차이로 남은 양을 다시 계산한다. 대기열 시간은 게스트 경과에서 다시 빼지 않는다. [기존 본문과 실제 겹치는 전이](tier2/promotion/candidates.mjs)에 대해 추가 이득과 코드 증가량을 검사한다. 시간 추정은 구성과 크기별로 제한한다. `promoteAfter`로 단일 루프의 승급을 강제로 지정한 검사는 비용 선별을 분리한다.
- [정책·브로커 검사](../lib/tests/pulmu-workers.mjs)의 `automatic promotion prices`와 [실행 검사](../lib/tests/pulmu-moonbit.mjs)의 `private path admission`, `a private worker cannot`, `a growing handoff`, `newly observed successors`에서 시계 호출 수, 늦은 응답, 순서 역전, 더 큰 후보가 유리하거나 불리한 경우, 코드 변경과 무효화를 확인한다.
- [고정 주행 비교](../dev/compare-trackmania.mjs)는 `--selection` 뒤에 네 정책의 보고서를 실행 순서대로 받는다. A `worker`, B `promote`, C `paths`, D `auto` 순서로 정의해 ABDC·BCAD·CDBA·DACB를 한 묶음으로 실행한다. 같은 빌드와 앱 데이터, 고정 입력과 161개 HUD 표본, 추적 해제와 정상 종료를 요구한다. B와 D를 먼저 비교하고 설치 누락도 표본에 포함한다.

<a id="private-first-exit"></a>

### 짧은 시작 블록의 비용과 바뀐 첫 분기

- [승급 표본](tier2/promotion/trial.mbt)은 8,192명령 이상 구간에서 시작 블록이 1/8 미만이면 일반 등급을 부여하지 않는다. 별도로 같은 다음 PC에 8회 이상 도달하고 매 방문에서 평균 1명령 이상 직접 실행하며 한 순환이 평균 256명령 이하인 구간을 기록한다. [디스패처](runtime/dispatch/timing.mbt)는 최소 세 구간의 중앙값을 같은 T1과 전이에만 적용한다. 전체 구간의 비용을 포함하므로 블록 한 개의 절감량으로 해석하지 않는다. T2의 `trialWork`는 평가에 채택한 명령 수다.
- [경로 설치](runtime/js/paged.mjs)에서 열린 경로의 첫 블록 직후 기존 T1의 다른 공개 진입점으로 나가면 [간선 표본](runtime/dispatch/account.mbt)을 사용한다. 같은 이탈 길이와 목적지가 8회 연속이고 기존 코드와 소유자가 그대로이며 T2에 없는 경로일 때만 원래 진입을 복원한다. 닫힌 순환과 첫 블록보다 길게 실행한 경로는 대상에서 제외한다.
- [실행 검사](../lib/tests/pulmu-moonbit.mjs)의 `an open path`는 i386과 AMD64에서 같은 초기 상태와 분기 변경으로 기존 정책과 자동 복원을 비교한다. `first-block exit votes`는 확인 길이·목적지·바인딩·추적 유무를 바꾼다. 짧은 순환은 `short recurring head`와 [표본 단위 검사](tier2/promotion/trial_test.mbt)에서 주소·표본 길이·대상 변경을 대조한다.

<a id="pass-evidence"></a>

### 실행 표본과 다음 선택

- [경로별 근거](tier2/promotion/feedback.mjs)는 제안 시점의 시작 오프셋·상대 목적지·입력 페이지 키·공개 후보 순서·분기 방향을 대조한다. 페이지당 최대 16건이다. 이력은 스케줄링에만 쓰며 코드 설치의 근거로 쓸 수 없다. 실제 복구가 앞의 실행 표본보다 우선한다.
- [분석 비용](tier2/promotion/budget.mjs)에서 손해를 본 구성의 실행량이 두 배 미만이면 추가 패스를 보류하거나 현행 본문을 유지한다. 짧은 실제 예산이나 일시적 가드 한 번은 손해 판정에서 제외한다. 표본에서 준비·복구 비용을 회수하고 성공 횟수가 더 많으면 [같은 워커 우선순위](runtime/js/scheduler.mjs) 안에서 1ms까지 앞당길 수 있다. 기존 8ms 상한·실행량·예상 절감액은 유지한다.
- [워커 검사](../lib/tests/pulmu-workers.mjs)의 `private feedback`, `a paid private version`, [실행 검사](../lib/tests/pulmu-moonbit.mjs)의 `private trials report`와 `an open path`가 양방향 재평가와 실제 프레임, 메모리, 복원을 대조한다. 추적의 `passRequested`, `passResponses`, `passLinked`와 대기·워커·연결 시간은 CPU 구독별 누적값이다. 공유 작업의 총 CPU 시간은 스케줄러의 작업별 결과와 구분한다.

<a id="poll-restart"></a>

### 64명령마다 세대를 재확인하는 짧은 순환

- [연결 정보](runtime/dispatch/links.mbt)의 47번 비트는 자동 정책에서 설치된 T2만 사용한다. 시간 측정을 꺼도 동일하다. [공통 디스패처](runtime/dispatch/dispatch.wat)는 세대 검사 때문에 실제 예산을 64명령으로 제한했고, 완료한 명령이 있고, 예산 부족(24)으로 **같은 공개 PC**에서 재개할 때만 연결을 계속한다. 다음 호출 직전에 기존 세대 확인을 거친다. 실제 잔여 예산이 64 이하일 때, 0명령, 다른 PC, 가드 실패나 예외는 기존 이탈을 유지한다.
- [실행 검사](../lib/tests/pulmu-moonbit.mjs)의 `private poll restarts`는 i386·AMD64의 0~200명령 예산과 마지막 분기, 잘못된 데이터 주소에서 CPU 프레임과 메모리를 참조 실행기와 대조한다. `a private poll tail`은 변경된 세대에서 추가 반복이 없는지, 2명령밖에 남지 않은 경우 진행 없이 예산 이탈을 보존하는지 확인한다. `private trials report`에서 7명령 및 8명령 루프의 손실 판정과 복원, `a private self loop`에서 11명령 보간의 처리량을 확인한다. 추적 시 `pollRestarts`는 일반 예산 이탈을 세대 확인으로 전환한 횟수다.

<a id="auto-ret"></a>

### 자동 선택에서 RET 직후로 확정 위치 옮기기

- [정적 선별](tier2/specialize/selection.mbt)은 확장 예산의 가중 그래프에서 첫 블록이 직접 호출로 끝나고 피호출자와 복귀 PC가 모두 들어 있을 때만 재합류를 검토한다. 블록 수와 x87·복귀 조건을 유지한다. [호출 순환 분석](compiler/optimize/float_cycle.mbt)의 `commit_at_ret`은 기존 `feasible` 산술 규칙에서 확정 위치만 바꾼다. 수동 `continuation`의 수치 특수화와 구분한다.
- [생성 결과](compiler/backend/wasm/region.mbt)에서 실제 재합류를 증명해야 `applied: continuation`을 기록한다. `tried`와 달라도 `feasible`이나 일반 경로만 설치할 수 있다. 관측한 복귀 주소를 정적 증명에 사용하지 않는다.
- [재생 도구](../dev/bench-pulmu-cycle.mjs)에 `--compare-runtime DIR --auto-passes --auto-baseline --caller-entry BLOCK,CALLEE,RETURN`을 주면 두 컴파일러에 동일한 승급과 구성 요청을 보낸다. `--check-cuts --rounds 0 --warmup 0`에서 각 명령 경계와 재개를 검증하고 시간은 별도로 잰다. [독립 검사](../lib/tests/pulmu-replay.mjs)의 `automatic pass selection`은 같은 입력의 CALL 및 복귀 위치와 AMD64 루프를 비교한다.

<a id="pass-commits"></a>

### 승급된 본문과 특수화한 계산의 완료 횟수

- [재생](../dev/bench-pulmu-cycle.mjs)에서는 `--auto-passes --count-auto --rounds 0 --warmup 0`으로 판정·보간의 완료를 센다. 게임은 `--trace-pulmu`의 자동 정책에서만 요청한다. [브로커](tier1/baseline/broker.mjs)가 카운터가 있는 요청을 일반 실행과 분리하고 [생성기](compiler/backend/wasm/region.mbt)가 성공 시점의 기존 카운터를 연결한다. 시간 비교에서는 두 옵션 중 `--auto-passes`만 사용한다.
- [실행 결과](runtime/js/paged.mjs)의 `functionCommits`는 본문이 빠른 경로로 끝낸 반복 수다. 0과 카운터가 없는 경우를 구분한다. 여러 진입점이 본문을 공유하면 스레드와 본문 번호마다 한 번만 센다. x87에서 `functionPaths`가 있으면 시작·준비·분기별 완료와 각 가드의 이탈도 보존한다. 계측을 켜면 생성된 코드와 실행 시점이 달라진다.
- [권한 정보가 있는 경우와 없는 경우](../lib/tests/pulmu-moonbit.mjs)의 `a private self loop`는 같은 루프에서 권한 태그 제공 전·후·해제 뒤의 완료 수, 명령 수, 프레임과 쓰기를 각각 대조한다. [고정 재생](../lib/tests/pulmu-replay.mjs)의 `automatic pass selection`은 계측 전후의 구성·중단 위치, [워커 검사](../lib/tests/pulmu-workers.mjs)의 `automatic budgets`은 서로 다른 요청의 공유 방지를 확인한다.

<a id="ht-queues"></a>

### 헬테이커 초기화 중 승급과 비동기 컴파일 구분

[헬테이커 벤치마크](../dev/bench-helltaker.mjs)에서 `--trace-pulmu`를 켜면 [화면 관측](../dev/helltaker-frames.mjs)의 `pulmu.json`에 첫 화면·입력 안내·첫 대화·첫 퍼즐의 `milestones`가 남는다. 각 장면의 표시 시각과 표본 수집 시각을 따로 기록한다. 한 번의 브라우저 평가에서 `stats.compilationByTier`의 대기열 합계, `stats.pool`의 승급과 폐기 시간, `threads`의 설치·복원 결과를 수집한다. 워커와 스레드의 병렬 시간은 서로 겹친다. 장면 차이에는 같은 출처의 누적값만 사용한다. 전체 함수 표본이 도착한 시점의 `pulmu-start.json`과 `pulmu-start-costs.json`은 별도로 본다.

<a id="pass-history"></a>

### Tier 3에서 선택 결과를 읽는 조건

- [파일별 요약](tier3/profile/selection.mjs)은 `tier2: "auto"`에서만 기존 IndexedDB의 `profiles` 저장소를 사용한다. 앱과 모듈의 식별자, 실행 파일 기준 페이지 RVA와 코드 키, CPU 컴파일러 식별자, 실행 폭·메모리 최대 크기·공유 규약을 대조한다. 프로필 형식은 `passes/1`이다. CPU 프레임과 절대 주소, 게스트 데이터, Wasm은 저장하지 않는다.
- 한 파일 안의 실행 창을 8개까지 확인한다. [페이지 레지스트리](runtime/js/pages.mjs)는 구독한 프로세스의 실제 매핑과 실행 파일의 최초 입력을 바이트 단위로 대조한다. 의존 페이지 키와 후보 라벨·분기 편중도는 우선순위에만 영향을 준다. 기존 설치 시점의 전체 코드 바이트·권한·세대와 실행 가드 검사를 유지한다.
- 성공·실패·표본 수와 워커·준비·복구 비용을 보관한다. 순이익은 다시 계산한다. 7일 이내의 기록만 사용하고 페이지마다 최근 16개 후보, 기존 저장소 전체에서 최대 2,048개 페이지를 유지한다. 기록을 읽을 수 없거나 형식이 틀리면 현재 실행 관측만 사용한다. 같은 PC라도 분기 분포나 후보 구성이 달라지면 다시 학습하며 현재 실행의 판정을 우선한다.
- [검사](../lib/tests/pulmu-moonbit.mjs) `private choices replay`와 `a new automatic CPU`는 재배치·다른 매핑·실행 창 잘림·코드 변경·컴파일러 변경·지연 응답·오류 및 i386과 AMD64에서 이익 우선 → 손실 억제 → 새 빌드 재평가를 실행한다. 상세 추적의 `passReused`는 저장한 조건과 일치한 후보 평가 횟수, `passReusedLosses`는 그중 복원·가드 실패가 있었던 평가 횟수다. `passPreferred`는 이번 실행 관측까지 포함해 이익을 인정한 실제 요청 수다.

<a id="choice-replay"></a>

### A01에서 선택 기록만 재사용하기

[실행 도구](../dev/graphics-targets.mjs)에 `--tm-roundtrip --tm-fixed-step --tm-engine auto --tm-reuse-choices --out DIR`를 준다. 진단용 실행에만 `--trace-pulmu`를 추가한다. `DIR/training`의 첫 실행을 정상 종료한 다음 같은 출처의 새 문서와 CPU로 다시 주행한다. 두 번 모두 `history.profiles`와 `history.choicePages`가 같은 양수이고 코드 모듈·팩·팩 바이트는 0이어야 한다. 첫 실행의 게임 메모리나 저장 파일은 인계하지 않는다.

[검사 도구](../dev/compare-trackmania.mjs)의 `--check-reference DIR/tm.json`은 내장된 첫 실행 결과까지 재귀적으로 대조한다. 같은 실행 파일·설정·CPU 빌드와 161개 시점의 속도·거리를 확인하고 표본 자체를 재사용하면 거부한다. `--selection`을 사용하는 새 프로필 비교에서는 이력 인계가 있는 결과를 받지 않는다. [자동 검사](../dev/compare-trackmania.test.mjs)에 첫 실행의 누락, 다른 모드와 빌드, 섞인 프로필·모듈·팩을 넣는다.

<a id="entry-notice"></a>

### 자동 승급의 실제 설치와 실행량 구분

[고정 주행 도구](../dev/graphics-targets.mjs)에서 `--tm-engine auto`를 지정한다. [설치 통지](../dev/trackmania-clock.mjs)는 공개 진입점, 블록 수, 닫힌 경로 여부, 실제 적용한 구성, 크기와 페이지 시각을 남긴다. `--trace-pulmu` 없이 후보별 최초 설치와 재설치를 볼 수 있다. 설치가 없던 실행도 그대로 비교한다. 같은 지점의 반복 통지, 다른 공개 위치에서 겹치는 코드, 설치 이후 복원이나 실행 횟수는 서로 구분한다. 완료 횟수와 이탈 사유가 필요하면 상세 추적을 켠 별도 주행의 [완료 계수](#pass-commits)를 사용한다.

<a id="public-cycle"></a>

### 하나의 폐쇄 경로를 설치한 뒤 남은 Tier 1 왕복

- [후보 관리](tier2/promotion/candidates.mjs)의 `checkCoverage`는 자동 선택으로 진입점 하나를 공개한 직후, 해당 그래프에 포함된 두 라벨이 여전히 서로 다른 Tier 1에서 왕복하는지 확인한다. 공개한 진입점과 나머지 라벨을 구분한다. 이미 교체·복원한 소유자나 필요한 호출 대상이 없는 후보는 제외한다.
- [디스패처](runtime/dispatch/account.mbt)의 `publicCycle`은 두 연결 모두 상대를 안정적인 목적지로 확인한 경우에만 한쪽의 전이 표본을 다시 받는다. 기존 4,093회 주기를 쓴다. [실행기](runtime/js/paged.mjs)는 이후 같은 방향의 새 전이 통지가 왔을 때 두 소유자와 현재 공개 버전이 모두 유효하면 이전에 시도한 크기를 한 번 더 허용한다. 대기 작업과 중복하지 않으며 기존 8회 제한, 호출 대상·비용·설치 검사를 유지한다. `passWatched`와 `passReviewed`는 각각 새 관측 시작과 재평가 허용 횟수다. 설치 건수는 별도로 센다.
- [실행 검사](../lib/tests/pulmu-moonbit.mjs) `covered public pair`는 i386·AMD64의 실제 두 페이지를 왕복한다. 표본 7개, 충분한 표본, 한쪽을 교체한 경우와 자동 선택 해제를 대조한다. `growing handoff`는 두 요청의 워커·호출 스레드 시간을 각각 고정한다. 싼 앞부분과 분석에 100ms가 든 앞부분, 반대 순서와 일괄 응답, 페이지 무효화를 검사한다. [후보 검사](../lib/tests/pulmu-workers.mjs) `private graph can reconsider`는 소유자 변경·무효화·대기·방향 변경을 확인한다.

<a id="choice-misses"></a>

### 이전 실행과 조건이 달라진 후보 구분

[선택 이력 조회](tier2/promotion/feedback.mjs)는 현재 실행 판정이 없고 파일 이력이 있는 페이지에서 일치하는 행을 찾지 못하면 상세 추적에만 첫 차이를 센다. 공개 후보 쌍(`passOtherEdge`), 의존 페이지 위치·키 집합(`passOtherPages`), 후보 라벨 순서의 서명(`passOtherLabels`), 분기 편중도(`passOtherBias`) 순이다. 단위는 요청 전 평가 한 번이다. 파일을 읽지 못했거나 빈 페이지는 세지 않는다. [`profile misses` 검사](../lib/tests/pulmu-workers.mjs)로 페이지 순서만 다른 일치, 여러 조건의 동시 변경과 현재 실행의 판정 우선순위를 확인한다.

<a id="continuation-share"></a>

### 여러 호출자로 분산된 반환 표본

- [수익성 판단](tier2/promotion/budget.mjs)의 `direct-continuation`은 i386의 여러 페이지를 잇는 경로에서 선택된 RET 목적지가 없을 때만 추가 분석을 검토한다. 이미 선택한 앞 두 블록의 전이와 CALL 뒤 블록의 방문을 함께 사용한다. 직접 호출의 코드 창, 명령 수에 맞는 거리와 Tier 1의 저장 관측을 확인한다. 추가 절감량은 세 블록의 최소 빈도로 할인한다. 관측하지 못한 RET의 경계 절감은 더하지 않는다.
- 힌트로 RET 목적지를 만들거나 후보 라벨을 바꾸지 않는다. 실제 명령, 호출과 복귀 위치, 루프의 닫힘, x87 조건은 [워커](tier2/specialize/selection.mbt)가 다시 확인한다. 일반 경로만 생성하면 추가 점수는 0이다.
- [수익성 검사](../lib/tests/pulmu-workers.mjs)의 `hot direct continuation`에서 PE32 주소 순환, 틀린 호출 대상, 방문이 적은 복귀 지점, AMD64, 이전 손실과 강한 RET 관측 우선순위를 대조한다. [두 페이지 실행](../lib/tests/pulmu-moonbit.mjs)의 `sampled CALL and continuation`은 RET 표본을 끄고 실제 배치와 CPU 결과를 검사한다.
- [고정 주행 기록](../dev/trackmania-clock.mjs)은 기존 설치 통지에 한해 요청 이유 `reason`, 시도한 구성 `tried`, 결과 `applied`를 구분한다. `direct-continuation` 요청이 실제로 `continuation`을 설치했는지 확인한다. 통지가 없는 경우를 미설치나 실행 시간 0으로 해석하지 않는다.

<a id="selection-square-318"></a>

### 같은 빌드의 비동기 T1·제품 기본·기존 경로·자동 선택

- [헬테이커](../dev/bench-helltaker.mjs)에서 `--engine worker=worker=DIR --engine default=promote=DIR --engine paths=paths=DIR --engine auto=auto=DIR --measure 3 --rounds 4 --out OUT`을 쓴다. DIR은 같은 빌드, OUT은 새 결과 폴더다. 네 구성 각각 같은 프로필을 다시 쓰지 않게 실행한다. 첫 퍼즐, 왼쪽·아래 키 전달과 다음 표시, 위치 확인, 두 번 이동한 뒤 3초의 표시 횟수와 p95 간격을 비교한다.
- [A01](../dev/graphics-targets.mjs)에서 같은 DIR과 게임·설정·글꼴로 `--tm-roundtrip --tm-fixed-step --tm-engine MODE`를 쓴다. MODE는 A `worker`, B `promote`, C `paths`, D `auto`다. ABDC, BCAD, CDBA, DACB 순으로 매번 새 프로필과 결과 폴더를 사용한다. 실행 순서대로 16개 `tm.json`을 [비교기](../dev/compare-trackmania.mjs)에 `--selection`으로 넘긴다. 같은 SHA-256·실행 정책·새 프로필 여부, 실제 입력 틱, 161개 HUD 값, 종료를 검증한다. 설치가 빠져도 포함한다.
- 표본 단위는 브라우저 한 번이다. FPS는 160을 게임 시계 6.4초 구간의 실제 소요 초로 나눈다. 조향은 키 전달 시각을 해당 표시 간격 안에서 확인한다. 첫 이동, FPS 비율, p90, 조향과 종료 차이는 같은 라운드끼리 짝지어 판정한다. 각각의 실험 전후에 추가한 A 기준 실행은 쌍에서 제외한다. [헬테이커 결과](PROGRESS.md#ht-default-318)와 [A01 결과](PROGRESS.md#default-drive-318)에는 전체 시간순 결과를 보존했다.

<a id="series-320"></a>

### 반복 주행과 퍼즐 이동 뒤의 장시간 비교

- [헬테이커](../dev/bench-helltaker.mjs)에 `--engine default=promote=DIR --engine auto=auto=DIR --measure 20 --rounds 4 --out OUT`을 지정한다. 각 실행에서 새 프로필로 두 번 이동하고 20초 동안 표시 속도와 간격을 잰다. 같은 빌드와 새 프로필을 사용한 [짧은 비교](#selection-square-318)와 따로 집계한다.
- [A01](../dev/graphics-targets.mjs)에서 `--tm-roundtrip --tm-fixed-step --tm-openings 5 --tm-no-notices`와 `--tm-engine promote` 또는 `--tm-engine auto`를 쓴다. 첫 출발과 네 번의 재출발을 같은 프로세스에서 진행한 뒤 메뉴로 돌아가 정상 종료한다. BD, DB, BD, DB 순서대로 새 프로필을 시작한다. 설치 통지·상세 추적·카메라 추출은 끈다.
- `node dev/compare-trackmania.mjs --openings` 뒤에 실행 순서대로 여덟 개의 `tm.json`을 넘긴다. [비교기](../dev/compare-trackmania.mjs)의 `checkOpenings`가 모든 구간의 조향 틱과 키 전달 시각, HUD 161시점, 첫 구간과 마지막 구간, 재출발 시각과 틱의 증가를 확인한다. 중간 구간 누락·중복, 과거 기록 재사용, 빌드와 순서 차이도 [단위 검사](../dev/compare-trackmania.test.mjs)로 확인한다.
- 한 번 실행할 때 800프레임과 조향 50건을 모은다. 프레임 간격 p90과 조향 p90은 이 안에서 각각 계산한다. 재출발 시간을 제외한 주행 시간으로 FPS를 구하고 종료까지 걸린 시간도 비교한다. 같은 프로세스 안의 다섯 구간은 독립된 표본으로 세지 않는다. [세부 수치](PROGRESS.md#series-320)와 [별도 카메라·실행량 검사](PROGRESS.md#series-trace-320)를 구분한다.

<a id="pack-guard-325"></a>

### 빌드 검증에서 x87 수치 조건이 깨진 경우

`node --test lib/tests/pulmu-images.mjs`의 [AOT 검사](../lib/tests/pulmu-images.mjs)는 PE32와 AMD64 양쪽에서 한 명령과 23명령 예산을 쓴다. NOP 뒤 SP를 바꾸고 빈 x87 스택에서 매핑이 없거나 쓰기 가능한 곳으로 FSTP한다. [검증기](tier3/pack/verify.mjs)는 [실행기](runtime/js/paged.mjs)와 같은 재개 판정으로 남은 명령만 실행한다. 완료 수, 오류와 PC를 포함한 전체 프레임, 변경된 데이터까지 Tier 0과 비교한다. 한 명령 검사 뒤에 끝낸 ADD의 상수만 바꾼 본문은 23명령 검사에서 SP가 달라 실패해야 한다. [DLL 재현](PROGRESS.md#pack-guard-325)도 확인했다.

<a id="packed-325"></a>

### 배포 빌드의 경로별 자동 선택과 명시적 페이지 승급

- 빈 디렉터리 DIR에 `node lib/build.js --with-tests DIR`로 [DLL 팩까지 검증한 빌드](#pack-guard-325)를 만든다. `node lib/tests/pulmu-process.mjs DIR`과 `node lib/tests/pulmu-process-browser.mjs DIR`를 실행한다.
- [실제 워커 전송 검사](../lib/tests/pulmu-process-browser.mjs)는 번들에서 x86·x64 Windows 컨트롤의 반환값과 옵션을 생략한 브로커 요청을 모두 확인한다. 별도 실행기에서 페이지 승급, 영속 캐시와 DLL 코드의 실제 실행을 확인한 뒤 같은 프로필에 `tier2: false`를 전달한다. 이때 브로커 요청은 `false`, Tier 2 완료 명령은 0이어야 한다.
- [헬테이커](../dev/bench-helltaker.mjs)에 `--engine page=full=DIR --engine desktop=desktop=DIR --rounds 4 --measure 20 --out OUT`을 준다. [A01](../dev/graphics-targets.mjs)은 `--tm-roundtrip --tm-fixed-step --tm-no-notices`와 `--tm-engine full` 또는 `--tm-engine desktop`을 쓴다. 각 게임에서 BD, DB, BD, DB 순서로 새 프로필을 사용한다. 설치 통지, 상세 추적과 카메라 추출은 끈다.
- [실행 조건](../dev/bench-cpu.mjs)은 B가 명시적 `true`, D가 옵션 생략이다. 두 설정 모두 배포 파일을 그대로 사용한다. 빌드 해시, 실행 파일, 설정, 새 프로필과 매 프레임의 조향을 대조한다. [주행 검사](../dev/compare-trackmania.mjs)에 여덟 개의 `tm.json`을 순서대로 주고, `--check-reference`로 고정 속도·거리와도 비교한다. [이전 네 구성](#selection-square-318)과 [반복 출발](#series-320)은 코드 팩을 끈 측정이다.

<a id="mapping-interval-331"></a>

### 같은 물리 페이지 안에서 읽기 주소가 바뀌는 순환

- [조건](compiler/optimize/float_leaf.mbt)은 PE32의 한 순환에서 항상 검사하는 고정 쓰기 구간 하나다. [생성기](compiler/backend/wasm/leaf_pages.mbt)는 읽기가 처음 성공하면 실제 페이지와 쓰기가 겹치지 않는 쪽에서 허용되는 **읽기 시작 주소**의 하한과 폭을 저장한다. 다음 유효 주소는 32비트 순환 뒤에 검사한다. 두 주소가 같은 물리 페이지를 가리킬 수 있어 가상 페이지 번호만으로 비겹침을 추론하지 않는다.
- 읽고 있는 매핑의 수명이 끝나거나 처음 진입할 때 이전 범위는 무효다. 유효 범위를 통과해도 값과 동기화 세대는 새로 읽고, 버전이 일치해야만 반영한다. [실행 검사](../lib/tests/pulmu-replay.mjs)의 `count-intervals`에서 캐시가 비었을 때와 상주 페이지, 쓰기 바로 앞·뒤, 한 바이트 겹침, CALL에 의한 입력 변경, 4GiB를 지나 0번 페이지로 이동하는 경우를 검사한다. 공유 경합과 재매핑은 같은 검사의 `verifyReadStripes`와 `verifySecondRead`에서 확인한다.
- [순환 재생](../dev/bench-pulmu-cycle.mjs)에서 `--cycle-baseline feasible --cycle-pass intervals`로 비교한다. `--check-cuts`와 `--count-functions --count-mappings`는 각각 별도 실행한다. [실측](PROGRESS.md#mapping-interval-331) 후 자동 선택에서는 제외했다.

<a id="entry-v8-333"></a>

### 독립 함수와 호출자의 V8 기계어 비교

[실행기](../dev/profile-pulmu-cycle.mjs)에 출력 폴더와 대상, `--` 뒤에 [재생기](../dev/bench-pulmu-cycle.mjs) 옵션을 준다. 예를 들어 `node dev/profile-pulmu-cycle.mjs OUT --targets tier1,tier2,candidateTier2,vector --ms 13200 -- --runtime DIR --limit 128 --memory shared --page-call 0x9b73d0,0x9b74ac,0x9b757e --lengths 36,57,78,99,124,143 --calculation vector --auto-passes SEGMENTS/032.json`은 [독립 진입](PROGRESS.md#entry-v8-333) 비교다.

- 벡터의 첫 거절 분기는 `--lengths 36`으로 한정한다. 기존 생성기를 강제하려면 `--auto-passes`를 `--float-functions`로 바꾼다. 열린 전이에 강제한 함수와 자동 요청을 대조할 때는 자동 옵션에 `--leaf-site 0x569a92 --loop-profile PROFILE --function-baseline`을 더한다. PROFILE은 이 호출자가 있는 PE32 실행의 `pulmu.json`이다.
- 객체 순회는 같은 032에서 `--caller-entry 0x9cec52,0x9b73d0,0x9cec60 --lengths 52,53,73,74,94,95,115,116,140,141,159,160 --calculation sweep --auto-passes`를 준다. 삼각형은 020에서 `--call-loop 10273072,10284075 --loop-profile LOOP --lengths 58,117,340,341,346,347,352,353 --calculation triangle --auto-passes`를 준다. LOOP은 37블록 순환을 제공한 전이 기록이다. 대상은 각각 `tier1,candidateTier2,sweep`, `tier1,candidateTier2,triangle`이다.
- [연산 계수](../dev/pulmu-cycle-ops.mjs)는 별도 본문을 만들어 진입 함수와 로컬 헬퍼의 선언과 초기·예열 실행을 나눠 `proof.json`에 보관한다. [표본 수집](../dev/sample-pulmu-v8.mjs)은 실제 두 T1 모듈을 같은 실행에 넣는다. [보고서](../dev/report-pulmu-v8.mjs)는 V8의 단계별 코드 크기, 표본이 있는 블록의 스택 접근과 호출, 소스 위치, 같은 모듈의 나머지 함수 표본을 분리한다. `report.json`의 표본 블록별 기계어 합계를 실행 횟수로 쓰지 않는다. 기본 블록 내 소스 위치가 없는 산술은 명령 순서와 실제 피연산자를 함께 확인한다.

<a id="entry-333"></a>

### PE32 독립 x87 진입의 분석·설치·복구

- [자동 요청](tier2/promotion/budget.mjs)은 관측한 PE32 T1 블록에서 분기, 메모리 검사, 쓰기, 두 반환 지점의 실제 실행과 남은 계산을 본다. 고정한 반환 주소나 호출 깊이는 요구하지 않는다. 같은 페이지의 다른 함수가 후보 선정에 영향을 줄 수 있으므로 [워커](tier2/specialize/function-options.mjs)는 관측을 증명에 쓰지 않는다. 단일 코드 창과 공개 PC 하나, 세대 검사와 버전이 있는 공유 모드를 확인한다.
- [실제 컴파일](compiler/compiler.mbt)에서 [함수 CFG](tier2/trace/)를 복원한 뒤 [공통 계산 그래프](compiler/optimize/float_leaf.mbt)와 [Wasm 생성기](compiler/backend/wasm/float_leaf.mbt)를 사용한다. 열린 경로에서도 요청이 가능하다. 확인한 코드 창과 분기를 벗어나면 함수 증명은 실패한다. 독립 요청은 증명한 함수만, 열린 요청은 실패 시 원래 경로를 허용한다. 함수가 끝날 때는 현재 스택에 있는 반환 주소를 사용한다.
- [워커와 실행 검사](../lib/tests/pulmu-moonbit.mjs)의 `a PE32 entry`, `an open x87 entry`에서 두 응답 순서, 낡은 세대, 작업량 소진, 다른 반환 주소, 중간 레이블 유지와 한 번만 설치하는 조건을 확인한다. [재생 검사](../lib/tests/pulmu-replay.mjs)의 `whole function replay`에서 참조 실행기와 두 팔의 중간 상태와 재개 결과를 대조한다.
- [V8 입력](#entry-v8-333)을 [순환 재생기](../dev/bench-pulmu-cycle.mjs)에 주고 `--check-cuts`, 패스 완료 수집, 시간 비교를 분리한다. `022`와 `032` 모두 36·57·78·99·124·143명령 반환을 포함한다. 열린 경로의 이전 자동 선택기는 36명령 거절을 완료할 수 없어 그 비교에만 57명령부터 쓴다. 짧은 반환을 포함한 두 경로는 새 빌드에서 강제 요청과 자동 요청도 비교한다. [수치와 판정](PROGRESS.md#entry-333)은 생성·설치와 준비된 본문을 분리한다.

<a id="internal-calls"></a>

### 직접 호출과 내부 인자 전달

- [공유 함수 생성](compiler/backend/wasm/direct_calls.mbt)은 외부의 5개 인자와 Memory64 프레임을 유지한다. [빌드 요청](tier2/trace/call_members.mbt)의 첫 진입점은 피호출자다. 최대 네 호출자 각각의 CALL과 복귀 블록을 원본 바이트에서 다시 디코딩한다. 한 모듈 안에서 피호출자 하나를 공유하고 중첩 CALL·재귀는 거절한다. 기존 공개 진입은 유지하고 아직 유효한 호출자 링크만 교체한다.
- 비교 모드는 `auto`, `auto-call`, `auto-return`, `auto-values`다. 마지막 모드의 [내부 ABI](compiler/backend/wasm/call_values.mbt)는 SP와 기회가 있는 GPR 한 개를 인자로, 완료량·SP·누산기를 다중 결과로 연결한다. 실제 스택에 반환 주소를 쓰고 RET에서 다시 읽는다. 정상 종료, 남은 예산, 재개 PC와 세대를 두 간선에서 검사한다. 중간 이탈·복귀 주소 불일치·예외에는 다음 계산으로 넘어가지 않고 해당 시점의 값을 확정한다.
- `node --test --test-name-pattern 'direct calls keep|live call groups|recorded CALLs' lib/tests/pulmu-moonbit.mjs lib/tests/pulmu-replay.mjs`로 i386·AMD64 독립 진입, 다중 호출자, 실행 중 수정한 복귀 주소, 잘못된 스택, 짧은 예산, 세대 변경, 워커 응답 검사를 실행한다. 실험용 수집기는 호출자 바인딩별로 직접 호출과 검증된 복귀를 분리한다. `node --test dev/report-pulmu.test.mjs dev/report-pulmu-v8.test.mjs dev/compare-trackmania.test.mjs dev/helltaker-frames.test.mjs`로 수집·역전·교체·공통 빌드 판정을 확인한다.
- [호출 재생](../dev/bench-pulmu-calls.mjs)의 `--site`에는 CALL을 끝에 둔 블록 PC, 피호출자 PC, RET 후 PC를 차례로 넣는다. `--tail`은 복귀부터 포함할 명령 수다. 참조 실행기의 동일 입력과 완료량, 종료 프레임·접근 페이지를 각 구현에서 확인한다. `--check-cuts`는 명령 경계마다 멈춘 뒤 남은 작업까지 검증한다. `--rounds` 시간 측정과 분리한다.
- [기계어 검사](../dev/profile-pulmu-cycle.mjs)는 `--site`에서 공개 디스패처를 통해 동일한 실행 구간을 반복한다. `groupReturn`은 외부 래퍼, `groupReturn_caller`, `groupReturn_callee`, `groupReturn_consumer`는 개별 내부 함수다. 증명 파일의 operation 카운터는 기계어 계측과 분리한 Wasm 연산 수다. 별도 프로세스에서 인라인 로그를 수집해야 한다. 로그를 합치면 V8의 병렬 출력이 함수명을 끊을 수 있다.

```sh
node dev/bench-pulmu-calls.mjs --runtime DIR --site 0x9c079d,0x569980,0x9c07af --tail 2 --memory shared --check-cuts A01-030.json
node dev/bench-pulmu-calls.mjs --runtime DIR --site 0xeeb790,0xee7830,0xeeb7ba --tail 2 --memory shared --warmup 48 --rounds 40 --repeats 48 HT-016.json
node dev/bench-pulmu-cycle.mjs --runtime DIR --call-groups --nested-entry 0x569a20,0x9b73d0,0x569a92,0x56c0dd --lengths 111,132,153,178,199 --calculation bounds --check-cuts A01-022.json
node dev/profile-pulmu-cycle.mjs NEW_DIR --targets groupCall_caller,groupReturn_caller,groupValues_caller --ms 1500 -- --runtime DIR --memory shared --site 0x9c079d,0x569980,0x9c07af A01-030.json
```

### 실제 공개 진입에서 시작하는 함수 비교

- [호출 재생](../dev/bench-pulmu-calls.mjs)에서 `--via`를 쓸 때 첫 PC는 T1이 실제로 시작한 블록이고 인자는 내부의 CALL 블록이다. 두 PC는 같은 페이지에 있어야 한다. 연속된 입력에서 원래 피호출자와 복귀 위치, 후속 명령 수를 확인하고 겹친 창은 거부한다. 워커는 [관측 자료](tier2/specialize/function-options.mjs)를 확인하고 각 명령을 다시 디코딩한다. 직접 호출은 해당 CALL의 커밋으로만 활성화한다.
- [재생용 계산](bench/calculation.mjs)의 `overlap`은 두 상자의 겹침, `sweep`은 두 이동 경로에서 시작하는 벡터 시험, `field`는 짧은 비트 필드 읽기와 결과 분기를 검증한다. `field`의 바깥 진입은 그 앞의 두 채널 덧셈과 스택 저장도 포함한다. 각 녹화의 접근 페이지와 권한, 수치 범위와 제어 흐름을 먼저 확인한다. 측정 본문에는 증명된 물리 주소 변환과 계산만 남긴다. 임의 입력, 동시 변경, 중간 이탈 검증에는 사용하지 않는다.
- `node --test --test-name-pattern 'direct calls keep|code write during|field control|box overlap control|vector call control|recorded CALLs' lib/tests/pulmu-moonbit.mjs lib/tests/pulmu-replay.mjs`에서 다른 분기의 JMP, 두 ISA에서 피호출자 실행 중 코드 별칭 쓰기, 현행 프레임 복구와 재개, 죽은 EAX가 다른 선행 경로, 4 GiB보다 높은 입력을 검사한다. 실주행의 네 모드는 같은 `auto` 기준 해시와 순서 균형을 [비교기](../dev/compare-trackmania.mjs)로 대조한다.

```sh
node dev/bench-pulmu-calls.mjs --runtime DIR --site 0x9c079d,0x569980,0x9c07af --calculation overlap --memory shared --rounds 56 --warmup 48 --repeats 96 A01-030.json
node dev/bench-pulmu-calls.mjs --runtime DIR --site 0x9cec64,0x9b73d0,0x9cec60 --via 0x9cec52 --calculation sweep --memory shared --check-cuts A01-022.json
node dev/bench-pulmu-calls.mjs --runtime DIR --site 0xeeb77a,0xee7830,0xeeb7ba --via 0xeeb790 --calculation field --memory shared --rounds 48 --warmup 48 --repeats 96 HT-016.json
node dev/profile-pulmu-cycle.mjs NEW_DIR --targets field,groupValues_caller,groupValues_callee --ms 1400 -- --runtime DIR --memory shared --site 0xeeb77a,0xee7830,0xeeb7ba --via 0xeeb790 --calculation field HT-016.json
node dev/compare-trackmania.mjs --direct-calls A1/tm.json B1/tm.json D1/tm.json C1/tm.json B2/tm.json C2/tm.json A2/tm.json D2/tm.json C3/tm.json D3/tm.json B3/tm.json A3/tm.json D4/tm.json A4/tm.json C4/tm.json B4/tm.json
```

### 여러 공개 진입점이 같은 직접 호출을 공유하는 경우

- `auto-values`와 `auto-share`는 같은 내부 인자 규약과 선택 정책을 사용한다. 후자는 이미 해독하는 호출자 그래프에 있는 공개 진입점 최대 네 개에 한해, 각각 같은 호출 지점과 목적지로 넘어간 기록이 있을 때 동일한 Wasm 인스턴스를 연결할 수 있다. 예약해 둔 이름만으로는 링크를 바꾸지 않는다. `auto`와 Tier 1 기본 동작은 유지한다.
- `node --test --test-name-pattern 'dispatch roots|live call groups|direct calls keep|code write during|recorded CALLs' lib/tests/pulmu-moonbit.mjs lib/tests/pulmu-workers.mjs lib/tests/pulmu-replay.mjs`로 컴파일 대기 중·설치 뒤 재사용, 별칭별 독립 카운터, 틀린 응답과 세대 변경, 다른 분기의 JMP를 대조한다. i386·AMD64에서 호스트가 실행을 넘겨받은 시점을 모사해 인자, 저장된 RET 주소, 누산기와 ZF를 바꿔 재개한다. OS 신호 도착 시각을 재는 검사는 별도다.
- `--share-with`는 두 번째 경로의 관측 경계만 모아 컴파일한다. 순서를 바꾼 두 명령의 `groupShared` 해시가 같아야 한다. 시간 차이는 **각 입력의** `groupValues`와 비교한다. 계측을 켠 강제 이탈 검사와 시간 측정은 나눠 실행한다.

```sh
node dev/bench-pulmu-calls.mjs --runtime DIR --memory shared --site 0x9cec64,0x9b73d0,0x9cec60 --via 0x9cec52 --share-with 0x9cec2b --calculation sweep --check-cuts A01-022.json
node dev/bench-pulmu-calls.mjs --runtime DIR --memory shared --site 0x9cec2b,0x9b73d0,0x9cec60 --via 0x9cec52 --share-with 0x9cec64 --calculation sweep --check-cuts A01-022.json
node dev/bench-pulmu-calls.mjs --runtime DIR --memory shared --site 0xeeb77a,0xee7830,0xeeb7ba --via 0xeeb790 --share-with 0xeeb650 --calculation field --rounds 42 --warmup 48 --repeats 96 HT-016.json
```

### 데스크톱 패키지와 한 빌드 안의 비교

- `dev/bench-helltaker.mjs`에서 `--engine 이름=desktop=경로`는 DLL 코드 팩을 포함한다. `auto`, `auto-call`, `auto-return`, `auto-values`는 같은 빌드에서 팩 사용을 끄고 직접 호출 정책만 바꾼다. 배포 빌드 간 비교와 실행 규약 비교를 구분한다. 후자는 기본 해시가 일치하고 정책별 실행 해시가 달라야 한다.
- A01은 `dev/graphics-targets.mjs`에서 `--tm-engine desktop --tm-roundtrip --tm-fixed-step --tm-no-notices`로 측정한다. `node dev/compare-trackmania.mjs --check-reference 파일…`로 매번 기준 HUD 161개와 정상 종료를 검사한 뒤 같은 입력과 쌍별 순서를 확인한다. 설치 횟수·표본 시간은 별도 추적에서 얻는다.

### 두 개의 실제 CALL과 하나의 피호출자

- `node --test --test-name-pattern 'live senders|two distinct CALL|two recorded dispatch|field control|vector call control' lib/tests/pulmu-moonbit.mjs lib/tests/pulmu-replay.mjs`로 서로 다른 반환 주소·반복 진입·세 페이지 의존성을 확인한다. i386·AMD64 양쪽에서 컴파일 응답을 받기 전과 연결한 뒤에 두 번째 호출자의 코드를 해제한다. 남은 첫 호출자는 안전하게 실행하고 해제한 PC에서 명령 인출 오류가 나야 한다. 실제 연결 상태에서는 각 호출 지점에서 1,024회씩 독립적으로 직접 호출하고 복귀한다.
- `--share-with 다른호출자,다른복귀점`은 별도 CALL 두 개가 같은 피호출자를 공유한다. `--via`와 단일 주소를 함께 지정하면 같은 CALL로 이어지는 두 공개 진입점을 비교한다. `--check-cuts`는 각 창에서 정확한 이탈·재개를 대조한 뒤 같은 인스턴스에 두 쪽 스냅샷을 번갈아 넣어 확인한다. 서로 겹칠 수 있는 두 입력의 시간은 따로 잰다.
- `field` 직접 Wasm은 프롤로그 진입 때의 R8 인자와 저장 레지스터·쿠키, 갱신 진입 때의 두 채널 계산을 구분한다. `bounds`는 변환·벡터 검사 뒤 ADD ESP,24와 외부 RET 8까지, `sweep`은 CALL 블록과 두 결과 소비 명령까지 검증한다. 미리 확인한 페이지 범위와 산술 조건에서만 사용하며 게스트 코드의 재번역·무효화, 짧은 실행 예산과 신호 검사는 JIT에 남는다.

```sh
node dev/bench-pulmu-calls.mjs --runtime DIR --site 0x569a20,0x9b73d0,0x569a92 --share-with 0x9cec52,0x9cec60 --calculation bounds --check-cuts A01-022.json
node dev/bench-pulmu-calls.mjs --runtime DIR --site 0x9cec52,0x9b73d0,0x9cec60 --share-with 0x569a20,0x569a92 --calculation sweep --check-cuts A01-022.json
node dev/bench-pulmu-calls.mjs --runtime DIR --site 0xeeb650,0xee7830,0xeeb7ba --via 0xeeb790 --share-with 0xeeb77a --calculation field --check-cuts HT-016.json
```

<a id="private-abi"></a>

### 전체 GPR의 내부 호출 규약과 독립 실행 시간

- `auto-live`와 `auto-live-share`는 각각 `auto-values`와 `auto-share`에 대응하는 실험용 규약이다. 외부 공개 함수는 기존 Memory64 인자 5개를 받는다. 내부에서는 모든 범용 레지스터의 정의 이전 사용과 각 RET에 도달한 변경을 고정점까지 전파한다. 호출자가 만들어 둔 값 중 피호출자가 쓰는 값만 인자로 보낸다. 피호출자의 결과는 변경될 수 있고 복귀 후 읽는 값의 합집합이다. 호출자는 각 후속 블록에서 쓰는 것만 넘기고 나머지는 프레임에 저장한다.
- `moon -C pulmu test compiler/backend/wasm --target wasm --deny-warn`으로 부분 쓰기, 두 RET, 합류와 역방향 간선을 검사한다. `private call liveness` 검사는 두 호출자·피호출자·서로 다른 두 복귀부를 독립 진입하고 예산을 0부터 완료 뒤 한 명령까지 바꾼다. 프레임과 변경된 페이지를 참조 실행기와 대조한 뒤 남은 명령을 Tier 0에서 실행한다. `direct calls keep`, `code write during`, `live senders`에는 반환 주소 변경, 읽기 실패, 세대 불일치, 설치 전후 해제가 들어 있다.
- 재생의 `--abi live`는 고정 ABI와 계산된 ABI를 함께 만든다. `--prepared`는 디스패치 계측에서 확인한 동일 모듈·동일 진입점을 미리 연결한다. 여러 번 진입해야 하면 Wasm 구동부에서 다음 PC, 진행량과 중지 사유를 확인한다. `--leaf-only`는 같은 CALL 직후부터 실제 RET까지의 스냅샷을 사용한다. 채널 경로에서는 20개·27개 명령만 포함하고 TEST와 분기 명령을 제외한다. 같은 입력에서 `--leaf-only`를 뺀 호출 창 전체와 별도 표로 비교한다.
- 아래 명령에서 시간 측정은 `--check-cuts`를 제거한 뒤 `--rounds`, `--repeats`, `--warmup`을 지정한다. 준비된 실행과 디스패치 포함 실행의 시간 차이는 해당 창의 경계 비용이다. 어떤 호출 창은 디스패처를 딱 한 번 지나므로 이 차이에 내부 CALL 횟수를 곱하지 않는다.

```sh
node dev/bench-pulmu-calls.mjs --runtime DIR --abi live --prepared --site 0x569a20,0x9b73d0,0x569a92 --share-with 0x9cec52,0x9cec60 --calculation bounds --check-cuts A01-022.json
node dev/bench-pulmu-calls.mjs --runtime DIR --abi live --prepared --leaf-only --site 0x569a20,0x9b73d0,0x569a92 --share-with 0x9cec52,0x9cec60 --calculation vector --check-cuts A01-022.json
node dev/bench-pulmu-calls.mjs --runtime DIR --abi live --prepared --leaf-only --site 0xeeb650,0xee7830,0xeeb7ba --via 0xeeb790 --share-with 0xeeb77a --calculation field --check-cuts HT-016.json
```

### 비트 단위 플래그 전달과 정상 복귀 후 확정

- `auto-flags`와 `auto-flags-share`는 `auto-live`와 `auto-live-share`에 플래그 전달을 더하는 실험이다. 공개 ABI는 같다. `pulmu:abi` v2에서 각 서명은 GPR 2바이트와 플래그 1바이트를 입력·결과 순으로 반복한다. 끝 두 바이트는 캡처하는 값의 최대 개수와 복구 식 수다.
- 피호출자 RET 블록에서 마지막 플래그 정의를 골라 모든 후속 블록이 읽지 않고 덮는 비트만 지연한다. 이후 명령이 해당 비트를 읽거나 조건부로 쓰는 경우, 함께 처리하는 메모리 연산, 위치 의존 복구 식, 중간 이탈에 복구식을 제공할 수 없는 특수 경로에서는 기존 계산을 유지한다. 후속 블록이 첫 덮어쓰기를 실제로 완료하기 전까지 복구 식이 유효하다.
- `private flag transfers`, `direct calls keep`, `a code write during`에서 각 예산, 두 RET, 독립 진입, 복귀지 변경, 오류·세대 변경을 확인한다. 위 재생 명령에 `--abi live,flags`를 지정하면 GPR 단독과 지연 플래그를 같은 빌드에서 비교한다. V8의 `groupFlags`, `groupSharedFlags` 뒤에 `_caller`, `_callee`, `_consumer`를 붙여 각 본문을 구분한다.

### XMM의 내부 전달과 상위 레인 복구

- `auto-simd`, `auto-simd-share`, 재생의 `--abi flags,simd`로 비교한다. `pulmu:abi` v3는 서명별 GPR·플래그 마스크 다음에 입력·반환 개수와 (시작 슬롯, Wasm 타입) 쌍을 기록한다. 외부 함수의 매개변수와 결과 형식은 그대로다.
- 전달 폭은 XMM별 두 i64 슬롯의 생존 여부와 상위 32비트 보존 증거로 정한다. 앞선 정의·다른 호출자·조건부 확정 중 하나라도 상위 비트를 바꿀 수 있으면 해당 값은 적어도 64비트로 전달한다. f32와 f64를 정수와 재해석하고 v128은 두 원래 단어로 구성한다. 게스트 산술과 MXCSR 적용 위치는 바꾸지 않는다.
- `private XMM` 검사에서 각 공개 진입·예산에 대해 전체 프레임과 페이지를 대조한다. 공유 피호출자에서 나온 v128 중 한 단어만 다음 입력으로 필요한 경우, 신호 NaN을 포함하는 이동, 상위 레인을 먼저 교체하는 반례, 오류 직전의 이탈 후 Tier 0 재개도 포함한다.

### 논리 ST와 제어·상태어 전달

- `auto-x87`, `auto-x87-share`, 재생의 `--abi simd,x87`로 비교한다. `pulmu:abi` v3의 타입 쌍에 ST의 첫 슬롯 또는 FCW·FSW·FTW가 나타난다. ST의 두 원본 단어와 동시에 필요한 FSW·FTW는 v128, 개별 제어·상태어는 i64다. 논리 순서와 물리 태그 번호를 서로 바꾸지 않는다.
- `private x87` 검사는 두 호출자, 두 RET와 세 공개 진입점의 모든 예산을 검사한다. TOP 회전, FCW 정밀도·반올림, FXSAVE의 물리 태그와 80비트 원본을 포함한다. 수치 가드로 이탈하면 첫 가드의 소유자와 실제 재개 PC를 구별하고 Tier 0 재개 후 전체 메모리와 프레임을 대조한다. 기존 산술의 정밀도 가드를 그대로 사용한다.

### 함수별 보존 집합과 호출자 로컬

- `auto-hold`, `auto-hold-share` 또는 `--abi x87,hold`로 비교한다. 보존 대상은 호출자가 만들고, 피호출자의 모든 경로에서 바뀌지 않으며, 복귀 후 읽히는 슬롯이다. 대상이 있으면 `pulmu:abi` v4의 형식 목록과 지연 플래그 정보 사이에 개수와 슬롯 번호가 들어간다.
- `call_liveness_wbtest.mbt`는 합류·루프·두 RET의 사용과 변경을 검사한다. `private calls keep`와 `private calls distinguish`가 보존값의 전달과 실패 시 발행을, `live senders`와 `a code write during`이 의존 페이지 변경과 실행 중 이탈을 검사한다. 미확인 호출·장벽·서비스가 있으면 보존 집합은 비운다. 신뢰할 수 없는 간선을 통해 보존을 전파하지 않는다.

### 스택 인자와 결과 전달

- `auto-stack`과 `auto-stack-share`, 호출 재생의 `--abi hold,stack --check-cuts`를 사용한다. `pulmu:abi` v5에 입력과 결과 슬롯 폭이 기록된다. `metrics.stackHits`의 `arguments`와 `results`는 비추적 계수용 본문이 실제로 읽기를 대체한 횟수다. 시간 측정과 예산 검사는 계수기 없는 본문을 쓴다.
- `private stack` 검사에서 i386·AMD64의 입력과 결과, 별칭·부분 겹침·페이지 분할·반환지 변경과 공용 진입을 대조한다. 저장과 RET은 게스트 메모리에서 수행한다. 전달 대상은 증명한 단일 슬롯으로 한정하고 공유 접근에서는 읽기를 유지한다.

### 호출 경계를 넘는 페이지 검증

- `auto-pages`와 `auto-pages-share`를 `--abi stack,pages --check-cuts`로 대조한다. `pulmu:abi` v6은 각 진입점의 요청 권한과 RET의 검증 결과 유무를 담는다. `metrics.stackHits.callPages`와 `returnPages`가 비추적 실행에서 주소 검증을 재사용한 횟수다.
- `private mapping` 검사는 i386·AMD64 첫 접근의 읽기와 쓰기, 권한이 부족한 태그, 임대 비활성, 알 수 없는 쓰기와 오류, 분할 접근과 인접 페이지, RET의 큰 SP 이동, 중단 후 같은 가상 주소의 재매핑을 다룬다. 독립 진입은 비어 있는 증명으로 시작한다. 공유 경로와 검증 범위 밖의 접근에는 일반 메모리 어댑터를 사용한다.

### 고정 길이 호출 사슬과 정밀 예산

- `auto-budget`, `auto-budget-share`, `--abi pages,budget --check-cuts`. 단일 블록 세 개의 완료량과 이탈을 증명하고 합계가 1,024명령 이내일 때 입구에서 전체 예산을 검사한다. 잔여 예산으로 완료할 수 없는 마지막 블록은 원래 PC에서 다시 시작한다. 가변 반환과 선행 블록의 후속 검증은 [분기별 예산](#call-credit)을 참조한다. 반복 구간은 기존 검사를 유지한다.
- `private budget`은 짧은 예산에서 실제 피호출자·후속 블록 진입 수, 두 반환 길이, 오류, 자기 자신으로 돌아가는 RET을 확인한다. `direct calls keep`는 호스트 중단 후 레지스터·저장 반환지 변경, 코드 세대 변경과 잘린 예산이 겹칠 때의 중단을 포함한다. `a code write during`으로 실행 중 별칭 쓰기와 무효화를 검사한다.

### 정상 복귀와 제어 상태 복구

- `auto-exit`, `auto-exit-share`, `--abi budget,exit --check-cuts`로 검증한다. 피호출자가 돌려준 PC와 정지 사유를 발신자가 검사한다. 정상 호출 사슬에서는 제어 상태의 프레임 왕복을 줄이고 독립 진입, 잘못된 복귀지, 짧은 예산, 세대 불일치와 오류에서는 실제 이탈 상태를 확정한다. 메모리·부동소수점 가드가 관측하는 후속 진입 PC는 프레임에 남긴다.
- `private exits`는 일반 소비자와 메모리 소비자가 같은 함수를 공유할 때의 PC 전달, 오류, 지연 플래그와 중단을 대조한다. `live senders`, `live call groups`는 양쪽 게스트 폭에서 워커 설치와 무효화를 포함한다. `--share-with`와 `--abi dispatch,call,return,budget,exit`를 함께 주면 같은 인스턴스 안에서 두 호출자를 교대로 검사한다. 디스패처를 경유해야 하는 준비된 실행도 각자의 반환지와 후속 PC를 확인한다.

### V8 CALL 직전 저장과 복귀 직후 재읽기

- `dev/report-pulmu-v8.mjs`의 `directSites`는 TurboFan x64에서 같은 Wasm call 소스와 V8 내부 재배치가 만나는 위치를 찾는다. `registerMoves`와 `savedReloads`에서 준비 구간 GPR 이동 수와 확인된 저장·재읽기 쌍의 오프셋·슬롯·레지스터를 볼 수 있다. 슬롯 수는 동적 비용이 아니다.
- `node --test dev/report-pulmu-v8.test.mjs`로 이전 소스에서 저장한 값, 중첩 쓰기, 분기, 너비 변경, 반복 읽기, 스택을 읽는 push와 다른 호출 위치를 검사한다.

### 호출 지점별 규약 선택과 복원

- `auto-adaptive`, `auto-adaptive-share`와 `--abi return,live,x87,adaptive --check-cuts`로 검증한다. 런타임이 실제로 다른 본문에 넘어간 호출에서 공개 진입과 CALL 횟수, 후속 진입 및 RET 관측, 남은 실행량과 워커·설치 비용으로 컴파일을 결정한다. 큐에서 이미 처리한 진입은 도착 시 다시 읽는다. 한 진입점이 모듈 전체를 감당할 수 있어야 하고, 같은 호출에 대한 예상 이득은 더하지 않는다.
- 같은 코드 세대와 대상에 대기 중이거나 활성화된 자동 본문을 하나만 둔다. 다른 발신자는 같은 본문에 이미 포함된 공개 PC를 실제로 거쳤을 때 연결한다. 포함되지 않은 호출 지점은 기존 실행을 유지한다. 기존 분기 표본과 시간 비교로 첫 분기 변화, 반복적인 손실, 가드 실패를 각각 복원한다. 상대적으로 느린 경로의 복원은 Tier 1로 한정한다.
- `pulmu:calls` 모드 14는 자동 선택 요청을 식별한다. `pulmu:choice` v1은 선택된 규약과 범용·형식별 최대 입력 수, 결과 수, 보존 수를 전달한다. 입력 수와 결과 수는 좁히기 전의 상한이다. 공통 프레임 또는 일부 값 전달을 고르면 `pulmu:abi`가 없다. GPR·플래그·SIMD·x87·보존 규약은 해당 서명과 선택 결과를 함께 검사한다. 실제 후보는 동적 값의 추측 없이 정적 IR로 계산하며 외부 호출 형식은 바뀌지 않는다.
- `adaptive ABIs`는 두 게스트 폭에서 각 규약을 강제할 수 있는 입력으로 모든 짧은 예산, 원래 플래그, 상위 레인·NaN과 80비트 이미지, 페이지 오류, 잘못된 선택 정보를 검사한다. `adaptive links`, `adaptive prefix`, `adaptive sites`, `one direct-call instance`, `live senders`, `live call groups`는 늦은 응답과 다른 요청의 응답, 느린 버전, 한쪽 분기 변화 뒤 형제 진입점 사용, 중복 억제, 코드 무효화와 실제 워커를 검사한다. `direct ABI demand`에서 비용 중복 차감과 역전된 카운터를 확인한다.

#### 게임에서 승급 조건과 호출 규약 분리

- [실행 순서](../dev/bench-cpu.mjs)의 순서는 A `auto`, B `auto-priced-call`, C `auto-priced-return`, D `auto-adaptive`, E `auto-adaptive-share`, F `auto-priced-return-share`다. B~F는 같은 승급·비용·복원 정책을 쓴다. B→C는 직접 복귀, C→D와 F→E는 규약, C→F와 D→E는 공유 효과다. A는 실행기 기본의 팩 없는 대조군이다.
- `node dev/compare-trackmania.mjs --internal-abi 파일…`에는 여섯 라운드의 36회 고정 입력을 실제 시작 순서로 지정한다. 순서는 ABFCED, BCADFE, CDBEAF, DECFBA, EFDACB, FAEBDC다. 이전 설정, HUD·정상 종료, 원래 빌드 해시와 각 실험의 해시, 프로필과 입력 조건을 검사한다. `direct-call controls price`는 같은 실행량과 대기에서 B·C·D가 같은 예상 비용으로 요청되고 지나치게 늦으면 셋 모두 기존 진입을 유지하는지 확인한다.

### 변경된 RET으로 같은 함수에 재진입

- `a changed private RET`은 `flags`와 `adaptive`에서 첫 ADC가 올림을 만들고, 게스트가 스택의 복귀지를 피호출자 주소로 교체한 다음 TEST가 CF를 지우는 경우를 검사한다. RET 직후 새 PC가 같은 모듈 안의 유효한 레이블이더라도 후속 블록을 위해 보류한 정의를 먼저 확정한다.
- i386과 AMD64의 두 공개 진입에서 마지막 RET보다 4명령 긴 예산까지 검사한다. 실제 PC, SP와 플래그, 전체 프레임 및 메모리를 참조 실행기와 대조하고 복구된 상태로 Tier 0의 다음 ADC를 실행해 결과가 0인지 확인한다.

<a id="nested-private-call"></a>

### 중첩된 두 호출과 각 복귀 증명

- `callChain: true`는 `[C, B, A, ...]` 순서의 호출 진입점을 받는다. [블록 판정](tier2/trace/call_members.mbt)에서 B가 C를 직접 호출하고 그 후속 블록이 RET으로 끝나며, 나머지 발신자는 B를 직접 호출하는지 확인한다. 중간·바깥 호출 모두 게스트 스택을 사용한다. C는 더 깊은 호출을 포함하지 않는다. 재귀, 확인하지 못한 호출·복귀와 여러 블록에 걸친 중간 복귀는 이 후보에서 제외한다.
- [생성기](compiler/backend/wasm/call_chain.mbt)는 중간 함수와 안쪽 함수에 별도의 GPR 입출력 요약을 적용한다. `dispatch`는 공개 진입만 사용한다. `return`과 `live`는 같은 두 단계 호출과 반환 검사를 거치며 각각 빈 데이터 서명과 생존 레지스터 서명을 사용한다. 안쪽에서 곧바로 바깥 복귀 PC로 돌아오는 경우를 거르기 위해 중간 복귀 블록의 실제 완료량을 별도 결과로 돌려준다. 이탈 시 완료된 명령의 결과와 실제 PC·SP를 유지한다. 플래그·SIMD·x87은 이 중첩 모드에서 프레임을 쓴다.
- 외부 진입은 공통 Memory64 ABI다. `pulmu:calls` v4는 공개 진입점 순서와 쌍 수를 검사한다. `pulmu:abi` v7의 GPR 서명 순서는 C, B의 복귀 블록, 바깥 호출별 복귀 블록, B의 발신 블록이다. 워커 캐시 키는 `calls-v4`다. 실험은 명시적 작업에만 적용한다.
- `private call chains`는 i386·AMD64의 두 바깥 호출자, 전체 공개 진입, 양쪽 전달 규약, 임대 활성·비활성, 짧은 예산, 중간·안쪽의 페이지 오류, 안쪽 RET 읽기 오류와 변조된 두 복귀 주소를 검사한다. 워커가 생성한 서명과 로컬 서명을 대조하고 이탈 시 CPU 프레임·게스트 메모리 및 Tier 0 재개 결과를 참조 실행기와 비교한다.
- `private call chains discard both pending edges`는 중간 진입과 리프, 중간 복귀 중 처음 접촉한 데이터 페이지에서 바깥쪽 코드에 대한 쓰기 별칭을 통해 TEST를 XOR로 바꾼다. 유효 세대가 다른 후속 호출을 수행하지 않으며 재개 시 변경된 코드를 실행하는지 검사한다.

### A01의 두 단계 호출 창 재생

- [호출 창 재생](../dev/bench-pulmu-calls.mjs)에 `--site 0x569a20,0x9b73d0,0x569a92 --outer 0x56c0c0,0x56c0dd --calculation bounds --prepared --check-cuts`와 녹화 022 또는 032를 준다. 완전한 두 CALL과 RET, 바깥 결과 검사와 조건 분기를 포함한다. 비계측 시간을 재려면 `--check-cuts`를 빼고 `--rounds 26 --warmup 96 --repeats 108`을 쓴다.
- `groupTier1`, 독립 피호출자만 승급한 `groupCurrent`, 안쪽만 직접 연결한 `groupInnerLive`, 세 함수를 한 모듈에 두고 공개 진입만 쓰는 `groupDispatch`, `groupReturn`, `groupLive`를 구분한다. 준비된 실행에서는 각 경계의 실제 PC와 완료량을 검사한다. 디스패처 포함 실행과 같은 본문을 사용한다.
- [직접 구현](bench/bounds-chain.wat)은 실제 노드와 두 인자 벡터를 읽어 변환하고 [벡터 검사](bench/vector.wat) 뒤 양쪽 스택 효과와 상태 이미지, 소비 분기의 최종 플래그와 PC까지 대조한다. 검증된 녹화의 범위·매핑·24비트 정밀도를 가정한다. 드문 예외·가드·중간 예산을 처리하는 비용은 직접 구현에 없다.
- V8 표적 이름은 `_outer`와 `_tail`이 바깥 발신·후속, `_caller`와 `_consumer`가 중간 발신·후속, `_callee`가 공통 리프다. 한 호출 창의 실행 수를 여러 함수의 합으로 중복 집계하지 않는다.

<a id="body-flags"></a>

### 함수 본문에서 지연한 플래그 복원

- [본문 분석](compiler/optimize/region_flags.mbt)의 `body_flags`는 Region SSA의 합류·역방향 간선·가드·실제 피연산자와 외부로 나가는 정상 경로의 수요를 연결한다. 미확인 목적지와 함수 밖에는 여섯 비트 전부를 보낸다. 부분 쓰기와 원본 명령 재실행이 가능한 조각의 입력도 보존한다.
- 현재 대상은 사적 함수 그룹의 일반 계산 블록이다. 자기 자신으로 바로 돌아가는 단일 블록, 조건부 커밋, 저장·장벽·서비스와 불확실한 묶음은 미루지 않는다. 세 비트 이상을 늦출 수 있고 원본 피연산자가 네 개 이내인 순수 정수 복원식을 사용한다. 전달 가능한 RET 정의와 본문 내부의 정의는 서로 다른 번호를 쓴다. 명령이 확정되기 전에는 이전 태그가 유효하다.
- `auto-lazy`와 `auto-lazy-share`, 재생의 `--abi adaptive,lazy --check-cuts`로 비교한다. 실험 규약과 기존 adaptive의 변형 선택·설치·복원 기준은 같다. `flagRecipes`와 `recoveryOps`는 생성한 피호출자 복원식 개수와 상수·매개변수를 제외한 식 내부 노드 수다. 정상 경로의 동적 연산 수는 V8 진단과 별도로 구분한다.
- `private body flag`는 i386·AMD64 양쪽에서 두 호출자의 양 갈래와 합류, 역방향 분기, 반환 직전 새 정의, 부분 쓰기, 0회 시프트와 중간 페이지 오류를 검사한다. 공개 진입과 호출 전후 예산을 잘라서 CPU 전체·메모리·재개 결과를 확인한다. `region_ssa_wbtest`는 외부로 열린 분기와 가드가 읽는 비트를 대조한다.

### 정상 실행에서 분리한 플래그 복구 함수

- `auto-cold`, `auto-cold-share`, 재생 `--abi lazy,cold --check-cuts`. [복구 함수](compiler/backend/wasm/call_recovery.mbt)가 같은 본문에서 나온 복원식을 모은다. 지연 상태가 원래 프레임 또는 즉시 계산에 해당하거나 호출자가 복원할 번호면 헬퍼로 들어가지 않는다. 본문 내부의 복원식이면 프레임·번호·필요한 피연산자만 보낸다.
- 내부 서명을 통해 넘어가는 플래그, 코드 주소 의존성이 있는 식은 기존 복구 경로에 남긴다. `flagHelpers`는 모듈에서 분리한 함수 수다. 외부 진입 형식과 CALL·RET의 상태 이전은 같다. `private body flag`는 두 출력에서 같은 중단·재개를 비교하고 실제 분리 여부를 검사한다.

### 정수 표현의 하위 32비트 증명

- `auto-words`, `auto-words-share`, 재생 `--abi cold,words --check-cuts`. [값 분석](compiler/optimize/word_plan.mbt)은 하위 32비트를 같은 폭에서 계산할 수 있는지와 그 값을 0 확장해 전체 결과를 복원할 수 있는지를 구분한다. [생성기](compiler/backend/wasm/word_values.mbt)는 마스크의 단일 사용 입력과 전체 값이 증명된 임시값을 구분한다. 메모리 읽기·재배치·헬퍼는 재계산하지 않는다.
- 64비트 우측 시프트는 상위 입력을 검사하며, 부호 시프트의 경우 부호가 일치해야 한다. 시프트량의 비트 5를 증명하지 못하면 64비트 연산을 유지한다. 원래의 올림·부호·부분 쓰기와 외부 입력을 보존한다. `wordOps`는 해당 피호출자에서 좁은 표현으로 생성한 노드 수, `wordLocals`는 명령마다 재사용하는 물리 임시값 수다.
- `dword proofs`와 `private dword chains`는 32·64비트 시프트 마스크, 올림, 부호 확장, 상위 비트와 1바이트 쓰기 뒤 오류를 포함한다. 중간 PC에서 잘라 Tier 0 재개까지 대조한다.

### 부동소수점 그래프의 형식 보존

- `auto-reals`, `auto-reals-share`, 재생 `--abi words,reals --check-cuts`. [형식 선택](compiler/backend/wasm/leaf_types.mbt)은 기존 x87 리프 그래프가 증명한 폭과 정의의 지배 관계에 따라 읽기·연산·저장을 연결한다. 정수로 관찰하면 동일 비트를 재해석한다. 배정밀도 입력의 정확한 단정밀도 변환과 기존 환경·범위·결과 검사를 유지한다.
- 피호출자의 `realLoads`, `realOps`, `realBits`, `realStores`는 각각 형식을 유지한 읽기, 산술, 원본 비트 관찰과 쓰기의 생성 지점 수다. 강제 이탈과 정상 계산에서 실행되는 횟수는 별도로 측정한다.
- `private real graphs`는 두 반환 경로, 음의 0, 단정밀도에서 반올림되는 값, 최소 배정밀도 비정규수와 NaN을 다룬다. 수치 가드의 소유자는 함수 진입점이고, 긴 분기에서 이미 12개 명령을 완료했다면 실제 재개 PC는 그로부터 31바이트 뒤다. 임대 유무와 양쪽 규약에서 중단 및 재개 상태를 비교한다.

### 인라인 전 두 게임 비교의 완료 범위

- `pkg-ret369`의 설정별 실행 해시가 같은 헬테이커 36회와 A01 36회를 [여섯 구성으로 비교했다](PROGRESS.md#abi-drive-393). 컴파일러는 `bbdec1463493`이다. 새 프로필, 세부 추적 해제, 여섯 라운드 순서 교대, 같은 라운드 안에서의 차이를 사용했다.
- 헬테이커에서 첫 퍼즐과 두 번 이동 및 이후 18초를 확인했다. A01은 매회 고정 40 ms 입력 160구간과 HUD 161개를 `node dev/compare-trackmania.mjs --check-reference 파일…`로 대조하고 조향과 정상 종료를 확인했다. `--internal-abi`로 첫 이동·FPS·p90·조향·종료 차이를 구했다. 별도 추적에서 확인한 실행 횟수와 결합한 추정값은 실제 주행 차이와 구분한다.

<a id="inline-private-window"></a>

### 2단계 ⑤ 실제 호출 지점의 인라이닝과 영역 SSA

- `pulmu/tier2/trace/inline_leaf.mbt`에서 비용을 평가하고 `auto-inline-share`와 재생의 `--abi reals,inline`으로 워커부터 실제 본문 생성까지 비교한다. 발신자에 피호출자와 후속 구간이 포함되면 모듈의 `pulmu:inline` 섹션에서 블록 수, 명령 수, 경계와 복귀율 추정치를 읽을 수 있다.
- `private inline leaves`, `a changed private RET`, `live call groups`와 `a code write during` 검사가 i386·AMD64의 짧은 예산, 독립 진입, 드문 분기, 누락되거나 잘못된 프로필, 큰 함수, RET 변조, 페이지 예외와 세대 변경을 비교한다. 일반 루프와 복수 발신자, 실제 CALL 이전의 RET와 겹치는 공개 진입의 교대도 검사한다.
- `vinline396`의 열 녹화에서 공유와 단독 메모리, 230개 전체 호출과 독립 진입의 모든 절단 위치를 검사했다. 헬테이커의 같은 CALL에 도달하는 두 공개 진입에서만 본문을 펼쳤다. 비교용 정책으로 제공한다.

<a id="inline-word-bounds"></a>

### 2단계 ⑥ 호출 구간의 정수 범위 증명

- `auto-bounds-share`는 [인라인한 영역](#inline-private-window)의 SSA에서 GPR의 비트 범위와 조건 분기 직후의 상한을 계산한다. `--abi inline,bounds`로 같은 입력에서 생성한 `foldedWords`와 V8 코드를 비교한다. 기존 생성기가 생략하는 항등 연산을 다시 세지 않는다.
- `region_words_wbtest.mbt`에서 6비트 시프트량, 부호 복제, 곱의 상한·정렬과 넘침, 마스크가 있는 분기, 값 재정의와 별도 진입을 검사한다. `private range proofs`는 i386·AMD64에서 시프트량 0·1·31·32·63·64·255와 중간값, CF, 곱, 부분 덮어쓰기와 합류, 호출 지점별 상이한 입력·독립 진입, 예외와 모든 예산을 참조 실행기와 대조한다.
- `vbounds398`에서 공유와 단독 메모리로 열 녹화의 전체 호출·독립 진입을 검증했다. 현재 증명은 정수 연산의 하위 값에만 적용한다.

<a id="inline-private-stack"></a>

### 2단계 ⑦ 인라인 구간의 스택 범위와 저장값 전달

- `auto-slots-share`와 `--abi bounds,slots`에서 [호출 구간](#inline-private-window)의 실제 발신 블록을 기준으로 SP의 변화량과 접근 범위를 계산한다. 모든 진입이 한 오프셋에 동의하고 같은 폭으로 저장한 버전이 모든 선행 경로에서 도달하는 경우만 허용한다. 주소가 다른 저장, 일부 바이트의 변경과 별도 진입은 재사용을 막는다.
- `private slots`에서 i386과 4 GiB 위의 AMD64 스택, 읽기·쓰기 태그, 단독 접근 권한 해제, 분할 접근, PUSH와 CALL, RET 변경, 레지스터 덮어쓰기, 분기 합류, 4·8바이트 및 끝 바이트 겹침, SP 재설정, 페이지 오류와 재진입 전 매핑 교체를 검사한다. 원래 메모리의 값과 참조 및 복구 뒤의 전체 프레임을 대조한다.
- `stackUses`와 `savedLoads`는 각각 빠른 경로를 생성한 접근 수와 저장값 전달 수다. 실제 접근 수는 별도 V8 실행에서 확인한다. 일반 매핑이나 전용 페이지 증명이 끊어진 경우에는 원래 위치에서 메모리를 읽는다.

<a id="inline-sparse-values"></a>

### 2단계 ⑧ 인라인 영역의 GVN·SCCP·DCE

- `auto-sparse-share`와 `--abi slots,sparse`는 [인라인 구간](#inline-private-window)에 [정수 범위](#inline-word-bounds)와 [스택 분석](#inline-private-stack)을 유지한다. 2~63블록, 8,192개 SSA 값 이내에서 기존 256개 식과 4,096노드 처리 예산을 사용한다. 효과가 없거나 검증할 수 없는 경우에는 원래 조각을 유지한다.
- `inline_sparse_wbtest.mbt`에서 두 x86 모드의 접근 검사·읽기 순서, 동일 주소 쓰기, 다른 진입, 부분 레지스터와 CF 변경, 반복이 이어지면 사라지는 첫 반복 상수를 검증한다. 제거한 플래그 쓰기는 들어오는 값에 의존한다. 역방향 간선에서 그 값이 바뀌면 SCCP가 해당 조각을 다시 처리한다.
- `private sparse`에서 두 호출자와 독립 진입, 조건부 레지스터 변경과 합류, 덮어쓴 반환 주소, TEST의 8·32비트 부호와 CF, 결과를 소비하기 전 예외를 단독·공유 매핑에서 대조한다. `regionExpressions`·`regionDeadNodes`·`regionBranches`는 각각 컴파일 시 재사용한 정의, 삭제한 노드, 상수로 접은 분기 수다. 실제 실행된 연산은 별도로 집계한다.

<a id="inline-heat-tail"></a>

### P6.4 · 드문 분기와 공통 반환점

- [인라인 대상 선택](tier2/trace/inline_leaf.mbt)은 복제 비용·블록 수·명령 수 한도를 넘을 때 입구를 유지하고 지금까지 도달한 블록 중 방문 횟수가 가장 적은 묶음을 한 번만 제외해 본다. 같은 횟수로 정규화된 블록은 같이 처리한다. 선택한 경계에서 빠지는 목적지는 한 번씩 합산하고 합류 후의 RET 표본에서 얻을 수 있는 신뢰도에 상한을 둔다. 간선별 복구 코드는 각각 가격에 넣는다. 이 숫자는 선정을 위한 추정치다.
- `private inline retries`는 i386·AMD64에서 단독·공유 매핑, 선택한 호출자와 원본 독립 진입, 양쪽 복귀, 이탈 PC와 T0 재개를 검사한다. 전체가 들어가는 경우와 크기·비용을 각각 초과하는 경우, RET 공유, 동률 두 목적지 합계 24%·26%를 구분한다. 실제 녹화와 합성 입력 모두 완료량, CPU 프레임과 메모리를 참조 실행기와 대조한다.
- 컴파일러 `c7f7c5096f11`, `vretry406`. 집중 130개, Wasm 184개, GC·네이티브 182/182개, 전체 Node 878개, 도구 64개가 통과했다. 공유·단독 메모리 각각 일반 217건, DLL 34건, 관측 97건, 고정 회귀 771회와 예산 88,618개를 대조했다. 열 녹화의 230개 호출 창에서 전체 예산 240,472개와 독립 진입 예산 180,087개, 두 단계 연결은 매핑별 예산 24,834개를 검사했다. 직전 빌드와 겹치는 모듈 해시는 432개, 중첩 호출 해시 24개가 일치했다.

<a id="inline-games"></a>

### P6.4~5 · 공유 본문과 인라인 단계별 비교

- `pkg-retry406`에서 `auto`, `auto-adaptive-share`, `auto-inline-share`, `auto-sparse-share`를 같은 순서표로 검사한다. 각 설정의 SHA-256과 원본 `auto` 해시를 두 게임 사이에서도 대조한다. 새 프로필로 회차별 위치와 직전 설정이 균형을 이루도록 배치한다.
- [헬테이커](../dev/helltaker-frames.mjs)는 실제 퍼즐판과 왼쪽·아래 이동을 식별하고 마지막 이동부터 18초를 센다. [A01](../dev/compare-trackmania.mjs)은 `--function-bodies`로 각 설정의 첫 이동과 고정 입력 주행, 조향 이벤트 전달 후 다음 화면, 정상 종료를 대조한다. `--check-reference`로 각 주행의 HUD 161점을 따로 검증한다. 이번 16회에서 기준과 다른 표본은 없었다. 입력 지표는 물리 시뮬레이션에서 조향 효과가 나타날 때까지의 시간을 보장하지 않는다.
- [두 게임 무추적 비교](PROGRESS.md#inline-game-square)는 게임마다 4설정 × 4회다. 실제 설치·호출 수는 [별도 추적](PROGRESS.md#inline-heat-trial)에서 관찰했다.

<a id="indirect-guard"></a>

### P6.6 · 간접 호출의 단일 목적지 예측

- [후보 선정](tier2/trace/demand.mjs)은 서로 다른 페이지를 오가는 Tier 1 관측과 피호출자의 복귀 PC에서 후보를 고른다. [워커](tier2/specialize/function-options.mjs)와 [공통 컴파일러](tier2/trace/call_members.mbt)는 실제 간접 CALL의 끝과 피호출자·호출자·복귀점의 변위를 독립 확인한다. `pulmu:calls` v5의 28바이트와 설치 시의 페이지 세대를 대조한다. 직접 호출용 인라인과 중첩은 허용하지 않는다. `auto-indirect-share`에서만 간접 호출을 추가한다.
- [실행](compiler/backend/wasm/direct_calls.mbt)에서는 원래 시점에 목적지를 읽고 복귀 주소를 쓴 뒤 **실제 PC**를 확인한다. 가드 실패 시 CALL을 완료한 상태로 디스패처에 돌아간다. `guarded indirect calls`는 i386과 AMD64의 레지스터·메모리·스택 별칭, 원본 읽기와 PUSH 오류 순서, 자기 자신·자기 복귀점·다른 목적지, 복귀 주소 변경, 세대 변경, 짧은 예산, 워커 응답 바꿔치기와 반복 실패 후 철회를 대조한다.
- [호출 재생](../dev/bench-pulmu-calls.mjs)의 `--indirect --site 호출자,목적지,복귀점 --abi live,adaptive`에 `--check-cuts`와 `--prepared`를 적용한다. [객체 비교](bench/object-call.wat)와 [TLS 조회](bench/tls-call.wat)는 직접 구현이다. 평탄한 PE32 또는 GS를 쓰는 AMD64의 녹화된 매핑과 주소 범위를 전제로 하며, 다른 페이지·호출 대상·예외·선점에 대비하는 일반 실행기 비용은 포함하지 않는다. 계수기·스택·오류 값·분기 결과와 프레임은 참조 실행기에 맞춘다.
- 컴파일러 `f3ee1cd7ab9a`, `vguard408`에서 집중 136개, Wasm 184개, GC·네이티브 182/182개, 전체 Node 884개와 도구 64개 통과. 공유·단독 각각 일반 217건, DLL 34건, 관측 97건, 고정 771회와 중간 예산 88,618개가 일치했다. 기존 호출 230개 창의 전체/독립 예산 240,472/180,087개와 중첩 예산 24,834개를 대조했고 해당 모듈 해시 432+24개가 유지됐다. `gv408`은 두 매핑에서 각각 간접 호출 272회, 일곱 구성 각각 7,389개 예산을 추가 검사했다.

<a id="indirect-pair"></a>

### P6.6 · 두 목적지 비교

- [벤치마크](../dev/bench-pulmu-calls.mjs)에 `--indirect --site 0x438b49,0x4379c0,0x438b6b --other-target 0x437380 --abi adaptive --calculation object-call`과 녹화 하나를 준다. `--check-cuts`로 모든 예산을 검사한다. 다른 피호출자는 독립 Tier 1 바인딩을 유지하고, 같은 호출에 단일 가드와 두 목적지 가드를 적용한다. 미스 시 실제 디스패치가 필요해 `--prepared`는 허용하지 않는다.
- 워커 요청 `indirectCall:"pair"`는 기존 Return 규약을 따르며 독립적인 공개 진입을 합치지 않는다. [두 본문의 검증](tier2/trace/hot_path.mbt)은 같은 페이지에서 중복된 바이트, 그래프 사이로 넘어가는 간선, 합계 32블록·192명령 초과를 거절한다. v6은 대안 PC까지 네 변위를 36바이트에 넣는다. 워커 결과 바꿔치기, 실제 셋째 목적지, 두 번째 대상 안의 PC로 바뀐 RET, 스택 별칭과 짧은 예산을 두 ISA에서 대조한다.
- `b1638a90` 컴파일러 `ef72f733be70`의 집중 144개, Wasm 184개, GC·네이티브 182/182개, Node 886개, 도구 65개가 통과했다. `vpair409`는 [앞 단계](#indirect-guard) 전체 재생과 432+24개 호출 모듈 해시, `gv379`는 단일 목적지 70개 해시와 양쪽 매핑 합계 103,446개 예산이 일치했다. `pc379`는 추가로 공유·단독 각각 295회 호출, 일곱 구성마다 8,148개 예산을 검사했다.

<a id="indirect-votes"></a>

### P6.6 · 여러 호출자가 공유하는 간접 목적지와 반복 실패

- [후보 선택](tier2/trace/demand.mjs)은 같은 호출자와 목적지의 반복 전이를 전제로 복귀 관측을 우선한다. 후보와 맞는 RET가 없을 때만 같은 페이지에서 충분히 실행한 직후 블록과 끝이 맞는 FF /2의 ModR/M·SIB·변위를 확인한다. 상충하는 RET나 여러 해석이 나오면 보류한다. 이 검사는 워커에 요청할 근거이며, [명령 경계와 실제 CALL 증명](tier2/trace/hot_path.mbt)과 실행 중 대상 비교를 그대로 거친다.
- [디스패처](runtime/dispatch/account.mbt)의 `watchGuard`는 바인딩별로 CALL까지의 정확한 완료량과 예상 목적지를 보관한다. 서로 다른 대상으로 빗나간 여덟 연속 표본도 복원을 요청할 수 있다. 적중 직후 예산 소진, 더 긴 경로, 큐 처리 전 적중과 재설치를 구분한다. 해당 호출자의 기존 Tier 1만 복구하고 피호출자나 다른 호출자의 바인딩은 유지한다.
- `601241fb`의 `pkg-votes418`에서 [워커](../lib/tests/pulmu-workers.mjs)와 [디스패처](../lib/tests/pulmu-moonbit.mjs)를 포함해 집중 148개, Wasm 184개, GC·네이티브 182/182개, Node 889개와 도구 65개가 통과했다. 컴파일러 `0198d47e1e69`로 `vvotes418`의 일반·DLL·관측·고정 재생, 공유·단독 각각 88,618개 예산과 호출·중첩의 432+24개 모듈을 대조했다. `gv380`·`pc380`의 간접 호출 112개 모듈과 217,518개 예산도 [앞 단계](#indirect-pair)와 같다.
- 두 게임의 `auto-adaptive-share`와 `auto-indirect-share`를 같은 빌드에서 비교한다. 새 프로필과 순서 교대를 적용하고 상세 기록은 별도로 수집한다. [실험 판정](PROGRESS.md#indirect-votes).

<a id="call-credit"></a>

### P6.7 · 분기가 있는 호출의 실행 예산

- [예산 계획](compiler/backend/wasm/call_slice.mbt)은 진입점에서 도달 가능한 비순환 피호출자 20블록까지 검사한다. 끝까지 도달할 때 필요한 최소·최대 명령 수를 역으로 계산하고, 짧은 경로에 포함되지 않은 첫 블록에서 추가 예산을 확인한다. 합류에서는 최소 보장을 적용한다. 미포함 목적지는 해당 블록을 시작하기 전의 이탈이다. 순환·중첩·여러 진입 별칭·중단 가능한 명령에는 기존 검사를 남긴다.
- 단순 호출자에 대해서는 [공개 진입점](compiler/backend/wasm/direct_calls.mbt)이 호출자와 최소 피호출량을 검사한다. 길이가 다르면 복귀 후 소비 블록은 자체 검사한다. [간선](compiler/backend/wasm/dispatch.mbt)은 잔여 명령이 보장된 내부 목적지에서만 예산 소진 검사를 생략한다. [선행 플래그와 레지스터](compiler/optimize/exit_flags.mbt)는 실제 목적지 가드를 통과하기 전까지 복원할 수 있어야 한다. 코드 세대·공유 쓰기·호스트 신호 및 1,024명령 상한을 유지한다.
- [회귀 검사](../lib/tests/pulmu-moonbit.mjs) `private budget`은 i386·AMD64에서 같은 길이와 가변 길이 경로, 양쪽 반환, 내부를 가리키는 변조된 RET, 순환, 추가 가드 직후의 접근 오류와 실행 중 코드 변경을 검사한다. 각 진입점에서 모든 짧은 예산의 중간 프레임과 재개 결과를 대조한다.
- `32008f00`의 `pkg-credit411`(`a968fda96295`)로 집중 152개, Wasm 184개, GC·네이티브 각 182개, Node 893개와 도구 65개 통과. `vcredit411`은 공유·단독 각각 일반 217건, DLL 34건, 관측 97건, 고정 771회와 예산 88,618개를 대조했다. 기존 호출·중첩 432+24개 모듈은 동일하다. `gv381`·`pc381`은 간접 112개 모듈에서 예산 217,518개를 대조했고 적응형 14개만 바뀌었다.
- [호출 재생](../dev/bench-pulmu-calls.mjs)의 `--compare-runtime`은 양쪽 컴파일러에 똑같은 스냅숏을 준다. `--calculation fpstatus --tail 9 --abi adaptive --prepared`와 `--check-cuts`로 [직접 Wasm](bench/fpstatus.wat)의 PE32 호출 두 구간을 따로 검사한다. `b162c9eb`에서 재생 92건, 두 녹화의 51회씩 53·30명령과 각 구성의 4,233개 예산을 대조했다. 직접 구현은 비어 있는 x87 스택, TOP 0, 최근접 반올림, 단정밀도 제어와 마스크된 예외, 평탄한 세그먼트, 한 페이지 안의 검증한 스택만 처리한다. 정상 경로에서 실제 쓰기, 반환지, FSW·FIP·FDP·FOP 및 pop 후 물리 슬롯의 80비트 값을 대조한다. 임의의 매핑·제어 변경·중간 이탈 처리는 JIT에만 들어간다.
- `47bcbe95`의 `pkg-prefix426`(`ba812adfc9de`)은 선행 블록이나 동적 소비자 RET가 있을 때 실제 피호출자 입구에서만 최소량을 검사한다. [조건부 커밋](compiler/backend/wasm/values.mbt)의 부분 갱신은 남은 예산을 내부에 다시 쓰지 않고 실제 PC를 내보낸다. 빈 스택의 64비트 저장은 수치 가드로 저장 전 이탈, 80비트 저장은 마스크 여부에 따라 불확정값 저장·pop 또는 상태만 갱신한 뒤 FWAIT에서 예외를 전달하는 경우까지 확인했다.
- `vprefix426`에서 집중 155개, Wasm 184개, GC·네이티브 각 182개, Node 896개와 도구 65개 통과. 위 재생 전체와 강제 예산을 다시 검사했다. `gv382`·`pc382` 포함 568개 기존 모듈의 해시는 직전 빌드와 일치했고 `cut426`은 의도한 적응형 본문만 달라졌다. [V8·실게임 판정](PROGRESS.md#call-credit).

<a id="single-bounds"></a>

### P8.2 · x87 산술식의 입력 조건

- [산술식의 증명](compiler/optimize/single_bounds.mbt)은 [함수 단위 분석](compiler/optimize/leaf_bounds.mbt)과 이진 격자 간격, 크기 상한, 곱의 여유분 배분을 공유한다. 양방향으로 사용처를 따라 제약을 교차하고 부호, 역수의 0, 제곱근의 음수, 상쇄와 곱셈의 중간 반올림을 구별한다. 부분적으로 증명할 수 있는 식은 나머지 결과 검사만 유지한다. 임의의 80비트 입력에는 메모리에서 읽은 값의 하한을 적용하지 않는다.
- [경계 검사](compiler/optimize/single_bounds_wbtest.mbt)는 두 ISA에서 디코딩한 명령을 사용한다. 곱을 그대로 반환할 때, 뺄셈에 쓸 때, 같은 입력에 서로 다른 제약이 걸릴 때, 역나눗셈 후 제곱의 결과 검사가 남는 경우와 제곱근의 부호 검사를 확인한다. [방출기](compiler/backend/wasm/x87.mbt)는 순서, 반올림, sticky PE와 최종 C1, 원래 저장과 이탈 경계를 유지한다.
- [CPU 대조](../lib/tests/pulmu-x87.mjs) `x87 arithmetic input bounds and native snapshots`는 `PULMU_X87_ORACLE`에 기존 실기 도구를 지정하면 직전 연산에서 얻은 80비트 물리 슬롯과 상태를 다음 연산에 넣는다. 47입력 × 4개 선행식 × 4개 산술 × 2개 ISA에서 참조와 실기 1,504쌍을 비교한다. 각 티어에서 참조와 명령 경계 7,144개를 대조하고 남은 예산으로 재개한다. 0·최소 정상·최대 유한·NaN·무한대, 곱의 단계별 한계 양쪽, 제어 워드, PE, C1과 TOP 회전을 포함한다. 실기 도구를 지정하지 않은 환경에서도 티어별 대조는 실행한다.
- [V8 실행 진단](../dev/pulmu-cycle-ops.mjs)은 `fed77198`부터 기존 정상수 검사, 곱·몫의 영점 검사, 한정 입력과 함수 본문의 입력 검사를 구분한다. [매핑 계수](bench/mapping-probes.mjs)는 `945bfd61`부터 프로필에 따라 별도 Tier 1으로 끝나는 경우 실제 후속 본문까지 연결해 참조와 비교한다. 첫 진입의 태그 미스 후 정밀 실행과 Tier 1에서 완료한 명령을 나눠 센다.
- `19478b7d`의 `pkg-single412`(`406c11ab2380`)에서 집중 156개, 최종 MoonBit Wasm 185개·GC와 네이티브 각 183개(`sg431`), Node 898개, 도구 66개 통과. `vsingle412`는 공유·단독 각각 일반 217건, DLL 34건, 관측 97건, 고정 771회와 명령 예산 88,618개를 검사했다. 각 조건에서 범용 Tier 2는 29개 중 PE32 25개가 바뀌었고 Tier 1 해시 전부와 AMD64 보간은 유지했다. 호출 432개 중 320개, 중첩 24개 중 20개의 최적화 본문이 바뀌었다. `gv383`·`pc383` 112개 간접 호출은 같은 코드로 예산 217,518개를 대조했다. [수치와 판정](PROGRESS.md#single-bounds).

<a id="single-product"></a>

### P8.3 · 중간 곱 하나를 f32로 유지

- [사용처 검사](compiler/optimize/single_bounds.mbt)는 정상 범위를 증명한 곱 중 덧셈·뺄셈에 쓰이는 것 하나만 고른다. 저장, 부호 연산, 비교와 복구용 물리 슬롯, pop 후 남은 이미지에 노출되면 기존 정수 비트 표현을 사용한다. [반올림 방향](compiler/backend/wasm/x87.mbt)은 유한한 두 입력의 절댓값을 f32로 비교한 뒤 기존 binary64 잔차 계산을 유지한다.
- [로컬 선언](compiler/backend/wasm/encoding.mbt)은 호출 규약과 독립적으로 물리 번호 순서를 유지한다. 한 식 안에서만 SSA 번호를 해석하고 식을 닫으면 저장 위치만 재사용한다. [실행 검사](../lib/tests/pulmu-moonbit.mjs) `guarded binary32`에서 ADD·SUB·역방향 SUB, 피연산자 중복과 저장 후 재사용, 비활성 슬롯이 곱을 요구할 때의 제외를 확인한다. `x87ProductLocals`는 정적으로 선택한 위치의 수다.
- `vtyped415`(`63863e85e534`)에서 집중 156개, Wasm 185개, GC와 네이티브 각 183개, Node 898개와 도구 66개가 통과했다. [입력 범위 단계](#single-bounds)와 같은 녹화·강제 예산·실기 검사를 반복했다. 양쪽 메모리 조건에서 Tier 1·헬테이커 보간·간접 호출은 그대로다. 범용과 고정 각각 25개씩, 호출 320개, 중첩 20개가 바뀌었다. [V8 및 실행 결과](PROGRESS.md#single-product).

<a id="borrow-arg"></a>

### P8.4 · 독립 진입에서 같은 페이지의 인자 읽기

- [분석](compiler/optimize/float_leaf.mbt)은 [기존 증명](compiler/optimize/leaf_pages.mbt)이 있는 읽기만 고른다. 스택에서 읽은 포인터가 이번 호출에서 번역한 페이지를 가리키는지, 읽기 권한과 범위가 맞는지 검사한다. 주소의 일치 조건을 만족하지 않으면 해당 주소를 직접 확인한다. [방출기](compiler/backend/wasm/float_leaf.mbt)는 인자 한 번의 표본을 주소와 계산에 사용한다. 같은 물리 주소에 대한 다른 매핑의 권한을 대신할 수 없다. 호출 간에 데이터나 검증 결과를 넘기지 않는다.
- [`Whole x87 function`](../lib/tests/pulmu-moonbit.mjs)은 두 반환, 예산 1부터 반환 직후, 태그 유무와 두 세대 마스크를 교차한다. 변위 80·4092의 읽기 성공, 24의 쓰기 겹침, 4094의 페이지 분할, 읽기 전용 변경과 재허용을 확인한다. 쓰기 금지 시 같은 인스턴스에서 정밀 실행과 재개를 합쳐 4명령, PC +11이다.
- [보조 스레드](../lib/tests/pulmu-moonbit-worker.mjs)가 다른 가상 주소에서 같은 물리 페이지에 3.0f를 쓴다. 주 실행기가 포인터를 읽고 검사를 끝내기 전으로 시점을 고정한다. 그래프 완료 횟수 0, 재개 포함 18명령, 참조 프레임·데이터 일치와 소유권 해제를 확인한다.
- `vleaf427`(`f14e2a06d178`)에서 집중 160개, Wasm 185개, GC·네이티브 각 183개, Node 898개와 도구 66개가 통과했다. [입력 범위 비교](#single-bounds)와 같은 전체 재생과 강제 이탈을 통과했다. 양쪽 메모리에서 Tier 1·경로 고정·간접 호출의 해시가 같다. 범용은 벡터 4개, 호출 320개, 중첩 20개의 모듈이 바뀌었다. [시간과 생성 코드](PROGRESS.md#borrow-arg).
- [두 게임 비교](PROGRESS.md#proof-games)는 빌드 4개를 교대해 게임별 16회를 검증했다. 조향 키를 포함한 HUD 표본 2,576개가 모두 기준과 일치했다.

<a id="local-liveness"></a>

### P8.5 · 실제 분기에서 로컬 생존 범위 확인

- [진단 실행](../dev/profile-pulmu-cycle.mjs)에 `PULMU_TRACE_LOCALS=1`을 지정하면 `proof.json`의 `inspection[].operations.{cold,warm}.live`에 기록한다. [실행 경로 추적](../dev/pulmu-local-trace.mjs)은 원본과 같은 입력에서 프레임과 페이지를 검사하는 별도 사본만 사용한다. V8 표본과 시간 측정에는 원래 Wasm을 쓴다.
- 완료 명령 수별로 실행한 `local.get/set/tee`를 역순으로 읽고, 정의보다 앞서 읽힐 로컬의 최대 동시 개수를 계산한다. `peak`와 `peakByType`은 매개변수 슬롯을 제외하며 `peakWithParams`에는 매개변수도 들어간다. Wasm 피연산자 스택과 V8 레지스터는 제외한다. 한 창에서 진입 횟수가 하나가 아니면 `skipped`로 분리한다.
- 서로 다른 정의가 도착한 읽기 지점을 합류로 센다. `copies`는 서로 다른 로컬 사이에서 바로 이어진 get 또는 tee와 set 또는 tee다. `viaCopy`는 이 복사가 마지막 정의인 합류 지점의 읽기 횟수다. 기계어 이동 여부는 [V8 보고서](../dev/report-pulmu-v8.mjs)에서 별도로 본다. [단위 검사](../dev/report-pulmu-v8.test.mjs)는 분기별 대입·루프 역간선·반복 진입·초기화와 선택한 함수의 범위를 확인한다. `7113a804`에 대해 진단 도구 68개가 통과했다.

### 비용 분해와 V8 진단

- `--compare-runtime DIR`을 지정하면 두 빌드에서 내장 실행 모듈과 순환 범위가 같은지 확인하고 같은 스냅샷에서 양쪽 컴파일러의 단독·디스패처 결과를 교대 측정한다. `candidate`로 시작하는 행이 비교 빌드다. 두 조건 모두 실제로 선택한 티어에서 전 명령을 마쳐야 한다.
- `--boundaries`는 고정 Tier 2를 전체 구간에 한 번 호출한 경우, 매 바퀴 프레임을 내보내는 경우와 실제 디스패처로 복귀하는 경우를 구분한다. `dispatchSplit`은 매 바퀴 첫 명령 직후 예산을 끊는다. 중간 종료 상태를 참조 실행기와 대조하고 실제 호출 및 하위 티어 재실행량을 보고한다. `--memory shared`는 독자 두 명을 등록한다. 동시에 쓰는 스레드는 없다.
- `--widths`는 4 GiB 미만의 재생 전용 물리 메모리에서 실행 모듈·메모리 어댑터·본문을 같은 `wasm-opt`로 처리한다. `M32`에만 `--memory64-lowering`을 적용한다. 게스트 주소와 공통 프레임, 호출 인자의 폭은 양쪽 모두 그대로 둔다. `body`가 고정 Tier 2이고 `current`는 별도로 생성된 현재 Tier 2다. PE32의 `projected`는 하위 32비트만 쓰는 덧셈·뺄셈·곱셈과 마스크를 좁힌다. 주소 외의 정수식도 포함하며 `costs.arithmetic`과 `costs.masks`가 각각 변환한 식의 수다. 직접 작성한 계산도 두 폭으로 대조한다. 재생 중인 모듈과 데이터를 실제 프로세스에 연결하지 않는다.
- `--page-loop 0xeebc40 --lengths 13,16`은 한 페이지 안에 있는 순환의 두 경로를 함께 비교한다. 고정 Tier 2는 선택한 순환에 실제로 들어 있던 블록 경계만 받는다. 양쪽 분기의 합류와 종료 PC, 완료한 명령 수를 각 입력에서 검사한다. 한 길이만 고르면 다른 경로에만 있는 블록은 제외한다.
- `--page-call 0x9b73d0,0x9b74ac --lengths 36,57,78,99,124,143`은 A01의 다른 단일 페이지 함수에서 실제 호출로 진입해 지정한 `RET`으로 끝난 구간을 선택한다. 호출자 쪽 `CALL`은 시간에 포함하지 않는다. 중첩 호출·서비스·외부 입력이 있는 구간은 제외한다. 각 호출에서 원래 스택과 입력을 복원하고, 복귀 PC를 포함한 프레임·페이지와 완료량을 대조한다. 단위는 호출당 ns이고 `--widths` 또는 `--costs`와 함께 사용할 수 있다.
- `--page-call 0x9b73d0,0x9b74ac,0x9b757e --lengths 36,57,78,99,124,143 --calculation vector`는 두 복귀 지점을 포함해 [선분과 축 정렬 상자의 분리축 검사](bench/vector.wat)를 매번 직접 수행한다. 세 축과 외적 세 성분의 여섯 거절 지점과 겹침 판정을 대조한다. 마지막 거절과 겹침은 모두 143명령이지만 반환값과 비교 상태가 다르다. 배정도 상수의 정확한 단정도 표현, 입력과 스택 쓰기의 비겹침, 빈 x87 스택과 반올림 조건을 미리 확인한다. 사전 확인한 주소·권한, 동시 접근, 도중 예산·예외·무효화 처리와 복구를 측정 중 생략한다. 종료 상태에서 관찰되지 않는 중간 저장은 생략하지만 마지막 스택 바이트와 비활성 80비트 셀은 그대로 비교한다.
- [호출과 복귀 사이의 중도 이탈](bench/leaf.mjs)은 같은 명령열·모듈의 공개 진입점과 원래 순서, 호출자 PC, 스레드, 이웃 코드와 메모리 한도를 검사한다. `--page-call 0x9b73d0,0x9b74ac,0x9b757e --lengths 57,78,99,124,143 --calculation vector --leaf-site 0x569a92 --loop-profile FILE --float-arms`는 같은 Tier 1 간선 빈도로 기본 경로와 추가 x87 분기를 포함한 후보를 만든다. 짧은 36명령 경로는 기본 경로의 38명령 진입 검사 때문에 이 비교에서 제외한다. 원래 Tier 1 본문으로 이어지면 준비된 두 본문을 Wasm으로 호출하고 별도로 디스패처를 통과시켜 진입 수와 완료량을 확인한다. `--check-cuts`는 매 명령 예산의 이탈 직후와 재개 뒤의 최종 상태를 대조한다.
- [자주 실행하는 x87 분기](tier2/trace/hot_path.mbt)는 명시적 실험에서만 확장한다. `profiled x87 leaves`와 `sampled leaf`는 i386과 AMD64에서 합류와 독립 반환, 변경된 반환 주소, 예외·짧은 예산, 반올림 정밀도·상태·태그 변화와 드문 분기의 제외를 검사한다. [주행 설치 기록](../dev/trackmania-clock.mjs)은 설치에 성공한 영역의 순환 여부와 기본 경로·전체 블록 수를 남긴다.
- `--costs`는 단독 매핑에서만 사용할 수 있다. `--calculation plane|triangle|vector|stereo`와 함께 쓰거나 직접 계산이 없는 PE32 호출 루프나 단일 페이지 함수에 쓴다. 여러 주소가 매핑 검사를 공유하면 같은 실패 지점으로 향하는 임대·표 유무 검사는 한 번만 세고 각 범위와 변환은 따로 확인한다. 실제로 거친 페이지 조회는 `costs.indexed`, 범위 검사와 분기는 `costs.choices`에 남는다. 생성한 Wasm을 다시 조립한 `reassembled`가 비용 분해의 기준이다. 한 번도 실행하지 않은 분기와 두 방향이 모두 관측된 분기는 고정하지 않는다. 직접 주소는 모든 방문에서 실제 매핑을 검증하고, 스칼라 대조군은 원래 헬퍼의 결과와 MXCSR을 별도로 검사한다. `combined`는 여러 의미를 함께 제한한 대조군이다. 저장된 입력 밖에서의 오류·변경·외부 신호는 보존하지 않으므로 제품에 설치할 수 없다.
- x64 Node와 WABT에서 `node dev/profile-pulmu-cycle.mjs NEW_DIR --targets tier2,fixed,stereo --ms 12000 -- --runtime DIR --page-loop 0xec4c50 --lengths 155 --calculation stereo STEREO.json`으로 코드와 PC 표본을 얻는다. 첫 인수는 새 디렉터리이고 `--` 뒤의 옵션은 순환 비교와 같다. `--rounds`, `--warmup`, `--save-wasm`, `--out`은 진단 도구가 지정한다.
- `wasm/`에 검증한 모듈을 보존하고 실행 복사본에 함수 이름만 추가한다. `proof.json`의 해시로 원본을 대조한다. 시계와 입력 복원 비용이 표본을 가리지 않도록 128회씩 묶어 이전에 달라진 바이트와 전체 레지스터를 매번 복원한다. 매 호출 완료량, 최초 및 묶음 종료 시 프레임·전체 페이지를 검사한다. `v8.txt`와 `profile.log`에서 같은 주소·이름의 컴파일을 찾는다. `report.json`의 `covered`는 최적화 본문 안에서 직접 PC 표본을 얻은 기본 블록의 합이다. 표본이 부족한 블록이나 헬퍼 내부의 시간을 포함하지 않는다. `stackReads`와 `stackWrites`는 프레임 포인터 아래의 실제 접근을 센다. 일부가 컴파일러의 임시 저장소일 수 있다. `explicitBounds`는 V8 x64의 16GiB 경계 상수 비교만 세며 보호된 메모리 접근은 따로 센다. 진단 세션의 소요 시간은 성능 수치로 사용하지 않는다. 로그는 로컬에만 보관한다.

### 배열과 변환

- `node dev/bench-pulmu-cycle.mjs --runtime DIR --array-walks --page-loop 0xeeb710 --lengths 10 --rounds 0 --warmup 0 RECORDING`으로 헬테이커 초기화의 정수 배열 루프를 검사한다. 변환 루프는 `--page-loop 0xeeb740 --lengths 12`다. 실제 PC와 길이는 기록에서 확인한다. 같은 빌드의 후보에만 다중 배열 범위 검사를 적용하고 단독·공유 각각 프레임과 페이지를 확인한다. `candidate`의 `arrayLoops`는 생성한 위치 수다. 기본 게임 실행은 이 옵션을 사용하지 않는다.
- `node dev/bench-pulmu-cycle.mjs --runtime DIR --array-walks --page-loop 0xec4c50 --lengths 155 --calculation stereo --memory exclusive --rounds 52 --warmup 768 --repeats 192 RECORDING`으로 위치 누산과 인덱스 읽기가 섞인 루프를 비교한다. `--memory shared`로 동기화가 필요한 조건도 검사한다. [부분 범위 분석](compiler/optimize/array_walk.mbt)은 쓰기에 필요한 모든 주소와 읽기 중 일부를 증명한다. 나머지 읽기와 별칭은 게스트 순서를 따른다. `partial array walks`에서 i386과 AMD64의 동적 주소, 같은 물리 페이지를 가리키는 두 주소, 부분 겹침, 읽기 전용·미매핑·권한 회수, 짧은 예산과 마지막 페이지를 검사한다.
- 같은 명령에 `--loop-profile PROFILE.json`을 추가하면 `entries`의 Tier 1 단일 헤더 중 해당 PC의 방문 수가 가장 큰 기록을 사용한다. 원래 모드·메모리 상한과 코드 창 키를 검사하고, 현재 컴파일러로 만든 Tier 1의 명령 수와 관측 형식을 대조한 후 표본을 공급한다. 이 비교에서 `--array-walks`는 두 종류의 Tier 2에만 적용한다. [연결한 진입점 검사](compiler/optimize/array_walk_test.mbt)는 같은 페이지에서 원래 세그먼트 가드와 모든 중간 PC를 보존하고 페이지를 넘거나 제어가 끊기는 복제를 거부하는지 확인한다.
- `partial array walks`는 두 순서의 중간 진입점과 그 이후 첫 역방향 분기, PE32의 비영 DS 베이스, AMD64 묶음 저장의 페이지 분할을 검사한다. 분할로 이탈하면 두 저장 직전의 프레임과 페이지를 확인하고 Tier 0으로 재개한 뒤 첫 저장과 두 번째 저장의 오류를 참조 실행기와 대조한다.
- [공유 범위 검사](compiler/backend/wasm/array_walk.mbt)는 매핑과 데이터의 수명을 구별한다. 주소를 재사용할 때도 읽기는 잠금 소유 여부 또는 쓰기 전후의 세대를 검사하고, 쓰기는 해당 물리 페이지의 잠금 아래에서 수행한다. `partial array walks`는 세대 포화, 잠금 마스크 0·192, 가상 주소 별칭, 도중 서비스 진입의 모든 잠금 해제, 단일 읽기의 페이지 분할, 차가운 태그를 채운 다음 순환과 마지막 예산에서의 불필요한 조회를 대조한다.
- `private array walks`는 두 ISA에서 전진·후진, 여러 가상 주소로 겹친 저장, 페이지 끝, 읽기·쓰기 권한, 주소 순환, 예산, 실행 코드 별칭과 임대 회수를 검증한다. `leased array walks require`는 재생의 두 조건에서 같은 명령 수와 티어를 확인한다. `single and packed narrowing`과 `direct SSE narrowing`은 변환의 누적 플래그, 마스킹하지 않은 예외, 후속 레인 실패와 상위 레인을 검사한다.

### 루프 마지막 분기의 프레임 왕복

[이탈 구간 비교](../dev/bench-pulmu-exit.mjs)는 진입 PC, 첫 블록의 직후 PC, 마지막 블록 PC와 그 직후 PC를 받는다. 예를 들어 로컬 A01 기록 하나에서 다음처럼 비교한다.

```sh
node dev/bench-pulmu-exit.mjs --runtime DIR --extend-exit --edge 0x9cec52,0x9b73d0,0x9cec13,0x9cc130 --pair-only --memory exclusive --checkpoints --slots --rounds 0 --warmup 0 A01.json
node dev/bench-pulmu-exit.mjs --runtime DIR --extend-exit --edge 0x9cec52,0x9b73d0,0x9cec13,0x9cc130 --pair-only --memory shared --rounds 60 --warmup 256 --repeats 64 A01.json
```

- [경로 선정](bench/hot-path.mjs)은 해당 기록을 Tier 1으로 실행해 얻은 방문 수, 처음 두 블록의 연속 실행과 분기 방향을 사용한다. `--pair-only`는 두 페이지의 진입점만 후보에 제공한다. 생략하면 다른 호출 관계도 탐색한다. 실행 모듈, 훈련용과 일반 Tier 1 본문, Tier 2 진입점과 마지막 블록을 제외한 경로가 같아야 한다. 실제 승급은 게임에서 따로 확인한다. `--extend-exit`는 같은 빌드에서 마지막 블록 확장만 켠다. 기본 승급은 확장을 요청하지 않는다. 이전 실험의 별도 빌드를 비교할 때는 `--compare-runtime NEW`를 사용한다.
- [구간 선택](bench/exit.mjs)은 외부 쓰기·다음 순환·다른 마지막 블록을 건너지 않는다. `--checkpoints`는 원래 입력에서 명령 단위로 예산을 끊고, 끝까지 재개한 뒤 참조와 완료량·CPU 상태·전체 페이지를 비교한다. 중단 때에는 짧은 예산 처리도 허용한다. 전체 예산으로 실행한 `audit`은 처리 티어와 완료량을 확인하고 복구·실패·짧은 예산이 생기면 거부한다.
- `audit.inputs/outputs`는 본문 호출 수와 정적 배치의 곱이다. [`--slots`](bench/slots.mjs)는 시간 측정 후 별도 실행에서 생성된 JIT 본문과 그 안의 헬퍼가 실제로 접근한 프레임의 8바이트 슬롯을 센다. PC·정지·오류를 포함하며 잠금 메타데이터 두 슬롯과 공통 실행 모듈의 접근은 제외한다. 카운터는 재생 메타데이터의 빈 영역에 둔다. 계수 전후의 호출·티어·완료량과 결과가 같아야 한다.
- `--save-wasm NEW_DIR`은 진입·상대·마지막 블록에 대응하는 Tier 1 페이지와 두 Tier 2 본문을 별도로 보관한다. 동일한 Tier 1 페이지가 두 역할을 맡을 수 있다. 재생 검사 `exit ranges`, `replay checks a loop departure`와 컴파일러 검사 `a busy loop exits`에서 중간 편집, 잘못된 분기, 예산, 게스트 스택 경계와 드문 이탈을 확인한다.
- [세 조건 동시 비교](../dev/compare-trackmania.mjs)의 `--promotion-builds`는 첫 라운드에 후보 빌드의 `worker`, 이전 빌드의 `paths`, 후보 빌드의 `paths`를 순서대로 두고 A·B·C로 부른다. ABC, BCA, CAB, CBA, ACB, BAC 순으로 얻은 `tm.json` 18개씩을 실행 순서대로 전달한다. 두 비교축의 빌드와 정책, 같은 게임·설정·입력, 독립 실행과 고정 HUD를 요구한다. 설치된 루프가 0개인 경우도 포함한다.

## 시작 구간의 프로필과 코드 재사용

[실험 도구](../dev/pulmu-reuse.mjs)는 빌드 결과를 메모리에서만 수정한다. 선행 실행은 프로필과 함께 실제 컴파일에 쓰인 코드 바이트와 Wasm을 **로컬 전용** PLM4 팩에 담는다. 게임과 DLL의 코드가 포함되므로 공유·커밋하지 않는다. 직접 생성하고 신뢰하는 디렉터리만 지정한다. 해시는 파일 변조를 인증하는 서명이 아니다.

```sh
node dev/bench-helltaker.mjs --engine seed=learn=DIR --trace-pulmu --out build/ht-train
node dev/bench-helltaker.mjs --engine base=worker=DIR --engine cold=promote=DIR --engine history=reuse-profile=DIR --engine one=reuse-tier1=DIR --engine two=reuse-tier2=DIR --reuse-from build/ht-train/round-1/engine-seed/reuse --measure 3 --rounds 5 --out build/ht-start
```

- `DIR`은 동일한 테스트 런타임이다. 트랙매니아는 기존 A01 고정 주행 명령에 `--tm-engine learn --trace-pulmu --out build/tm-train`을 적용한다. 다음 실행은 `--tm-engine worker`, `promote`와 세 재사용 모드 각각에 독립 출력 디렉터리를 사용한다. 재사용할 때만 `--reuse-from build/tm-train/reuse`를 추가한다. 모든 실행은 별도 Chrome 프로필에서 시작한다. 측정 라운드마다 순서를 바꾸고 고정 조향과 속도·거리를 다시 검증한다.
- `worker`는 비동기 Tier 1, `promote`는 새 프로필의 자동 승급이다. 나머지 세 조건은 동일한 승급 정책에 같은 선행 기록을 제공한다. `reuse-profile`은 프로필만 읽는다. `reuse-tier1`과 `reuse-tier2`는 차례로 Tier 1과 Tier 2의 실제 요청에 응답할 수 있는 팩을 추가한다. 기본 제공 Tier 3 팩은 모든 조건에서 끈다. 컴파일러 큐, 설치·이탈과 최초 실행은 남아 있다. 기존 실행과 코드 키·페이지·진입점이 맞아야 재사용한다. 로컬 용량이나 영속화 정책을 결정하는 제품 경로에는 연결하지 않았다.
- 상세 추적은 별도 실행한다. `node dev/report-pulmu-reuse.mjs DIR...`에 해당 실행의 `reuse.json`을 담은 디렉터리들을 넘긴다. 헬테이커 첫 퍼즐과 A01 첫 이동에서 선행 기록과 조회를 마감한다. 실제 읽기·SHA-256·압축 해제·인덱스 구성은 팩당 한 번, 준비된 모듈 재요청은 호출별로 센다. 진단에서만 복제되는 모듈에 번호를 붙여 설치와 첫 유효 명령을 연결한다. 스레드별 상세 행은 마지막 관측까지이므로 미사용량은 상한이다. 프로필 조회와 팩 대기는 겹친다. 컴파일 합계와 스레드 시간을 시작 경과 시간에서 빼지 않는다.
- A01 시간 비교에는 `node dev/compare-trackmania.mjs --startup REPORT...`로 `tm.json`들을 실제 실행 순서대로 넘긴다. 한 라운드에 다섯 조건을 각각 한 번 실행한다. 위 명령의 순서로 `worker, promote, reuse-profile, reuse-tier1, reuse-tier2`에 0부터 번호를 붙인다. 첫 라운드는 0·1·4·2·3이고 이후 번호를 5로 나눈 나머지로 한 칸씩 옮긴다. 다섯 라운드로 실행 위치를 균형 있게 맞춘다. 열 라운드라면 여섯 번째부터 각 라운드의 순서를 뒤집어 직전 실행 영향도 균형을 맞춘다. 게임·설정·빌드·모드별 계측 코드·훈련 팩 식별자, 조향·고정 시점별 속도와 거리, 종료를 검사하고 같은 라운드의 결과끼리 비교한다.


## 원본에 포함된 동작

원본 파일은 `src/x64`를 기준으로 표시한다. 공통 모듈은 [빌드 코드](runtime/dispatch/build.mjs)에서 생성한다. 실행 중 이전 인터프리터를 호출하지 않는다.

| 원본 | 대응 구현 | 검사 |
|---|---|---|
| `decode`, `tier`, `run`, `opexec` | [디코더](tier0/decoder/decoder.wat)와 [준비](tier0/prepare/prepare.mbt)에서 선택한 명령은 [생성된 핸들러](compiler/backend/wasm/tier0.mbt)로 실행한다. | `generated decode and Tier 0`, `prepared block graphs`, `fetch truncation` |
| `alu`, `intops`, `ops*`, `jit/{alu,intx,flags}` | [산술](compiler/ir/arithmetic.mbt)·[시프트](compiler/ir/shift.mbt)·[나눗셈](compiler/ir/divide.mbt), [Tier 0 ALU](compiler/backend/wasm/tier0_alu.mbt) | `partial registers and shift counts`, `narrow carry chains` |
| `segment`, `ctrl`, `jit/branch` · 0001 | [세그먼트](compiler/ir/segments.mbt)와 [원거리 분기](compiler/ir/lift.mbt)에서 모드 변경 전에 실행 영역을 닫는다. | `far transfers terminate`, `relocatable code preserves RIP`, `live CS limit` |
| 0020 | [역방향 분석](runtime/dispatch/block.mbt)에서 Carry 소비까지 필요한 명령 수를 구한다. 짧은 예산은 현재 명령의 플래그를 남긴다. | `Tier 0 forwards carry`, `elides only flags` |
| `simd_ops`, `sse_avx`, `jit/{mmx,vec,vecf,vech}` · 0021 | [VEX](compiler/ir/vex.mbt), [정수 벡터](compiler/backend/wasm/simd.mbt), [부동소수점](compiler/backend/wasm/float4.mbt), [Tier 0 벡터](compiler/backend/wasm/tier0_vector.mbt) | `VEX packed`, `MMX refers to physical`, `packed arithmetic`, `f32x4`, [실제 x86-64 상태](../lib/tests/pulmu-sse.mjs)와 양쪽 모드의 참조 실행기·Tier 0~3 산술·비교 결과와 MXCSR, COMI·UCOMI 예외 비교 |
| `state`, `x87`, `jit/x87` | [스택](compiler/ir/fpu_stack.mbt)·[환경](compiler/ir/fpu_state.mbt), [수치 연산](x86/fp), [한 묶음의 실행](compiler/backend/wasm/x87.mbt) | `native 80-bit snapshots`, `masked x87 groups`와 아래 x87 표 |
| `jit/{common,emit,mem}`과 `src/emu/{kwemu,jitcore}` | [등록](runtime/dispatch/registry.mbt)·[호출](runtime/dispatch/dispatch.wat), [프레임](runtime/frame/frame.wat), [메모리](runtime/memory/memory.wat), [JIT](compiler/backend/wasm/region.mbt) | `dispatcher passes origin`, `common entry ABI`, `aliased`, `live epoch` |

## 공유 메모리, 코드 검증과 실행

| 패치 | 대응 구현 | 검증 범위 |
|---|---|---|
| 0002 | [공유 명령 캐시](runtime/dispatch/cache.mbt), [프로세스](../lib/process/core.c), [컴파일 작업](tier1/baseline/broker.mjs) | `shared tapes bind`과 워커 간 모듈 게시. 코드 페이지와 각 CPU의 프레임은 분리한다. |
| 0003 | [연속 바이트 대조](tier0/cache/cache.wat), [페이지 스냅샷](runtime/js/paged.mjs) | `revalidated code window`와 `shared tape compares`에서 본문·끝과 두 번째 페이지를 따로 바꾼다. |
| 0004 | [공유 슬롯](runtime/dispatch/cache.mbt), [개인 블록](runtime/dispatch/block.mbt) | `ages cold ways`, `colliding direct branches`, `evicts a hot stream` |
| 0005 | [페이지 수명](runtime/dispatch/pages.mbt), [캐시 재검증](runtime/js/paged.mjs) | `survive unrelated mappings`, `remap at a linked edge`, `rewrites its successor` |
| 0006 | [Wasm 임포트](compiler/backend/wasm/encoding.mbt), [생성 모듈](compiler/backend/wasm/engine.mbt) | `shares one linked module`, `batched DLL pages`. 컴파일러는 명령 스냅샷을 받고 실행할 때 CPU별 임포트를 묶는다. |
| 0007 | [피연산자 저장](runtime/dispatch/cache.mbt) | `shared tapes bind`, `cached x87 span`. 포인터를 공유하지 않고 각 CPU에서 피연산자를 복원한다. |
| 0008 | [명령 블록 소유권](runtime/dispatch/block.mbt), [공유 복사](tier0/cache/cache.wat) | 조회 중에만 세트를 잠그며 실행 중에는 CPU가 별도 사본을 보유한다. `shared tapes`와 동시 교체 검사를 사용한다. |
| 0009 | [꼬리 비교](tier0/cache/cache.wat) | `exact instruction span`은 마지막 바이트를 포함하고 이후 바이트는 무시한다. |
| 0010 | [가변 길이 출력](compiler/backend/wasm/encoding.mbt) | A01에서 관측한 `0x76b000`의 긴 묶음도 128 KiB를 넘어 생성·검증한다. 크기와 실행 범위는 실험 기록에 있다. |
| 0013 | [분기 연결](compiler/backend/wasm/dispatch.mbt) | `Tier 1 merges preserve`, `short budgets`, `a promotion interrupts` |
| 0014 | [코드 세대](runtime/dispatch/links.mbt), [매핑 검사](../lib/process/memory.c), [실행 예산](runtime/dispatch/dispatch.wat) | `immutable page`, `original full validation`, `mutable code polls`, `only proven immutable entries`에서 같은 페이지의 반복, 인라인한 코드와 실행 창의 끝을 검사한다. |
| 0017 | [16개 가변 슬롯](runtime/dispatch/cache.mbt) | `ages cold ways`와 [세트 수 비교](../dev/bench-pulmu-decode.mjs)로 적중, 교체, 경합과 메모리를 구별한다. |
| 0018 | [예산](runtime/dispatch/dispatch.mbt), [부분 이탈](compiler/backend/wasm/region.mbt) | `every slice length`, `short budgets`, `partial trips`. 완료한 명령만 청구한다. `retry eviction`과 `short budget and guard retries`로 주소별 승급 기록과 저장 공간 상한도 확인한다. |
| 0019 | [다중 페이지 묶음](runtime/js/paged.mjs) | `Tier 1 merges preserve`, `PE32 pages`, `a private link proves`. 빌드 완료 시 원본 페이지도 다시 확인한다. |
| 0022 | [CPU별 명령 페이지](runtime/dispatch/pages.mbt) | `after snapshot eviction`, `discontiguous tail`과 블록 교체 검사. CPU별 사본은 공유 슬롯의 퇴출을 막지 않는다. |
| 0027 | [분기 기록](runtime/dispatch/hints.mbt), [목적지 선택](compiler/cfg/blocks.mbt) | `observed indirect branches`, `observed indirect paths`, `old return address` |
| 0028 | [참조 수명](runtime/dispatch/cache.mbt), [등록 슬롯](runtime/dispatch/registry.mbt) | 실행 구간 동안 공유 슬롯 포인터를 보관하지 않아 호스트 복귀 때 공유 테이블을 순회하지 않는다. `registry reuses slots`와 퇴출 검사를 사용한다. |
| 0036 | [페이지별 구독](runtime/js/paged.mjs)과 [비동기 작업](tier1/baseline/broker.mjs) | `releases cancelled subscriptions`, `discard covered starts`. 취소·교체 시 요청의 수명과 현재 명령 바이트를 검사한다. |
| 0037 | [공통 INT3](runtime/dispatch/dispatch.wat), [연결](runtime/js/paged.mjs) | `standalone INT3 links`, `repeated one-way jump`. 단일 CC와 CD 03을 분리하고 권한 회수와 별칭 덮어쓰기를 대조한다. |
| 0038 | [진입 가드](compiler/optimize/ssa.mbt), [JIT 진입](compiler/backend/wasm/region.mbt) | `PE32 entry guards`, `live CS limit`, `alignment before translation` |
| 0039 | [매핑](../lib/process/memory.c), [변환 재사용](compiler/backend/wasm/scalar.mbt) | `section service revokes`, `reread the live mapping lease`, `mapping and section lifetime` |
| 0040 | [다중 페이지 검사](compiler/backend/wasm/dispatch.mbt), [관측된 분기](compiler/cfg/blocks.mbt) | AMD64의 상위 주소, 재배치, 간접 분기와 실행 중 매핑 회수 |
| 0041 | [세트별 첫 슬롯 예측](runtime/dispatch/cache.mbt), [반복 분기](runtime/dispatch/block.mbt) | `shared tapes bind`, `colliding direct branches`. 힌트가 틀리면 다른 슬롯을 검사한다. |
| 0042 | [SIMD 비교](tier0/cache/cache.wat) | `shared tape compares`와 정렬되지 않은 창 양 끝을 포함한 재검증 |
| 0043 | [진입점 우선 조회](runtime/js/paged.mjs), [코드 팩](tier3/pack/build.mjs) | `dense AOT links`, `irregular Win64 routines`과 브라우저의 DLL별 실제 완료 명령 수 |
| 0044 | [Win64 서비스](../lib/process/pulmu-cpu.h) | `checkBuiltinLeaves`에서 MOVABS/JMP, INT3, RET와 정렬된 스택, 코드 교체, 권한 회수 후 PC 및 명령 수를 검사한다. |

## PE32 호출과 x87

| 패치 | 대응 구현 | 검증 범위 |
|---|---|---|
| 0011 | [x87_compare](x86/fp/copy.mbt), [fp_compare](compiler/backend/wasm/x87.mbt) | FCOM·FCOMI에서 부호가 다른 유한수, ±0, 무한대와 NaN을 구별한다. 네이티브 상태와 EFLAGS를 `pulmu-x87.mjs`에서 비교한다. |
| 0012 | [준비](tier0/prepare/prepare.mbt)·[생성](compiler/backend/wasm/tier0.mbt), [JIT](compiler/backend/wasm/region.mbt) | `PE32 CALL and RET imm16`과 `PE32 near stack transfers`는 CS 한계, SS 기준 주소와 ESP 순환 및 실패 후 스택을 확인한다. |
| 0015 | [연속 주소 분석](compiler/optimize/x87_single.mbt), [fp_read_span](compiler/backend/wasm/x87.mbt) | `an x87 read span replays`와 `a compiled x87 read group`은 분할 접근, 부재 페이지, FDP와 다른 CPU의 쓰기를 확인한다. |
| 0016 | [single_x87](compiler/optimize/x87_single.mbt), [fp_guard](compiler/backend/wasm/x87.mbt) | `guarded binary32 x87`과 `x87 live inputs`에서 24비트·최근접·누적 PE 및 태그 가드를 검사한다. |
| 0023 | [fp_expression](compiler/backend/wasm/x87.mbt) | 앞선 저장 뒤의 실패에서 `a failed later x87 guard`가 TOP·태그·FDP와 메모리를 확인한다. |
| 0024 | [fp_commit](compiler/backend/wasm/x87.mbt) | `a balanced x87 expression`과 `the final x87 store through a code alias`는 pop한 셀의 실제 값과 저장 횟수를 확인한다. |
| 0025 | [Stack::read](compiler/optimize/x87_single.mbt), [fp_source](compiler/backend/wasm/x87.mbt) | `x87 live inputs`에서 원래 스택 값과 새로 쓴 값이 섞이는 연산을 검증한다. |
| 0026 | [fp_normal](compiler/backend/wasm/x87.mbt) | `guarded binary32 x87`에는 정확한 0, 언더플로로 0이 되는 경우와 최소 정상값 경계가 포함된다. |
| 0029 | [quotient_word, root_parts](x86/fp/roots.mbt) | [독립 비트별 계산](x86/fp/roots_wbtest.mbt)과 80비트 하드웨어 결과를 비교한다. |
| 0030 | [fp_calculation](compiler/backend/wasm/x87.mbt) | `guarded binary32 x87`에서 양방향 나눗셈과 제곱근, 예외를 확인한다. |
| 0031 | [정수 읽기와 스택 쓰기](compiler/optimize/x87_single.mbt) | `x87 transfers preserve`, `x87 live inputs`에서 dword 정수와 FST·FSTP, 빈 셀을 검사한다. |
| 0032 | [저장 변환](x86/fp/copy.mbt), [반올림](x86/fp/round.mbt) | 하드웨어로 두 저장 폭의 정확한 값, 비정확한 값, PE와 C1을 비교한다. |
| 0033 | [fp_increment](compiler/backend/wasm/x87.mbt) | `checkExpressions`에서 다음 명령이 덮어쓰기 전의 반올림 방향을 검사한다. |
| 0034 | [fp_double_input, fp_convert](compiler/backend/wasm/x87.mbt) | `x87 transfers preserve`에서 소수부와 부호 있는 0을 검사한다. 산술식이 없는 경우 배정밀도 전체를 유지한다. |
| 0035 | [fp_integer](compiler/backend/wasm/x87.mbt), [정수 변환](x86/fp/copy.mbt) | `compiled x87 integer stores`에서 FIST·FISTP·FISTTP의 폭, 부호, 반올림, 범위와 C1을 검사한다. |

## Zig 컴파일러

`9a26bdb0:lib/pulmu/src`에 있는 각 파일의 이름에서 확장자를 생략했다. 아래 표는 구조와 확인 가능한 사례를 연결한다. 같은 명령과 입력에서 비용이 같은지는 별도 실험 대상이다.

| 원본 | 현재 구현 | 검사와 비교점 |
|---|---|---|
| `decode`, `graph` | [이미지](compiler/ir/image.mbt), [블록 탐색](compiler/cfg/blocks.mbt) | [CFG 검사](compiler/cfg/blocks_test.mbt), 실행 중인 페이지의 마지막 명령과 겹친 진입점 |
| `compiler`, `layout` | [컴파일러](compiler/compiler.mbt), [배치와 분기](compiler/backend/wasm/dispatch.mbt) | `direct self edges`, `promotion interrupts`, 짧은 예산에서 반복을 마치기 전의 PC |
| `lift`, `ir`, `uses` | [리프터](compiler/ir/lift.mbt), [입력](compiler/ir/inputs.mbt), [SSA](compiler/optimize/ssa.mbt) | [피연산자 순서](compiler/optimize/inputs_wbtest.mbt)와 별도 명령 차등 검사 |
| `flow`, `sccp` | [제어 흐름](tier2/specialize/flow.mbt), [알려진 비트](compiler/optimize/bits.mbt) | [합류와 루프](tier2/specialize/flow_test.mbt), [연산별 범위](compiler/optimize/bits_wbtest.mbt) |
| `values`, `rewrite`, `placement` | [값 재사용](compiler/optimize/values.mbt), [종료 플래그](compiler/optimize/exit_flags.mbt), [코드 생성](compiler/backend/wasm/values.mbt) | [SSA 검사](compiler/optimize/ssa_test.mbt), `sparse register writes`. 부수 효과와 종료 때만 필요한 상태를 구별한다. |
| `motion` | [불변식 이동](compiler/optimize/motion.mbt) | [앞선 레지스터 쓰기와 의존식](compiler/optimize/motion_test.mbt). 주소 계산을 옮겨도 읽기와 권한 검사를 생략하지 않는다. |
| `memory` | [메모리 분석](compiler/optimize/memory.mbt), [공유 동기화](compiler/backend/wasm/sync.mbt) | [부분·겹침·별칭](compiler/optimize/memory_test.mbt), `paired compare-exchange`, `aliased locked`. [같은 주소 읽기·쓰기](compiler/ir/update_test.mbt)와 `checked scalar update`에서 페이지를 걸치는 잠금 횟수와 오류 시점을 확인한다. |
| `integer`, `xmm` | [산술](compiler/ir/arithmetic.mbt), [스택](compiler/backend/wasm/stack.mbt), [SIMD](compiler/backend/wasm/simd.mbt) | `narrow carry chains`, `outlined POP and RET`, `VEX shuffles` |
| `scan` | [문자열 순회](compiler/optimize/scan.mbt), [비교](compiler/optimize/compare.mbt), [벡터 읽기](compiler/backend/wasm/scan.mbt) | [확장 조건](compiler/optimize/scan_test.mbt), `SIMD scans preserve`, `bounded SIMD searches`로 첫·마지막 일치, 바이트·워드, 가변 탐색값과 길이 제한을 대조한다. |
| `affine` | [귀납 변수](compiler/optimize/induction.mbt), [반복 전개](compiler/optimize/unroll.mbt), [누적식](compiler/optimize/reduction.mbt), [점화식](compiler/optimize/affine.mbt) | `prepared induction prefixes`, `sustained count-down loops`, `affine prefixes with moving bounds`로 양쪽 경계의 진행과 순환을 확인한다. [불변 헤더 주소](compiler/optimize/affine_read_test.mbt)와 `affine prefixes reuse`로 검사만 합치고 매회 읽는지, 읽기 실패 시 원래 PC를 보존하는지 확인한다. |
| `trace` | [프로필](compiler/cfg/profile.mbt), [경로 선택](tier2/trace/path.mbt), [메모리 경로](tier2/trace/record_path.mbt) | `a guarded Tier 2 path`, `old return address`, `different page or mode` |
| `relocation` | [호출 대상](compiler/cfg/returns.mbt), [재배치](compiler/backend/wasm/encoding.mbt), [CPU 바인딩](runtime/js/paged.mjs) | `relocatable code preserves RIP`, `two relocated CPUs`, `private link proves` |
| `emit`, `wasm` | [Wasm 생성](compiler/backend/wasm/region.mbt), [인코딩](compiler/backend/wasm/encoding.mbt) | [인코딩 검사](compiler/backend/wasm/encoding_wbtest.mbt), `both compiler targets`, `frame across frame changes` |
| `emit.pollAfter` | [공통 디스패처](runtime/dispatch/dispatch.wat), [직접 진입](runtime/dispatch/dispatch.mbt), [다중 페이지 분기](compiler/backend/wasm/dispatch.mbt) | `the polling budget preserves`, `a region can poll internally`로 최대 64명령 뒤에 검사하고, 변경되지 않는 실행 창과 자체 검사 경로는 긴 예산을 유지하는지 확인한다. |
| 모듈 사이의 연결 | [실행 루프](runtime/dispatch/dispatch.wat)와 [연결 상태](runtime/dispatch/links.mbt) | `short installed entries`, `unmetered calls`, `a return through an unresolved link`로 같은 세대 교체, 긴 인자, 충돌, 예산 경계, 실행 중 신호와 PC 0을 검사한다. [V8 비교](../dev/bench-pulmu-links.mjs)의 `--verify`로 직접·간접 호출과 꼬리 호출의 디스패치 수를 검증한다. |
| Zig 바인딩의 실패 누적 (`9a26bdb0:lib/process/pulmu.h`) | [반복 실패 판정](runtime/js/paged.mjs), [한 블록씩 재실행](runtime/dispatch/dispatch.mbt) | `repeated zero-progress splits`, `retry runs stop`, `split backoff across JIT blocks`, `retry links expire`로 즉시 재진입과 세 페이지 순환, JIT 실행량·해시 충돌·복구 시점·다음 구간에서의 재진입을 비교한다. |
| `oracle` | [별도 참조](reference/bridge), [차등 검사](../lib/tests/pulmu-differential.mjs) | 명령별로 참조 인터프리터와 대조하고 저장된 기준 상태와 비교 횟수를 별도로 검사한다. |

## 이전 MoonBit 실행기

| [원본](reference/interpreter) | 현재 실행 경로 | 확인할 동작 |
|---|---|---|
| `state`, `banks` | [공통 프레임](runtime/frame/frame.wat), [핸들러](tier0/emit/handlers.wat) | `warm integer, vector and x87 slices`, `common entry ABI`에서 레지스터 묶음 복사와 별도 프레임 전환이 없음을 확인한다. |
| `bus` | [메모리 어댑터](runtime/memory/memory.wat), [페이지 검사](compiler/backend/wasm/pages.mbt) | `adapter miss`, `split operands lock`, `split scalar moves`, 별칭과 잠금 세대, `mixed-mode LOCK XADD`에서 4개 티어·두 ISA가 반환한 각 값의 유일성 |
| `prepared` | [명령 준비](tier0/prepare/prepare.mbt), [페이지](runtime/dispatch/pages.mbt), [캐시](runtime/dispatch/cache.mbt) | `overlapping entry tapes`, `after snapshot eviction`, 코드 교체 뒤 재준비 |
| `branch`, `direct` | [직접 실행](runtime/dispatch/block.mbt), [정수](compiler/backend/wasm/tier0_alu.mbt), [벡터](compiler/backend/wasm/tier0_vector.mbt) | `prepared zero branches`, 플래그·부분 레지스터 및 XMM 차등 검사 |
| `countdown`, `induction`, `loop` | [반복 실행](compiler/backend/wasm/tier0_loop.mbt), [일괄 처리](tier0/prepare/batch.mbt) | `summarizes only complete countdown trips`, `generated Tier 0 folds proven`, `prepared induction prefixes` |
| `profile`, `run` | [프로필](runtime/dispatch/profile.mbt), [디스패치](runtime/dispatch/dispatch.mbt), [완료 집계](runtime/dispatch/account.mbt) | `warmup bins`, `promotion counters`, `dispatcher passes origin`, `live epoch` |

## 추가 검증이 필요한 차이

- 원본 명령 분류와 실제 생성기 지원 범위, SIMD 정밀도 예외의 누적 여부, 원자 연산의 실행 비용을 같은 입력에서 비교한다. 패치나 소스 파일에 대응 코드가 존재하는 것만으로 이 검사를 대신할 수 없다.
- 공유 슬롯을 참조하는 대신 복사하는 방식에 대해서는 페이지 퇴출과 다중 CPU 교체의 기능 검사에 더해 메모리·경합 비용을 확인한다. 낮은 적중률에서 퇴출이나 경합으로 생기는 손해도 포함한다.
- 실행 중 코드 변경을 감지하는 경로와 CPU 스케줄러의 외부 이벤트 처리를 구별한다. 여러 페이지의 실행 도중 외부 신호를 관찰하는 지연과 매핑 변경 시점의 안전성을 확인한다.
- 같은 입력과 빌드 설정에서 두 게임의 Tier 0, Tier 1, 자동 승급과 AOT를 비교한다. 이전 실행 기록을 쓰는 비교는 첫 실행과 구분한다.

### 영역 합류값과 복구 상태

[지배 경계](compiler/cfg/control.mbt)와 [Region SSA](compiler/optimize/region_ssa.mbt)는 공개 진입점과 도달하지 못하는 블록에 독립 입력을 둔다. 정의가 합류하는 경계를 반복 전파해 레지스터, 플래그, PC와 메모리 순서에 필요한 합류값을 만든다. 검증기는 각 진입 슬롯이 모든 선행 정의와 일치하는지, 합류 인자가 각 간선의 출력인지, 중단 시점과 완료량이 맞는지 대조한다. 검증에 실패하면 해당 영역 변환을 사용하지 않는다.

- `moon -C pulmu test --target wasm --deny-warn`에서 `dominance frontiers`와 `only differing reaching definitions`는 중첩 루프·여러 래치·독립 진입·바뀌지 않은 CF와 메모리 버전을 검사한다. `wasm-gc`, `native`도 같은 방식으로 실행한다.
- [순환 비교](#같은-계산의-순환당-시간)의 `--compare-runtime OLD --slots`를 이용해 진입점과 길이를 고정한다. 의도한 변환이 없는 경로는 두 출력 모듈의 바이트도 비교한다. 하나의 기록에 여러 순환 길이가 있으면 `--lengths`에 쉼표로 구분해 모두 적는다.

### Tier 2 레지스터 가드 실패의 복귀

- [진입 검사](compiler/backend/wasm/dispatch.mbt)는 외부에서 들어오거나 간접 분기로 다시 진입한 블록의 레지스터 가정을 검사한다. 실패하면 `GUARD`에 한해 외부에 노출되지 않는 FAULT 슬롯에 `0x10000 + 예산 상한`을 기록한다. 끝 분기까지의 명령 수를 모르면 보수적으로 4,096을 사용한다. 실제 오류·페이지 분할·수치 가드에서는 해당 사유의 기존 슬롯 의미를 유지한다.
- [디스패처](runtime/dispatch/dispatch.wat)의 `exitEntry`는 마지막으로 호출한 공개 PC다. 체인의 시작과 다를 수 있다. [JS 실행 루프](runtime/js/paged.mjs)는 그 PC에 가정 실패를 귀속하고, 프레임의 완료 PC에 해당하는 공용 본문에서만 재개한다. 기존 CPU의 실행 모드, 프레임, 페이지 스냅샷과 설치된 Tier 1 바인딩의 원점·인자를 따른다. 단독 매핑 임대가 끝난 뒤 현재 세대와 의존 페이지를 확인한다. 변경 가능한 코드에서 64명령을 넘기지 않는다.
- 기본 경로는 JS에서 Tier 0을 실행한다. `PagedCpu`에 `resumeTier1:true`를 설정한 실험은 호환될 때 Tier 1을 한 번 실행한다. 링크와 순위는 그대로 둔다. 예산 미달, 매핑·세그먼트 실패, SPLIT, X87_GUARD와 외부 중단에는 시도하지 않는다. 이어서 다른 사유로 거부되면 지금까지 완료한 명령만 정산하고 남은 입력을 Tier 0으로 보낸다. 반복 실패 후 승급 링크를 복원하거나 보완 코드를 만드는 처리는 양쪽에 공통이다.
- [회귀 검사](../lib/tests/pulmu-moonbit.mjs)의 `one-shot Tier 1`, `pending zero-progress`와 `original relocation`은 i386·AMD64에서 예산 0·1·정확한 블록 길이와 더 긴 실행, 같은 가정의 재실패, 후속 저장·분할 오류, 다른 페이지의 LOCK INC와 CALL·RET, 루프 재진입, 다른 원점의 공개 PC, 설치·코드 교체, SYSCALL·CPUID와 다음 중단을 포함한다. 네이티브 접두 실행과 상세 추적을 각각 검사한다. 참조 실행기·Tier 0·JIT의 완료량과 전체 프레임, 게스트 데이터, 잠금 해제, 기본 링크와 추적 귀속을 대조한다.

```sh
node dev/bench-pulmu-deopt.mjs --runtime DIR --memory exclusive --rounds 60 --warmup 1024 --repeats 512 --out exclusive.json
node dev/bench-pulmu-deopt.mjs --runtime DIR --memory shared --rounds 60 --warmup 1024 --repeats 512 --out shared.json
```

- [복귀 비교](bench/recovery.mjs)는 매회 스냅샷을 복원하고 같은 완료 지점까지 시간을 잰다. 첫 실행, 예열과 교대 라운드를 분리한다. 매회 참조 상태와 대조하고 별도 추적에서 실행 티어, 소유 진입점 변경과 완료량을 확인한다. `--rounds 0 --warmup 0`은 시간 비교를 생략한다.
- 게임에서는 같은 로컬 빌드를 복사해 한쪽 `assets/run.js`에서만 `resumeTier1: options.jit?.resumeTier1 ?? false`의 기본값을 `true`로 바꾼다. 두 디렉터리 모두 `paths`로 실행한다. [통계](../dev/pulmu-timings.mjs)의 `guard`에는 `facts`가 포함된다. `attempts`는 실제 단발 실행, `stalled`는 무진행, `again`은 하위 티어의 재거부, `restored`는 반복 실패 후 기본 링크 복원이다. `guardRetired`와 `factRetired`를 더하면 해당 Tier 1 구간을 중복 계산한다. `--timings`의 budget·guard·split·x87 시간은 실행·선택·추적 비용을 포함하고 보완 컴파일은 분리한다.
