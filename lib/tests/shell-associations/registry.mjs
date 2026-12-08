// Deliberately conflicting supported guest classes prove primary-value
// ordering across the whole chain, then secondary-value fallback.
const data=new Map([
  [".probe",{"":"Fixture.Prog"}],
  ["Fixture.Prog",{PreviewDetails:"prop:System.Title;*System.Size;System.Title"}],
  ["SystemFileAssociations\\.probe",{PreviewDetails:"prop:System.Author"}],
  [".consumer",{"":"Fixture.Consumer"}],
  ["Fixture.Consumer",{PreviewDetails:"prop:System.Title;*System.Size;System.Title;System.Author;System.DateModified"}],
  [".fallback",{"":"Fixture.Fallback"}],
  ["Fixture.Fallback",{Details:"prop:System.Title"}],
  ["SystemFileAssociations\\.fallback",{PreviewDetails:"prop:System.Size"}],
  [".legacy",{"":"Fixture.Legacy"}],
  ["Fixture.Legacy",{Details:"prop:System.Title"}],
  ["Fixture.Direct",{PreviewDetails:"prop:System.ItemTypeText"}],
  ["Fixture.BadPrefix",{PreviewDetails:"not a property list"}],
  [".denied",{"":"Fixture.Denied"}],
  ["Fixture.Denied",{}],
  [".corrupt",{"":"Fixture.Corrupt"}],
  ["Fixture.Corrupt",{PreviewDetails:[1,new Uint8Array([0,0,65,0,0,0])]}],
  [".badprog",{"":"Outside\\Key"}],
  ["Fixture.Parser",{PreviewDetails:"prop:System.UnknownKey"}],
  [".dates",{"":"Fixture.DateDefaults"}],
  ["Fixture.DateDefaults",{SetDefaultsFor:"prop:System.Document.DateCreated;System.Photo.DateTaken;System.Document.DateCreated"}],
  [".mixed",{"":"Fixture.MixedDefaults"}],
  ["Fixture.MixedDefaults",{SetDefaultsFor:"prop:System.Photo.DateTaken;System.Author"}],
  [".malformed",{"":"Fixture.MalformedDefaults"}],
  ["Fixture.MalformedDefaults",{SetDefaultsFor:"bad:System.Photo.DateTaken"}],
  ["*",{Details:"prop:System.ItemTypeText",SetDefaultsFor:"prop:System.Photo.DateTaken"}],
]);

export function scopedRegistry(log,empty=false) {
  function check({hive,view,path}) {
    if (hive!=="HKEY_CLASSES_ROOT" || view!==64 || path==="Outside\\Key")
      throw Error("Unexpected registry scope: "+hive+" "+view+" "+path);
    return path;
  }
  return {
    hasKey(key) {
      const path=check(key);
      log.push(["open",path]);
      if (!empty && path==="Fixture.Denied") throw Error("Access denied");
      return !empty && data.has(path);
    },
    readValue(key,name) {
      const path=check(key);
      log.push(["read",path,name]);
      const value=data.get(path)?.[name];
      if (value===undefined) return undefined;
      if (Array.isArray(value)) return {type:value[0],bytes:value[1]};
      const bytes=new Uint8Array((value.length+1)*2), words=new DataView(bytes.buffer);
      for (let i=0;i<value.length;++i) words.setUint16(i*2,value.charCodeAt(i),true);
      return {type:1,bytes};
    },
    writeValue(key,name) {
      log.push(["unexpected write",key.path,name]);
      throw Error("Fixture permits no writes");
    },
  };
}
