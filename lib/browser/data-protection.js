// SAME_PROCESS buffers must keep their length and may be copied before use.
// Hold only the IV and authentication tag outside the guest, indexed by
// the first ciphertext block. Keep these records until the process exits,
// since unprotecting one copy must not invalidate the others.
export class GuestMemoryProtection {
  #key;
  #records=new Map();
  async protect({input,output,decrypt}) {
    if (!(input instanceof Uint8Array) || !(output instanceof SharedArrayBuffer) ||
        !input.length || input.length%16 || input.length>16*1024*1024 ||
        output.byteLength!==input.length) return 87;
    const id=bytes=>String.fromCharCode(...bytes.subarray(0,16));
    const dest=new Uint8Array(output);
    try {
      if (decrypt) {
        const record=this.#records.get(id(input));
        if (!record) return 13;
        const sealed=new Uint8Array(input.length+16);
        sealed.set(input);
        sealed.set(record.tag,input.length);
        const clear=new Uint8Array(await crypto.subtle.decrypt({name:'AES-GCM',iv:record.iv},await this.#key,sealed));
        dest.set(clear);
        clear.fill(0);
      } else {
        this.#key??=crypto.subtle.generateKey({name:'AES-GCM',length:256},false,['encrypt','decrypt']);
        const iv=crypto.getRandomValues(new Uint8Array(12));
        const sealed=new Uint8Array(await crypto.subtle.encrypt({name:'AES-GCM',iv},await this.#key,input));
        const index=id(sealed);
        if (this.#records.size>=65536 || this.#records.has(index)) return 8;
        this.#records.set(index,{iv,tag:sealed.slice(-16)});
        dest.set(sealed.subarray(0,input.length));
      }
      return 0;
    } catch {
      return decrypt ? 13 : 31;
    }
  }
}

// The caller owns the key and its lifetime. One worker serves every guest
// process using that profile. No key material is copied into guest memory.
export async function protectGuestData(key,request) {
  if (!key || key.extractable!==false || key.algorithm?.name!=='AES-GCM' ||
      key.algorithm.length!==256 || !key.usages.includes('encrypt') || !key.usages.includes('decrypt'))
    return 50; // ERROR_NOT_SUPPORTED
  const {decrypt,input,entropy,output}=request;
  const limit=16*1024*1024;
  if (!(input instanceof Uint8Array) || !(entropy instanceof Uint8Array) ||
      !(output instanceof SharedArrayBuffer) || input.length>limit || entropy.length>limit ||
      output.byteLength!==input.length+(decrypt ? -32 : 32)) return 87;
  // EXD1, 96-bit nonce, ciphertext (including description), 128-bit tag.
  // The extra entropy is required again on read and never stored in the blob.
  const magic=[0x45,0x58,0x44,1];
  const header=decrypt ? input.slice(0,16) : new Uint8Array(16);
  if (decrypt) {
    if (magic.some((v,i)=>v!==header[i])) return 13;
  } else {
    header.set(magic);
    crypto.getRandomValues(header.subarray(4));
  }
  const additionalData=new Uint8Array(header.length+entropy.length);
  additionalData.set(header);
  additionalData.set(entropy,header.length);
  const algorithm={name:'AES-GCM',iv:header.subarray(4),additionalData,tagLength:128};
  try {
    const dest=new Uint8Array(output);
    if (decrypt) {
      const plaintext=new Uint8Array(await crypto.subtle.decrypt(algorithm,key,input.subarray(16)));
      dest.set(plaintext);
      plaintext.fill(0);
    } else {
      const encrypted=await crypto.subtle.encrypt(algorithm,key,input);
      dest.set(header);
      dest.set(new Uint8Array(encrypted),16);
    }
    return 0;
  } catch {
    return decrypt ? 13 : 31; // ERROR_INVALID_DATA or ERROR_GEN_FAILURE
  } finally {
    additionalData.fill(0);
  }
}
