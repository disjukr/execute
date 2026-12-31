# A01 최적화 구현과 적용 조건

**먼저 확인할 대상은 자동 선택된 본문에 남은 검사와 실주행에서 사라지는 최적화 경로다.** 메모리 범위 묶기, x87 값 유지, 비교식 추적, 지연 복원은 이미 있다. 이전 [고정 본문 실험](PROFILE.md)에서 9.30배로 나온 삼각형 격차는 자동 선택 전의 값이다.

## 선택 과정

1. [브라우저 기본값](../../lib/browser/process-group.js#L3338)은 auto다. [페이지 설정](../../pulmu/runtime/js/pages.mjs#L389)과 [CPU 조건](../../pulmu/runtime/js/paged.mjs#L484)도 충족해야 한다. 워커 오프로딩, 경로 관찰, 세대 주소, 버전 잠금이 필요하며 soleThread에는 같은 방식으로 적용되지 않는다. [직접 호출 정책](../../pulmu/runtime/js/runner.js#L60)은 별도 옵션으로 기본 false다.
2. [요청 생성](../../pulmu/tier2/specialize/function-options.mjs)과 [선택기](../../pulmu/tier2/specialize/selection.mbt)는 반복 횟수, 실행 모드, 닫힌 경로, CALL·RET, x87 유무에 따라 하나의 증명을 시도한다. 모든 실험 옵션이 누적되는 구조가 아니다. [코드 생성 조건](../../pulmu/compiler/backend/wasm/region.mbt#L1101)에 맞아야 실제 빠른 경로가 생긴다.
3. A01 020·022의 37블록 후보는 둘 다 feasible을 요청하고 적용했다. [선택 번호 18](../../pulmu/compiler/backend/wasm/region.mbt#L898)은 [순환 생성](../../pulmu/compiler/optimize/float_cycle.mbt#L282)에서 reuse=12로 전달된다. [계획 설정](../../pulmu/compiler/optimize/float_leaf.mbt#L972)상 페이지 캐시, 반복 간 페이지 재사용, 세대 검증 공유, 고정 범위 후보, 쓰기 범위 분석과 산술 입력 구분을 사용할 수 있다. 스택 잠금 유지(8), 별도 플래그 복원(13), 입력별 한계(14), 쓰기 범위 확대(16)는 각기 별도 조건이다. 기능이 허용돼도 실제 입력마다 해당하는 범위가 존재한다는 보장은 없다.
4. [고정 비교 본문](../../pulmu/bench/cycle.mjs#L195)은 관측한 블록으로 제한하고 floatFunctions를 끈다. 이번 두 입력에서 auto 전후 T1과 fixed의 SHA-256은 각각 일치했다. 37블록 T2만 51,850 → 74,922바이트로 커졌다. 자동 선택의 비용을 평가하려면 candidateTier2를 읽어야 한다.

## 구현 상태별 점검

| 제안했던 일 | 현재 구현과 범위 | 적용을 제한하는 이유 |
| --- | --- | --- |
| 구조체 필드와 범위 검사 통합 | [같은 주소식의 범위 병합](../../pulmu/compiler/optimize/float_leaf.mbt#L239), [읽기 페이지 공유](../../pulmu/compiler/optimize/leaf_pages.mbt) | 합친 폭은 4 KiB 이하, 긴 경로도 최대 16개 범위다. 다른 포인터가 같은 물리 페이지를 가리키는지, 쓰기와 겹치는지는 실행 중 확인한다. |
| 불변 주소·반복 읽기 재사용 | [고정 범위](../../pulmu/compiler/optimize/float_leaf.mbt#L930), [스냅샷 검증](../../pulmu/compiler/backend/wasm/loop_snapshot.mbt#L71), [값 전달](../../pulmu/compiler/optimize/region_values.mbt) | 모든 분기에 필요한 좁은 범위이며 베이스가 보존돼야 고정 가능하다. 주소가 일정해도 다른 스레드가 데이터를 바꿀 수 있다. |
| 루프 불변식 이동·강도 감소 | [정수식 이동](../../pulmu/compiler/optimize/motion.mbt), [귀납 변수](../../pulmu/compiler/optimize/induction.mbt), [백엔드 조건](../../pulmu/compiler/backend/wasm/region.mbt#L1984) | 부작용 없는 정수식과 증명 가능한 루프 형식에 한정된다. 여러 블록으로 확장한 과거 실험은 A01 28구간 중 11개만 개선됐다. [기록](../../pulmu/PROGRESS.md#L6141) |
| x87 스택과 f32 유지, 비교 축약 | [표현식과 비교](../../pulmu/compiler/optimize/float_leaf.mbt#L585), [셀 소유권](../../pulmu/compiler/optimize/region_x87.mbt), [끝에서 확장](../../pulmu/compiler/backend/wasm/float_leaf.mbt#L604) | 유한성, 반올림, 상태어, TOP과 물리 태그를 보존해야 한다. 비교 결과를 상태어로 읽거나 중간에 fault가 나면 원래 값을 복원해야 한다. 모든 비교를 한 명령으로 줄일 수는 없다. |
| 수치 검사 공유·입력 지연 | [범위 추론](../../pulmu/compiler/optimize/single_bounds.mbt), [분기별 입력](../../pulmu/compiler/optimize/float_leaf.mbt#L1089), [순환 정책](../../pulmu/compiler/optimize/float_cycle.mbt#L463) | 독립 함수의 입력 추적과 순환의 span 지연은 별도다. 후자는 범위 지연을 지원하지만 track_inputs는 limit 15에만 켜진다. 분기에서 읽지 않는 포인터에 검사를 앞당기면 잘못된 이탈이 생긴다. |
| 레지스터 SSA·부분 비트·플래그 | [메모리 버전과 복구점](../../pulmu/compiler/optimize/region_ssa.mbt), [비트 범위](../../pulmu/compiler/optimize/region_words.mbt), [플래그 수요](../../pulmu/compiler/optimize/region_flags.mbt), [희소 값 전파](../../pulmu/compiler/optimize/region_sparse.mbt) | 합류 전후의 정의, 외부 진입과 이탈 복구에 필요한 값이 남는다. 공유 메모리 읽기도 버전이 바뀐다. Wasm 로컬 감소가 V8 레지스터 스필 감소로 이어지는지는 별도 확인이 필요하다. |
| 게스트 스택 가상화·호출자와 검증 공유 | [스택 전달](../../pulmu/compiler/optimize/region_stack.mbt), [호출 페이지](../../pulmu/compiler/backend/wasm/call_pages.mbt), [인자 전달](../../pulmu/compiler/backend/wasm/call_words.mbt) | SP 변화와 저장 위치가 증명되는 구간에 적용한다. 다른 베이스를 통한 쓰기, 별칭, 바뀐 반환 주소, 외부 재진입은 전달된 증명을 무효화할 수 있다. |
| 인라인·타입별 인자·중첩 호출 | [호출 정책](../../pulmu/compiler/backend/wasm/call_choice.mbt), [직접 호출](../../pulmu/compiler/backend/wasm/direct_calls.mbt), [인라인](../../pulmu/compiler/optimize/inline_sparse.mbt), [호출 사슬](../../pulmu/compiler/backend/wasm/call_chain.mbt) | 실험 정책과 자동 순환을 구분해야 한다. 공유되는 함수에는 하나의 호출 규약이 필요하며, 인자와 복구 코드가 커지면 이득을 상쇄한다. [실제 적용량](../../pulmu/PROGRESS.md#L22383) |
| 루프 구조화·예산·복구 경로 분리 | [순환과 분기](../../pulmu/compiler/backend/wasm/call_loop.mbt#L174), [예산](../../pulmu/compiler/backend/wasm/call_slice.mbt), [복구](../../pulmu/compiler/backend/wasm/call_recovery.mbt) | 외부 PC, 짧은 예산, 부분 커밋과 세대 변화가 관측된다. 긴 경로 탐색에도 48블록과 384단계 상한이 있다. 실패하면 경로 수를 줄여 다시 증명한다. |
| XYZ·내적·AABB 자동 SIMD | [스칼라 묶기](../../pulmu/compiler/optimize/loop_vectors.mbt#L92), [벡터 인자](../../pulmu/compiler/backend/wasm/call_vectors.mbt) | 같은 모양의 독립 연산과 끝에서 묶을 수 있는 저장이 필요하다. A01은 축별 조기 종료와 x87 상태가 있다. 기존 스칼라 SSE 실험에서 A01 요청 1,927건 중 바뀐 본문은 0건이었다. 일반 x87 벡터화와 행렬 패턴 자동 인식은 이 경로에서 확인되지 않았다. [기록](../../pulmu/PROGRESS.md#L6470) |

## 동일 입력에서 재확인한 차이

2026-12-31, x64 V8 14.6.202.34-node.58, 컴파일러 SHA-256 앞자리 d2ae6e99b4c8. 기존 0x9cc130 → 0x9cec2b 호출 순환을 재생했다. 020은 42회 6,758명령, 022는 58·79명령 경로 14회 938명령이다. 프레임과 게스트 페이지를 매번 참조 결과와 대조했다. 단독과 공유의 자동 본문은 녹화별로 같은 해시였다.

| 녹화와 메모리 | 직접 Wasm | T2 자동 요청 끔 | fixed | T2 auto | auto / 직접 | 빠른 경로 첫 실행 → 예열 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 020 삼각형 포함 · 단독 | 26.7 | 268.6 | 232.5 | 88.7 | 3.51 ± 0.57배 | 40 → 41 / 42 |
| 020 삼각형 포함 · 공유 | 26.1 | 899.3 | 951.9 | 132.3 | 4.89 ± 0.82배 | 40 → 41 / 42 |
| 022 평면 · 단독 | 18.5 | 81.1 | 73.0 | 49.9 | 2.77 ± 0.39배 | 14 → 14 / 14 |
| 022 평면 · 공유 | 17.9 | 398.2 | 366.0 | 61.4 | 3.43 ± 0.29배 | 14 → 14 / 14 |

시간은 디스패처를 제외한 본문 실행의 반복당 ns 중앙값이다. 384회 예열, 31라운드, 각 128회 반복했다. 배율은 매 라운드 쌍의 중앙값 ± 중앙절대편차다. 별도 계수 빌드에서 020의 첫 실행에 매핑 이탈 1회와 수치 크기 이탈 1회가 있었다. 예열 후 수치 크기 이탈 1회만 남았다. 022는 두 실행 모두 이탈이 없었다. 이탈해도 정밀 경로로 완료한다. 직접 Wasm은 녹화된 입력에 필요한 상태를 계산하며 일반 실행기의 동시성·복구 의무 전체를 수행하지 않는다.

[22개 수동 정책](../../pulmu/tier2/specialize/function-options.mjs#L4)을 각각 요청한 단독 매핑의 예열 후 완료량은 다음과 같았다. 정책별 시간 순위가 아니다.

| 입력 | spine | fork | checked | deferred | deep | complete부터 intervals까지 17개 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 020 | 19 | 19 | 29 | 29 | 35 | 41 |
| 022 | 8 | 14 | 0 | 14 | 14 | 14 |

022의 checked는 본문을 생성했지만 이 표본에서 한 번도 빠른 경로로 완료하지 못했다. deferred에서 14회로 회복했다. 수동 정책별 중단 사유는 별도로 수집하지 않아 이 차이를 특정 검사 하나로 귀속하지 않았다. complete 이후 완료량이 같아도 반복당 검사 비용은 달라질 수 있다.

## 적용이 어려웠던 이유

- **정확성 제약** · 검증한 매핑을 공유해도 데이터는 바뀔 수 있다. 공유 020에서 같은 잠금 검증을 묶어 세대 읽기·검증 합계를 36.8% 줄인 [실험](../../pulmu/PROGRESS.md#L15659)이 있다. 고정 주소 검사까지 줄인 [후속 실험](../../pulmu/PROGRESS.md#L15924)에서는 디스패처 포함 차이가 −1.56 ± 11.68ns였다. 검사 개수와 실제 시간이 일대일로 줄지 않았다.
- **정밀 경로 재실행** · [스택 쓰기 잠금 실험](../../pulmu/PROGRESS.md#L16195)은 획득을 41회에서 10회로 줄였지만 −1.40 ± 7.76ns였다. 022·023에서 긴 분기 한 번이 빠져 오히려 느려졌다. [후속 수정](../../pulmu/PROGRESS.md#L16483)은 읽기 전용 태그의 잘못된 거부를 고쳐 15/15회로 회복했다. 이 과거 15회에는 이번 022 평면 표본에 없는 346명령 경로도 들어 있다.
- **설치와 유지** · [이전 A01 실주행](../../pulmu/PROGRESS.md#L20552)에서 9cc130은 4,066,997회 중 3,640,264회 완료했다. 크기 이탈 235,856회와 경로 이탈 155,560회가 가장 많았다. 같은 실행의 56c0dd에서는 19블록 후보가 12.06 → 16.99ns/명령으로 느려져 이전 본문으로 돌아갔다. 전체 패스 요청 1,578건 중 연결은 364건이었다. 나머지를 모두 컴파일 실패로 셀 수 없다.
- **실게임 순이익** · [입력 범위·f32 곱 유지·인자 페이지 공유의 네 빌드 비교](../../pulmu/PROGRESS.md#L24394)에서 A01 FPS 차이는 +0.39 ± 5.05%, 프레임 p90은 +0.76 ± 5.73ms였다. 기본 채택을 보류한다는 당시 결론과 현재 코드의 분기 조건은 분리해서 봐야 한다. 문서에 보류라고 적힌 기능이 전부 현재 코드에서 꺼져 있다는 뜻은 아니다.

## 다음 실험 우선순위

1. 9cc130의 예열 후 magnitude 1회를 명령 PC, 피연산자, 거부 구간까지 좁힌다. 기존 [입력 범위 추론](../../pulmu/compiler/optimize/leaf_bounds.mbt)을 적용할 수 있는지 확인하고, 근거가 없으면 정밀 복귀를 유지한다.
2. 569a20·56c0dd·9b73d0에서 후보 제출, 증명, 연결, 정상 완료, 이전 본문 복원을 진입점별로 다시 계수한다. 같은 입력에서 설치 수명과 실제 처리량이 달라진 이유를 분리한다.
3. 020·022의 **auto 본문**에서 페이지·세대·수치 검사의 동적 횟수와 비용을 재측정한다. fixed에서 기록된 78.9ns를 절감 목표로 쓰지 않는다. 수동 후보는 완료율과 디스패처 포함 시간을 함께 보고 주행 교대 실험 대상으로 좁힌다.

## 재현

기존 build/tiers/a01-wide63tr/pulmu.json 프로필과 build/tiers/a01-diag15-b/segments의 020·022 녹화를 사용한다. 아래는 [비교 화면](../../build/wasm-compare/index.html)을 만든 컴파일러와 동일한 빌드를 사용할 때의 명령이다. 현재 소스에서 새로 빌드할 때는 --cached를 빼고, 화면에 넣을 때도 같은 빌드로 dump-wasm.mjs를 실행한다.

~~~powershell
node dev/game-logic/audit-auto.mjs --cached --matrix
node dev/game-logic/audit-auto.mjs --cached --shared
node dev/game-logic/render-wasm.mjs --auto
~~~

[검사 코드](audit-auto.mjs)는 계수와 시간을 분리하고 T1·fixed 해시와 계수용 재생의 전체 상태를 검증한다. [단독 결과](../../build/a01-auto-exclusive.json)와 [공유 결과](../../build/a01-auto-shared.json)에 원자료를 저장한다. 비교 화면에서 트랙매니아의 plane 또는 face를 고른 뒤 auto, tier2, fixed를 전환할 수 있다. 이 측정에는 새 브라우저 주행과 워커의 실제 승급 판단이 포함되지 않았다.
