export const variants=["kernelbase.dll","kernelbase-936.dll","kernelbase-949.dll","kernelbase-950.dll"];
export const routes=["direct","api-set"];
export const cwds=[
  {cwd:"C:\\Work\\Start\\",tag:"C"},
  {cwd:"D:\\Sandbox\\Other\\",tag:"D"},
];
export const absentExport=/Missing export GetFullPathNameW .*loaded from kernelbase\.dll/;
export const image=route=>"C:\\Apps\\"+route+".exe";
export const expected=mode=>variants.flatMap(dll=>routes.flatMap(route=>
  (mode==="prior"?cwds.slice(0,1):cwds).map(({cwd})=>({dll,route,cwd,
    result:mode==="prior"?"missing GetFullPathNameW":42}))));
