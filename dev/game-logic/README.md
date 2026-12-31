# 게임 바이너리에서 직접 Wasm까지

두 게임의 일부 계산과 상태 전이를 독립된 함수로 읽고 실행하는 분석용 모듈이다. 함수 이름과 결과 코드는 분석을 위해 붙였다. 원본의 실행 순서를 확인하지 못한 곳에서는 호출을 연결하지 않았다.

[A01의 1.5배 목표 검증](A01-AUDIT.md) · [A01 주행의 Tier 1 비용](A01-TIER1.md) · [첫 퍼즐까지의 경로와 엔진 비용](OPENING.md) · [함수별 Wasm 비교 화면](../../build/wasm-compare/index.html)

## 재현

저장소 루트에서 PowerShell 7.2 이상, Node.js와 WABT를 사용한다. 첫 두 명령은 로컬 바이너리를 읽는다. 마지막 테스트는 게임 파일 없이 실행된다.

~~~powershell
pwsh -NoProfile -File dev/inspect-helltaker.ps1
node dev/inspect-tm.mjs
wat2wasm dev/game-logic/helltaker.wat -o build/helltaker-logic.wasm
wat2wasm dev/game-logic/trackmania.wat -o build/trackmania-logic.wasm
node --test dev/game-logic/logic.test.mjs
~~~

## Helltaker

[관리 코드 지도](../../build/helltaker-map.md)에서 메서드 440개의 호출과 필드 기록을 추적한다. [WAT](helltaker.wat)는 일반 퍼즐 입력과 이동 결과, 비용, 장면 선택을 다룬다.

~~~mermaid
flowchart TD
  A[Player.Update] --> B{차례와 방향 유효}
  B -->|아니요| C[입력 무시]
  B -->|예| D{차례 닫기 후 will 확인}
  D -->|0| E["GameOver(-2)"]
  D -->|그 외| F[AttemptMove]
  F -->|성공| W[Waiter]
  F -->|OnCantMove| G{voidSpace}
  G -->|예| H[차례 복귀]
  G -->|아니요| K[Asset.OnKicked]
  K --> W
  W --> S[각 Spikes.Spike 호출]
  S -->|가시 상승 또는 고정| T[Hurt 시작]
  T -->|0.14초 후 접촉과 태그 확인| U[Player.Spiked 또는 Asset.Broken]
  S -->|순회 종료 후 0.14초| V[이동 비용과 표시 크기 갱신]
  V -->|0.01초| H
~~~

예를 들어 will이 1인 상태에서 이동하고 가시에 맞으면 먼저 재개된 경로가 1을 차감한다. 나중 경로는 0을 유지한다. 이때도 Spiked의 표시 크기 갱신은 일어난다. 다음 유효 방향 입력에서 Update가 0을 확인한다. 두 코루틴의 실제 재개 순서는 Unity가 결정한다.

- input은 정수로 변환된 축을 받는다. moveResult에는 이동 성공 여부와 실제 OnCantMove 호출 여부를 전달한다. 0은 이 모델이 처리하지 않는 경우다.
- spike는 새 상태와 Hurt 예약 여부를 반환한다. waiterResume과 spiked는 각각 새 will과 표시 크기를 반환한다. 접촉과 레이어 판정, 효과음, UI와 애니메이션은 외부에 있다.
- advance는 장면 번호를 계산한다. 대화 선택, 보스전과 실험실은 관리 코드 지도에서 별도로 추적한다.

## TrackMania Forever

[PE32 지도](../../build/tm-map.md)에 주 가상 함수 테이블을 확인한 클래스 이름 1,493개 중 관련 타입 89개와 콜백 주소를 기록했다. [WAT](trackmania.wat)의 포인터는 모듈 메모리의 바이트 오프셋이다.

| 관찰한 진입점 | WAT | 확인 범위 |
| --- | --- | --- |
| ComputeForces → 0x852980 | takeVectors | 차량 +0x818부터 두 벡터를 별도 버퍼에 저장하고 원본을 초기화 |
| AfterContacts → 0x84c260 | afterContactsHeader, afterContactsEntry | 차량 168바이트와 각 원소 100바이트 복사. 원소 조회는 호출자 담당 |
| [박스 검사](../../pulmu/bench/overlap.wat) | separation | 중심과 반폭을 가진 두 박스에서 Z, Y, X 순으로 분리 축 검사 |
| [A01 평면 검사](../../pulmu/bench/plane.wat) | plane | 평면 계수 4개, 위치와 변위 각 3개로 후면, 도달 불가, 후속 검사 구분 |
| [투영 좌표 검사](../../pulmu/bench/triangle.wat) | face | 투영된 두 열과 우변으로 좌표를 풀고 경계와 비교 |

plane의 2는 후속 검사가 필요하다는 뜻이다. 실제 경로에는 이동 범위, 교점, 정점과 투영 축 선택이 더 있다. face의 1은 면 내부 조건을 통과했다는 뜻이며 접촉 결과의 외부 기록은 생략했다. 두 콜백과 기하 검사 사이의 호출 관계, 입력에서 바퀴와 차체까지 이어지는 물리식, 체크포인트와 기록 처리는 미확인이다.

## 검증 경계

[테스트](logic.test.mjs)는 합성 입력으로 분기 경계와 메모리 변경 범위를 확인한다. 평면 판정은 각 산술 단계마다 Math.fround로 반올림한 결과 4,096개와 대조한다. x87 단정밀도 최근접 반올림에서 중간값이 f32 정상수 또는 0인 범위를 전제한다. 실제 게임의 프레임 전체와 새 모듈을 대조하는 검증은 남아 있다.
