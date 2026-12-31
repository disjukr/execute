// SPDX-License-Identifier: MIT
// The plane and triangle captures use the same recorded owner. For the
// traversal, train a separate weighted path from each capture's Tier 1
// observations. Keep the three distinct inputs under their own file names.
export const a01Loops=[
  {name:"triangle",id:"020",lengths:[58,117,340,341,346,347,352,353],owner:true},
  {name:"plane",id:"022",lengths:[58,79],owner:true},
  ...["022","023","032"].map(id=>({name:"sweep-"+id,control:"sweep",id,
    lengths:[52,53,73,74,94,95,115,116,140,141,159,160]})),
];

export const a01Calls=[
  {name:"bounds",recording:"a01-diag15-b/segments/022",sites:{
    caller:0x569a20n,target:0x9b73d0n,consumer:0x569a92n,shareWith:0x9cec52n,shareReturn:0x9cec60n}},
  {name:"overlap",recording:"a01-pair190tr/segments/030",sites:{
    caller:0x9c079dn,target:0x569980n,consumer:0x9c07afn}},
];
