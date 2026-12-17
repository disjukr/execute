import { indexOf } from "../../build-tools.js";

// Keep Wine's run-once states and publish the winning context with its CAS.
// The guest address-wait queue rechecks that state before sleeping and
// wakes all contenders when an initializer completes or abandons the call.
export function adaptRunOnce(runOnce) {
  for (const [before, after] of [
    ["ULONG_PTR next, val", "ULONG_PTR val"],
    [`            next = val & ~3;
            if (InterlockedCompareExchangePointer( &once->Ptr, (void *)((ULONG_PTR)&next | 1),
                                                   (void *)val ) == (void *)val)
                NtWaitForKeyedEvent( 0, &next, FALSE, NULL );`,
      "            RtlWaitOnAddress( &once->Ptr, &val, sizeof(val), NULL );"],
    [`            val &= ~3;
            while (val)
            {
                ULONG_PTR next = *(ULONG_PTR *)val;
                NtReleaseKeyedEvent( 0, (void *)val, FALSE, NULL );
                val = next;
            }`,
      "            RtlWakeAddressAll( &once->Ptr );"],
  ]) {
    indexOf(runOnce, before);
    runOnce = runOnce.replace(before, after);
  }
  return runOnce;
}
