// SPDX-License-Identifier: MIT
import {readFileSync,writeFileSync} from 'node:fs';
import {pinnedWineDxbc} from '../../lib/tests/fixtures/iridia-webgpu/wine-dxbc.mjs';

const source=new URL('../../vendor/wine/dlls/d3d11/tests/d3d11.c',import.meta.url);
const dxbc=pinnedWineDxbc(readFileSync(source,'utf8'));
const rows=[
  ['vs_a','test_create_input_layout','vs_code'],
  ['literal_ps','test_render_a8','ps_code'],
].map(([name,fn,variable])=>'static const unsigned char '+name+'[]={'+[...dxbc(fn,variable)].join(',')+'};');
writeFileSync(process.argv[2],'/* Test data from Wine dlls/d3d11/tests/d3d11.c */\n'+rows.join('\n')+'\n');
