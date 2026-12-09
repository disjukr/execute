// Internal negotiation helpers for the first windowed D3D9 profile.
// This is not a guest ABI or a backend probe. Nothing here creates a device,
// loads a renderer, or asserts that a browser supports D3D9.

const UNKNOWN=0, X8R8G8B8=22, HAL=1, DISCARD=1, DEFAULT_INTERVAL=0;
const SOFTWARE_VP=0x20, NO_WINDOW_CHANGES=0x800;
const MAX_U32=0xffffffff;
const bytesPerPixel=4;
const invalid=Object.freeze({status:"invalid-call"});
const unavailable=Object.freeze({status:"not-available"});

const uint=(value,min=0,max=MAX_U32)=>Number.isSafeInteger(value) && value>=min && value<=max;
const epoch=value=>uint(value,1,Number.MAX_SAFE_INTEGER);
const positive=value=>uint(value,1);

function fits(width,height,limits) {
  return positive(width) && positive(height) && width<=limits.maxWidth && height<=limits.maxHeight &&
    width<=Math.floor(limits.maxBytes/(height*bytesPerPixel));
}

// The caller must own the backend generation and supply observations from a
// real allocation, clear and present on it. Generic WebGL2 discovery, hardware
// labels and texture limit queries alone cannot create this descriptor.
export function describeD3D9WindowedX8(measured) {
  const {backend,generation,displayMode,limits,probe}=measured??{};
  if (backend!=="webgl2" || !epoch(generation) || !displayMode || !limits || !probe ||
      !positive(displayMode.width) || !positive(displayMode.height) ||
      displayMode.format!==X8R8G8B8 || !uint(displayMode.refreshRate) ||
      !positive(limits.maxWidth) || !positive(limits.maxHeight) ||
      !uint(limits.maxBytes,bytesPerPixel,Number.MAX_SAFE_INTEGER) ||
      probe.generation!==generation || probe.backBufferFormat!==X8R8G8B8 || probe.storageFormat!=="rgba8unorm" ||
      probe.clear!=="verified" || probe.present!=="verified" || !fits(probe.width,probe.height,limits)) return null;
  return Object.freeze({
    generation,
    adapter:0,
    deviceType:HAL,
    displayMode:Object.freeze({width:displayMode.width,height:displayMode.height,
      format:displayMode.format,refreshRate:displayMode.refreshRate}),
    limits:Object.freeze({maxWidth:limits.maxWidth,maxHeight:limits.maxHeight,maxBytes:limits.maxBytes}),
    backBufferFormat:X8R8G8B8,
    storageFormat:"rgba8unorm",
  });
}

// Shape shared by a CheckDeviceType-style query and the eventual CreateDevice
// preflight. The live generation is supplied by the caller that owns the
// renderer, not by the SDK request. Admission never promises an allocation.
export function checkD3D9WindowedX8Type(descriptor,liveGeneration,request) {
  const {adapter,deviceType,adapterFormat,backBufferFormat,windowed}=request??{};
  if (!uint(adapter) || !uint(deviceType) || !uint(adapterFormat) || !uint(backBufferFormat) ||
      typeof windowed!=="boolean") return invalid;
  if (!descriptor || !epoch(liveGeneration) || descriptor.generation!==liveGeneration) return unavailable;
  if (adapter!==descriptor.adapter) return invalid;
  if (!windowed || deviceType!==descriptor.deviceType || adapterFormat!==descriptor.displayMode.format ||
      (backBufferFormat!==UNKNOWN && backBufferFormat!==descriptor.backBufferFormat)) return unavailable;
  return Object.freeze({status:"admitted",backBufferFormat:descriptor.backBufferFormat});
}

export function resolveD3D9WindowedX8Create(descriptor,liveGeneration,request,clientArea) {
  const {backBufferWidth,backBufferHeight,backBufferCount,behaviorFlags,swapEffect,presentationInterval,
    multiSampleType,multiSampleQuality,enableAutoDepthStencil,autoDepthStencilFormat,flags,
    fullScreenRefreshRate}=request??{};
  if (![backBufferWidth,backBufferHeight,backBufferCount,behaviorFlags,swapEffect,presentationInterval,
    multiSampleType,multiSampleQuality,autoDepthStencilFormat,flags,fullScreenRefreshRate].every(value=>uint(value)) ||
    typeof enableAutoDepthStencil!=="boolean") return invalid;
  const type=checkD3D9WindowedX8Type(descriptor,liveGeneration,request);
  if (type.status!=="admitted") return type;
  if ((behaviorFlags!==SOFTWARE_VP && behaviorFlags!==(SOFTWARE_VP|NO_WINDOW_CHANGES)) ||
      backBufferCount>1 || swapEffect!==DISCARD || presentationInterval!==DEFAULT_INTERVAL ||
      multiSampleType!==0 || multiSampleQuality!==0 || enableAutoDepthStencil ||
      autoDepthStencilFormat!==UNKNOWN || flags!==0 || fullScreenRefreshRate!==0) return unavailable;

  // Only zero dimensions use the owner's current client rectangle. A zero
  // area while minimized cannot create a backbuffer. Explicit sizes don't
  // depend on observations for the other dimension unless it too is zero.
  const width=backBufferWidth || clientArea?.width, height=backBufferHeight || clientArea?.height;
  if (!positive(width) || !positive(height)) return invalid;
  if (!fits(width,height,descriptor.limits)) return unavailable;
  return Object.freeze({status:"admitted",generation:descriptor.generation,adapter:descriptor.adapter,
    backBufferWidth:width,backBufferHeight:height,backBufferCount:1,backBufferFormat:type.backBufferFormat,
    storageFormat:descriptor.storageFormat,targetBytes:width*height*bytesPerPixel});
}
