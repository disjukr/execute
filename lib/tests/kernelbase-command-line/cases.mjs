/* SPDX-License-Identifier: GPL-2.0-or-later */
export const path="C:\\Guest Data\\테스트.exe", child="C:\\Guest Data\\child.exe";
export const routes=["direct","api-set"];
const tail=' "two words" "" slash\\tail \\"quote 😀';
export const nodeLines=[undefined,"N"+tail];
export const browserLines=[undefined,"P"+tail];
export const missing=error=>/Missing export GetCommandLineW in (?:kernelbase\.dll|api-ms-win-core-processenvironment-l1-1-0\.dll \(loaded from (?:[^)]*\\)?kernelbase\.dll\))/i.test(String(error));
