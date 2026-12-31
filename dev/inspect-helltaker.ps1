# SPDX-License-Identifier: MIT
#Requires -Version 7.2
using namespace System.Reflection
using namespace System.Reflection.Metadata
using namespace System.Reflection.Metadata.Ecma335
using namespace System.Reflection.PortableExecutable

param(
    [string]$Assembly = "$PSScriptRoot/../build/graphics/helltaker/Helltaker_Data/Managed/Assembly-CSharp.dll",
    [string]$Out = "$PSScriptRoot/../build/helltaker-map.md",
    [string]$Trace
)
$ErrorActionPreference = 'Stop'
$sha = (Get-FileHash -LiteralPath $Assembly).Hash
$pe = [PEReader]::new([IO.File]::OpenRead((Resolve-Path -LiteralPath $Assembly)))
try {
    $meta = [PEReaderExtensions]::GetMetadataReader($pe)
    $names = @{}
    foreach ($handle in $meta.TypeDefinitions) {
        $type = $meta.GetTypeDefinition($handle)
        $owner = $meta.GetString($type.Name)
        if ($type.IsNested) {
            $owner = $meta.GetString($meta.GetTypeDefinition($type.GetDeclaringType()).Name) + '/' + $owner
        }
        $names[[MetadataTokens]::GetToken([EntityHandle]$handle)] = $owner
        foreach ($method in $type.GetMethods()) {
            $names[[MetadataTokens]::GetToken([EntityHandle]$method)] = $owner + '.' + $meta.GetString($meta.GetMethodDefinition($method).Name)
        }
        foreach ($field in $type.GetFields()) {
            $names[[MetadataTokens]::GetToken([EntityHandle]$field)] = $owner + '.' + $meta.GetString($meta.GetFieldDefinition($field).Name)
        }
    }
    foreach ($ref in $meta.TypeReferences) {
        $names[[MetadataTokens]::GetToken([EntityHandle]$ref)] = $meta.GetString($meta.GetTypeReference($ref).Name)
    }
    foreach ($ref in $meta.MemberReferences) {
        $member = $meta.GetMemberReference($ref)
        $names[[MetadataTokens]::GetToken([EntityHandle]$ref)] = $names[[MetadataTokens]::GetToken([EntityHandle]$member.Parent)] + '.' + $meta.GetString($member.Name)
    }
    $count = [MetadataReaderExtensions]::GetTableRowCount($meta,[TableIndex]::MethodSpec)
    for ($i=1; $i -le $count; $i++) {
        $spec = [MetadataTokens]::MethodSpecificationHandle($i)
        $names[[MetadataTokens]::GetToken([EntityHandle]$spec)] = $names[[MetadataTokens]::GetToken([EntityHandle]$meta.GetMethodSpecification($spec).Method)] + '<T>'
    }
    $codes = @{}
    foreach ($field in [Emit.OpCodes].GetFields()) {
        $op = $field.GetValue($null)
        $codes[([int]$op.Value -band 65535)] = $op
    }
    $report = [Collections.Generic.List[string]]::new()
    $report.Add("# Helltaker 관리 코드의 호출과 상태 변경")
    $report.Add("")
    $report.Add("Assembly-CSharp.dll · SHA-256 $sha · 메서드 정의 $($meta.MethodDefinitions.Count)개")
    $report.Add("")
    $report.Add("메서드 본문을 정적으로 읽었다. 표의 주소는 메서드 토큰과 본문 시작 기준 16진수 IL 오프셋이다. 호출과 필드 기록은 코드 배치 순서다. 분기 조건이나 실행 횟수는 표만으로 결정할 수 없다. 가상 호출은 선언된 대상을 가리킨다. Unity의 이벤트 연결, 실제 접촉, 코루틴 재개 순서와 외부 엔진 동작은 확인하지 않았다.")
    $report.Add("")
    if ($sha -eq '6DFC16D231672F461C86DF3C5861C1BFF7E1E3580293510CE8220FB07B88D439') {
        $report.Add(@'
## 일반 퍼즐에서 한 턴이 진행되는 경로

1. `Player.Update` (06000070, 00b9–012b)는 플레이어 차례이며 얼어 있지 않고 메뉴 밖인 경우 두 축을 정수로 읽는다. 가로 입력이 있으면 세로 입력을 지운다. 방향이 있고 이동 중이 아니면 차례를 닫고, will이 0이면 GameOver(-2)를 시작한다. 나머지 경우 이동을 시도한다.
2. `Player.AttemptMove` (06000072)는 방향을 바꾼 뒤 `Moving.AttemptMove` (06000065)를 호출한다. Move의 결과를 lastMove에 저장한다. 성공 시 Waiter를 시작한다. 충돌한 대상이 있고 이동에 실패하면 OnCantMove를 가상 호출한다. `Player.OnCantMove` (06000073)는 voidSpace에서 차례를 즉시 돌려주고, 그 외에는 OnKicked 호출 후 Waiter를 시작한다.
3. `Player/<Waiter>d__46.MoveNext` (06000149, 002a–00df)는 가시 배열을 순회한 뒤 0.14초 대기를 요청한다. 재개 시 will이 양수이면 MinusWill을 호출한다. labScreen이 꺼져 있고 textScale이 0.2 미만이면 0.2로 바꾼다. 0.01초 대기 후 차례를 돌려준다.
4. `Spikes.Spike` (060000a8)는 올라온 비고정 가시를 내리고 반환한다. 나머지 경우 올라온 상태로 Hurt를 시작한다. `Spikes/<Hurt>d__7.MoveNext` (06000191, 001f–00a9)는 0.14초 대기 후 레이어 접촉과 태그에 따라 Asset.Broken 또는 Player.Spiked를 호출할 수 있다. Waiter와 Hurt의 대기 시간이 같아도 재개 순서는 단정할 수 없다.
5. `Player.Spiked` (06000075, 0000–0039)는 will이 양수일 때만 MinusWill을 호출하며, 차감 여부와 별개로 textScale을 0.5로 설정한다. `Player.MinusWill` (06000076, 0000–0016)은 will이 50 이상이면 반환하고 그 외에는 1을 뺀다. 두 호출부를 합쳐 보면 각 비용은 차감 직전 값이 1~49일 때만 발생한다.

## 대화·장면 전환과 실험실

- `GoalSprite.ChoiceChange` (06000044)는 효과음과 애니메이션 상태를 바꾸고 tempIndex와 keyDown을 기록한다. `Player.Victory` (0600007c)는 Win 코루틴을 시작한다. 이 둘의 연결 조건은 표에서 직접 확인할 수 없다.
- `Player.Advance` (0600007e, 0000–0023)는 인수가 0 이상이면 해당 장면을 연다. 음수면 현재 장면 인덱스에 2와 인수를 더한다. 따라서 −1은 다음 장면, −2는 현재 장면, −3은 이전 장면을 지정한다. 인덱스의 유효성은 이 메서드에서 검사하지 않는다.
- `LabScript.PillarBrk` (060000d4, 0000–00b3)는 pillarCount를 1 줄인 뒤 효과음을 요청한다. 남은 수가 0이면 레이저를 비활성화하고 장치와 애니메이션을 갱신한 뒤 GoalSprite.AfterPillars와 HoloSound를 호출한다.

'@)
    }
    $owner = ''
    foreach ($handle in $meta.MethodDefinitions) {
        $method = $meta.GetMethodDefinition($handle)
        $token = [MetadataTokens]::GetToken([EntityHandle]$handle)
        $name = $names[$token]
        $parent = $names[[MetadataTokens]::GetToken([EntityHandle]$method.GetDeclaringType())]
        if ($parent -ne $owner) {
            $owner = $parent
            $report.Add('')
            $report.Add('## `' + $owner + '`')
            $report.Add('')
            $report.Add('| 토큰 | 메서드 | 호출 및 생성 | 필드 기록 |')
            $report.Add('|---|---|---|---|')
        }
        $calls = [Collections.Generic.List[string]]::new()
        $writes = [Collections.Generic.List[string]]::new()
        if (!$method.RelativeVirtualAddress) {
            $report.Add(('| {0:x8} | `{1}` | IL 본문 없음 | |' -f $token,$name))
            continue
        }
        $bytes = [PEReaderExtensions]::GetMethodBody($pe,$method.RelativeVirtualAddress).GetILBytes()
        $show = $Trace -and $name -match $Trace
        if ($show) { '{0:x8} {1}' -f $token,$name }
        for ($pos=0; $pos -lt $bytes.Length;) {
            $at = $pos
            $code = [int]$bytes[$pos++]
            if ($code -eq 254) { $code = 65024 + $bytes[$pos++] }
            $op = $codes[$code]
            if (!$op) { throw "Unknown IL opcode $code in $name" }
            $size = switch ($op.OperandType.ToString()) {
                InlineNone { 0 }
                ShortInlineVar { 1 }
                ShortInlineI { 1 }
                ShortInlineBrTarget { 1 }
                InlineVar { 2 }
                InlineI8 { 8 }
                InlineR { 8 }
                InlineSwitch { 4 + 4 * [BitConverter]::ToInt32($bytes,$pos) }
                default { 4 }
            }
            $arg = ''
            if ($op.OperandType -eq 'InlineSwitch') {
                $targets = for ($offset=4; $offset -lt $size; $offset+=4) {
                    '{0:x4}' -f ($pos+$size+[BitConverter]::ToInt32($bytes,$pos+$offset))
                }
                $arg = $targets -join ', '
            } elseif ($size -eq 8) {
                if ($op.OperandType -eq 'InlineR') { $arg = [BitConverter]::ToDouble($bytes,$pos) }
                else { $arg = [BitConverter]::ToInt64($bytes,$pos) }
            } elseif ($size -eq 2) {
                $arg = [BitConverter]::ToUInt16($bytes,$pos)
            } elseif ($size -eq 4) {
                $arg = [BitConverter]::ToInt32($bytes,$pos)
                if ($op.OperandType -match '^Inline(Method|Field|Type|Tok)$') { $arg = $names[$arg] }
                elseif ($op.OperandType -eq 'InlineBrTarget') { $arg = '{0:x4}' -f ($arg+$pos+4) }
                elseif ($op.OperandType -eq 'ShortInlineR') { $arg = [BitConverter]::ToSingle($bytes,$pos) }
            } elseif ($size -eq 1) {
                $arg = [int]$bytes[$pos]
                if ($arg -ge 128 -and $op.OperandType -ne 'ShortInlineVar') { $arg -= 256 }
                if ($op.OperandType -eq 'ShortInlineBrTarget') { $arg = '{0:x4}' -f ($arg+$pos+1) }
            }
            if ($op.Name -in 'call','callvirt','newobj','stfld','stsfld') {
                $item = '{0:x4} `{1}`' -f $at,$arg
                if ($op.Name.StartsWith('st')) { $writes.Add($item) }
                else { $calls.Add($item) }
            }
            if ($show) { '{0:x4} {1} {2}' -f $at,$op.Name,$arg }
            $pos += $size
        }
        $report.Add(('| {0:x8} | `{1}` | {2} | {3} |' -f $token,$meta.GetString($method.Name),($calls -join '<br>'),($writes -join '<br>')))
        if ($pos -ne $bytes.Length) { throw "Truncated IL in $name" }
    }
    $report | Set-Content -LiteralPath $Out -Encoding utf8
} finally {
    $pe.Dispose()
}
