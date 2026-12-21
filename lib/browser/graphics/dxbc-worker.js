// SPDX-License-Identifier: MIT
// Dedicated compiler worker, serialized by the owning DXGI transfer queue.
import {translateSm4} from "./sm4.js";

self.onmessage = ({data}) => {
  try {
    self.postMessage({value:translateSm4(data.stage, data.bytes)});
  } catch (error) {
    self.postMessage({error:error.message});
  }
};
