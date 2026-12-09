import {createPrivateD3D9WindowedX8Owners} from "../../../browser/graphics/d3d9-windowed-x8-owner.js";

const type={adapter:0,deviceType:1,adapterFormat:22,backBufferFormat:0,windowed:true};
const options={displayMode:{width:11,height:7,format:22,refreshRate:0},
  limits:{maxWidth:32,maxHeight:32,maxBytes:4096}};
const assert=(condition,message)=>{if(!condition) throw new Error(message);};

try {
  let webglReadbacks=0;
  WebGL2RenderingContext.prototype.readPixels=()=>{
    webglReadbacks++;
    throw new Error("private presentation must not read WebGL pixels");
  };
  const owners=createPrivateD3D9WindowedX8Owners();
  const first=owners.open(options);
  assert(first && owners.open(options)===null,"expected one exclusively owned renderer");
  assert(first.checkType(type).status==="not-available","unmeasured renderer advertised X8");
  const firstResult=await first.verify();
  assert(firstResult?.generation===1 && firstResult?.rgba.join(",")==="92,57,162,255",
    "expected a real fenced opaque X8 bitmap belonging to generation 1");
  assert(first.checkType(type).status==="admitted","measured renderer did not admit X8");
  first.close();
  const second=owners.open(options);
  assert(second?.generation===2 && (await first.verify())===null &&
    second.checkType(type).status==="not-available","replacement inherited stale proof");
  const secondResult=await second.verify();
  assert(secondResult?.generation===2 && secondResult?.rgba.join(",")==="92,57,162,255",
    "expected an independently measured bitmap belonging to generation 2");
  const replacementAdmitted=second.checkType(type).status==="admitted";
  second.close();
  assert(replacementAdmitted,"fresh proof did not admit the replacement");
  assert(webglReadbacks===0,"presentation read back WebGL pixels");
  postMessage({samples:[firstResult,secondResult],retiredProofRejected:true,
    replacementAdmitted,webglReadbacks});
} catch (error) {
  postMessage({error:error.stack??String(error)});
}
