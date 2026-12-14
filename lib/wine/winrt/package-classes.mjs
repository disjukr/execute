// Private opt-in AppX class inventory. No activation, global search or I/O
// other than an explicit, scoped readability receipt for the winning DLL.
const foundation = "http://schemas.microsoft.com/appx/manifest/foundation/windows10";
const extensionKind = "windows.activatableClass.inProcessServer";
const packagePattern = /^([A-Z0-9][A-Z0-9.-]{2,49})_(\d+\.\d+\.\d+\.\d+)_([A-Z0-9]+)_([A-Z0-9.~-]*)_([A-Z0-9]{13})$/i;
const byAsciiCase = value => value.replace(/[A-Z]/g, c => c.toLowerCase());
const validClass = value => typeof value === "string" && value.length > 0 && value.length <= 255 &&
  !/^[.]|[.]$|[<>"|:/\\?*\u0000-\u001f\u007f]/u.test(value) && value.trim() === value;
const fail = message => { throw new Error("Invalid scoped AppX WinRT metadata: "+message); };
const result = kind => Object.freeze({kind});
const absent = result("absent"), ambiguous = result("ambiguous"), unavailable = result("unavailable");

function pathComponents(path) {
  const parts=path.split("\\");
  if (parts.some(part => !part || part.length > 255 || part === "." || part === ".." ||
      /^[ ]|[ .]$|[/:*?"<>|%\u0000-\u001f\u007f]/u.test(part) ||
      /^(?:con|prn|aux|nul|com[1-9¹²³]|lpt[1-9¹²³]|conin\$|conout\$)(?:[ .]|$)/i.test(part)))
    fail("noncanonical Windows path component");
  return parts;
}
function relativePath(input, suffix) {
  if (typeof input !== "string" || !input || input.length >= 32767) fail("invalid relative path");
  const path=input.replaceAll("/","\\");
  pathComponents(path);
  if (!path.toLowerCase().endsWith(suffix)) fail("unexpected file extension");
  return path;
}
function absolutePath(input) {
  if (typeof input !== "string" || !/^[A-Za-z]:\\./u.test(input) || input.length >= 32767)
    fail("expected drive-absolute path");
  pathComponents(input.slice(3));
  return input;
}
const childElements = (parent, name) => Array.from(parent.children)
  .filter(e => e.namespaceURI === foundation && e.localName === name);
function exactly(parent,name) {
  const nodes=childElements(parent,name);
  if (nodes.length!==1) fail("expected exactly one "+name);
  return nodes[0];
}
function leafText(node) {
  if (node.children.length) fail("expected a plain manifest path");
  // Keep the declared path verbatim after XML parsing. Normalizing away a
  // trailing space would silently authorize a different file.
  return node.textContent;
}
function withRoot(root,path) { return absolutePath(root+"\\"+path); }

function validateRecord(source) {
  const packageFullName=source?.packageFullName;
  const match=typeof packageFullName==="string" && packageFullName.match(packagePattern);
  const identity=source?.identity;
  if (!match || !identity || match[1]!==identity.name || match[2]!==identity.version ||
      match[3]!==identity.architecture || match[4]!==identity.resourceId ||
      typeof identity.publisher!=="string" || !identity.publisher)
    fail("package full name does not match its verified identity");
  if (!Number.isSafeInteger(source.priority) || source.priority<0 || !Array.isArray(source.dependencies))
    fail("invalid graph priority/dependencies");
  const dependencies=source.dependencies.map(id => {
    if (typeof id!=="string" || !packagePattern.test(id)) fail("invalid dependency package ID");
    return byAsciiCase(id);
  });
  if (new Set(dependencies).size !== dependencies.length) fail("duplicate dependency edge");
  return {packageFullName,identity:{...identity},packageRoot:absolutePath(source.packageRoot),
    priority:source.priority,dependencies,manifestText:source.manifestText};
}

function parseManifest(record, ownerExe) {
  const xml=record.manifestText;
  if (typeof xml!=="string" || !xml.length || xml.length>8*1024*1024 || /<!DOCTYPE|<!ENTITY/u.test(xml))
    fail("manifest must be bounded XML without a DTD");
  const doc=new DOMParser().parseFromString(xml,"application/xml");
  const root=doc.documentElement;
  if (!root || doc.doctype || root.localName!=="Package" || root.namespaceURI!==foundation ||
      doc.getElementsByTagNameNS("http://www.mozilla.org/newlayout/xml/parsererror.xml","parsererror").length)
    fail("not a Windows 10 foundation package manifest");
  const identity=exactly(root,"Identity");
  for (const [attr,prop] of [["Name","name"],["Publisher","publisher"],["Version","version"],
    ["ProcessorArchitecture","architecture"],["ResourceId","resourceId"]]) {
    if ((identity.getAttribute(attr)??(attr==="ResourceId"?"":null))!==record.identity[prop])
      fail("manifest "+attr+" differs from verified package identity");
  }
  if (ownerExe!==undefined) {
    const apps=childElements(exactly(root,"Applications"),"Application");
    const matches=apps.filter(node => {
      const path=node.getAttribute("Executable");
      return path && byAsciiCase(withRoot(record.packageRoot,relativePath(path,".exe")))===byAsciiCase(ownerExe);
    });
    if (matches.length!==1) fail("launch executable is not uniquely declared in the owner manifest");
  }

  const groups=childElements(root,"Extensions");
  if (groups.length>1) fail("ambiguous package Extensions");
  const rows=[];
  for (const item of groups.flatMap(group => childElements(group,"Extension"))) {
    if (item.getAttribute("Category")!==extensionKind) continue;
    const host=exactly(item,"InProcessServer");
    const path=withRoot(record.packageRoot,relativePath(leafText(exactly(host,"Path")),".dll"));
    const declarations=childElements(host,"ActivatableClass");
    if (!declarations.length || declarations.length>65535) fail("invalid in-process class count");
    for (const node of declarations) {
      const classId=node.getAttribute("ActivatableClassId"), threadingModel=node.getAttribute("ThreadingModel");
      if (!validClass(classId) || !["sta","mta","both"].includes(threadingModel)) fail("invalid class declaration");
      rows.push(Object.freeze({classId,packageFullName:record.packageFullName,modulePath:path,threadingModel}));
    }
  }
  return rows;
}

/**
 * The caller supplies exactly read-only manifest text and Windows-verified
 * package IDs, identities, canonical paths and dependency ranks. This XML does
 * not confer their trust. Only reachable packages are parsed or considered.
 * Precedence is an explicit input to this private proof, not Windows rank
 * emulation. The owner has priority 0; smaller dependency priorities win.
 *
 * verifyReadable(path, packageFullName) must open/check the file in the
 * same scoped file provider a loader would use, independently verifying its
 * final path + owner (including reparse points). Return {kind:"file",path,
 * packageFullName}. Another object or a rejected check has no usable route.
 */
export function createPackageClassResolver({ownerId,executablePath,packages,verifyReadable}) {
  if (typeof ownerId!=="string" || !packagePattern.test(ownerId) ||
      typeof verifyReadable!=="function" || !Array.isArray(packages) || !packages.length || packages.length>1024)
    fail("invalid owner/provider/package list");
  const root=byAsciiCase(ownerId), exe=absolutePath(executablePath), keyed=new Map();
  for (const pkg of packages) {
    if (typeof pkg?.packageFullName!=="string" || !packagePattern.test(pkg.packageFullName)) fail("invalid package ID");
    const key=byAsciiCase(pkg.packageFullName);
    if (keyed.has(key)) fail("duplicate package ID");
    keyed.set(key,pkg);
  }
  const active=new Set(), visited=new Set(), index=new Map();
  function visit(key) {
    if (active.has(key)) fail("cyclic package dependencies");
    if (visited.has(key)) return;
    const source=keyed.get(key);
    if (!source) fail("missing reachable package identity");
    const record=validateRecord(source);
    if ((record.priority===0)!==(key===root)) fail("owner priority must be unique");
    active.add(key);
    for (const row of parseManifest(record,key===root?exe:undefined)) {
      const prior=index.get(row.classId);
      if (!prior || record.priority<prior.value)
        index.set(row.classId,{value:record.priority,row,duplicate:false});
      else if (record.priority===prior.value) prior.duplicate=true;
    }
    for (const dep of record.dependencies) visit(dep);
    active.delete(key);
    visited.add(key);
  }
  visit(root);

  const resolve = async classId => {
    if (!validClass(classId)) return absent;
    const candidate=index.get(classId);
    if (!candidate) return absent;
    if (candidate.duplicate) return ambiguous;
    const declared=candidate.row;
    try {
      const {kind,path,packageFullName}=await verifyReadable(declared.modulePath,declared.packageFullName) ?? {};
      if (kind!=="file" || typeof packageFullName!=="string" ||
          byAsciiCase(packageFullName)!==byAsciiCase(declared.packageFullName) ||
          byAsciiCase(absolutePath(path))!==byAsciiCase(declared.modulePath))
        return unavailable;
      // Preserve the checked actual provider path. Loader-side revalidation
      // must still use exact absolute path plus package scope when opening it.
      return Object.freeze({kind:"resolved",registration:Object.freeze({...declared,modulePath:path})});
    } catch {
      return unavailable;
    }
  };
  resolverOrigins.set(resolve,{exe,index});
  return resolve;
}

// Only resolvers created by this module can build a catalog. This is an
// internal provenance check, not an authorization capability in the guest.
const resolverOrigins = new WeakMap();
const wireMagic = 0x43525745; // "EWRC", little-endian
const wireMaxBytes = 2 * 1024 * 1024, wireMaxRows = 16384;
const models = {both:0,sta:1,mta:2};

// The Windows host has already traversed the registered dependency graph in
// search order. Preserve that order and the per-package file-open receipts.
export async function stageRegisteredClasses(ownerId, executablePath, sources, probe) {
  const readable=new Map();
  const packages=sources.map(source=>{
    const {packageFullName,publisher}=source;
    const [name,version,architecture,resourceId]=packageFullName.split("_");
    readable.set(packageFullName,new Set(source.readable.map(byAsciiCase)));
    return {...source,identity:{name,version,architecture,resourceId,publisher},
      dependencies:packageFullName===ownerId ? sources.filter(p=>p!==source).map(p=>p.packageFullName) : []};
  });
  const resolve=createPackageClassResolver({ownerId,executablePath,packages,
    async verifyReadable(path,packageFullName) {
      if (probe ? await probe(path) : readable.get(packageFullName)?.has(byAsciiCase(path))) return {kind:"file",path,packageFullName};
    }});
  return stageWinRtPackageCatalog(resolve);
}

function write16(view, offset, text) {
  view.setUint16(offset,text.length,true);
  offset+=2;
  for (let i=0;i<text.length;++i,offset+=2) view.setUint16(offset,text.charCodeAt(i),true);
  view.setUint16(offset,0,true);
  return offset+2;
}
const wireSize = text => 4+2*text.length;

/** This version targets Execute's current MAX_PATH compact loader. */
export async function stageWinRtPackageCatalog(resolve, classIds) {
  const source=resolverOrigins.get(resolve);
  const origin=source?.exe;
  if (source && classIds===undefined) classIds=[...source.index.keys()];
  if (!origin || !Array.isArray(classIds) || classIds.length>wireMaxRows ||
      classIds.some(id=>!validClass(id)) || new Set(classIds).size!==classIds.length)
    fail("invalid package catalog selection");
  if (origin.length>=260) fail("launch path exceeds the current guest loader limit");
  const entries=[], blocked=[];
  let size=16+wireSize(origin);
  for (const classId of [...classIds].sort()) {
    const candidate=await resolve(classId);
    if (candidate.kind!=="resolved") {
      blocked.push(Object.freeze({classId,reason:candidate.kind}));
      continue;
    }
    const row=candidate.registration;
    if (row.modulePath.length>=260 || row.packageFullName.length>=512) {
      blocked.push(Object.freeze({classId,reason:"outside-loader-limit"}));
      continue;
    }
    size+=2+wireSize(row.classId)+wireSize(row.packageFullName)+wireSize(row.modulePath);
    if (size>wireMaxBytes) fail("package catalog too large");
    entries.push(row);
  }
  const bytes=new Uint8Array(size), view=new DataView(bytes.buffer);
  view.setUint32(0,wireMagic,true);
  view.setUint32(4,1,true);
  view.setUint32(8,size,true);
  view.setUint32(12,entries.length,true);
  let offset=write16(view,16,origin);
  for (const row of entries) {
    view.setUint16(offset,models[row.threadingModel],true);
    offset=write16(view,offset+2,row.classId);
    offset=write16(view,offset,row.packageFullName);
    offset=write16(view,offset,row.modulePath);
  }
  return Object.freeze({bytes,registrations:Object.freeze(entries),blocked:Object.freeze(blocked)});
}
