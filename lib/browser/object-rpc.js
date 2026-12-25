// SPDX-License-Identifier: MIT

// Only these Wine operations use two unsigned scalar request words and
// the standard status plus four-word reply. Keep this list common to the
// process worker and the broker so both agree when to reuse the mailbox.
function objectOperation(op) {
  return op===RPC_OBJECT_WAIT || op===RPC_OBJECT_WAIT_ALERTABLE ||
    op===RPC_RELEASE_SEMAPHORE || op===RPC_EVENT_CHANGE || op===RPC_RELEASE_MUTANT;
}
