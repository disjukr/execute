/* SPDX-License-Identifier: GPL-2.0-or-later */
export const path="C:\\Fixtures\\std-handle.exe", child="C:\\Fixtures\\child.exe";
export const input="C:\\Fixtures\\sample.txt";
export const routes=["direct","api-set"];
export const nodeLines=[undefined,"N"];
export const browserLines=[undefined,"P"];
export const missing=error=>/Missing export GetStdHandle in (?:kernelbase\.dll|api-ms-win-core-processenvironment-l1-1-0\.dll \(loaded from (?:[^)]*\\)?kernelbase\.dll\))/i.test(String(error));
