// The dev server and the in-memory guest copy the same allowlist.
export const targets = {
  fixture: ["desktop-ansi.exe"],
  interop: ["d3d10-interop.exe"],
  tm: ["TmForever.exe", "binkw32.dll", "d3dx9_30.dll", "OpenAL32.dll", "wrap_oal.dll", "Nadeo.ini"],
  chess: ["chess.exe", "chess.dll", "en-US/chess.exe.mui"],
  aio: ["AIO-Graphics-Test-64bit.exe"],
};
export const uiFonts = ["segoeui.ttf", "segoeuib.ttf"];
export const compilerFiles = ["d3dcompiler_47.dll", "msvcp_win.dll"];
export const apis = ["dx7", "ddraw2d", "dx8", "dx9", "dx10", "dx11", "dx12", "gl", "vk"];
