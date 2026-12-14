import {writeFileSync} from "node:fs";
import {join,resolve} from "node:path";
import {readText,indexOf} from "../../build-tools.js";
import {collectionInterface} from "./application-languages-build.js";
import {declareInspectableInterface,parameterizedId} from "./property-value-build.js";

// PropertySet and ValueSet both expose the string-to-object map ABI.
// Instantiate the same generic interfaces as Wine's IDL compiler.
export function writeMaps(work) {
  const wine=resolve(import.meta.dirname,"../../../vendor/wine");
  const collections=readText(join(wine,"include/windows.foundation.collections.idl"));
  const foundation=readText(join(wine,"include/windows.foundation.idl"));
  const read=file=>readText(join(wine,"dlls/wintypes",file));
  const header=read("private.h"), map=read("map.c"), set=read("propertyset.c");
  const signature="string;cinterface(IInspectable)";
  const suffix="_HSTRING_IInspectable";
  const pair="IKeyValuePair"+suffix;
  function generic(name) {
    const start=indexOf(collections,"interface "+name+"<K, V> : IInspectable");
    const id=collections.slice(collections.lastIndexOf("uuid(",start)+5,start).split(")")[0];
    const body=collections.slice(start,indexOf(collections,"}",start)+1)
      .replaceAll("Windows.Foundation.Collections.","")
      .replaceAll("<K, V>",suffix).replace(/\bK\b/g,"HSTRING").replace(/\bV\b/g,"IInspectable *")
      .replace("[eventadd] HRESULT MapChanged","HRESULT add_MapChanged")
      .replace("[eventremove] HRESULT MapChanged","HRESULT remove_MapChanged")
      .replace("MapChangedEventHandler_","IMapChangedEventHandler_");
    return {id,code:declareInspectableInterface("uuid("+parameterizedId(id,signature)+")\n"+body,name+suffix)};
  }
  const pairType=generic("IKeyValuePair");
  const propertySet=declareInspectableInterface(foundation,"IPropertySet");
  const mapBody=map.slice(indexOf(map,"struct map_entry\n"));
  const setBody=set.slice(indexOf(set,"struct propertyset\n"),indexOf(set,"static struct propertyset_factory propertyset_factory ="))
    .replace("    IInspectable *map_inner;","$&\n    const WCHAR *name;")
    .replace("    IActivationFactory IActivationFactory_iface;","$&\n    const WCHAR *name;")
    .replace("    impl->ref = 1;","$&\n    impl->name = impl_from_IActivationFactory(iface)->name;")
    .replace(/(propertyset_GetRuntimeClassName\([^{]+\{)[^}]+}/,
      "$1\n    return collection_class_name(impl_from_IPropertySet(iface)->name,class_name);\n}")
    .replace(/(factory_GetRuntimeClassName\([^{]+\{)[^}]+}/,
      "$1\n    return collection_class_name(impl_from_IActivationFactory(iface)->name,class_name);\n}");
  writeFileSync(join(work,"wine-map.inc"),[
    map.slice(0,indexOf(map,"#define COBJMACROS")),
    "typedef struct IMapChangedEventHandler_HSTRING_IInspectable IMapChangedEventHandler_HSTRING_IInspectable;",
    propertySet,pairType.code,
    ...["IIterator","IIterable"].map(name=>collectionInterface(collections,name,pair,pair+" *",
      "pinterface({"+pairType.id+"};"+signature+")")),
    ...["IMapView","IMap","IObservableMap"].map(name=>generic(name).code),
    ...["IPropertySet",pair,"IIterator_"+pair,"IIterable_"+pair,"IMapView"+suffix,
      "IMap"+suffix,"IObservableMap"+suffix].map(name=>"typedef struct "+name+"Vtbl "+name+"Vtbl;"),
    header.slice(indexOf(header,"struct map_iids\n"),indexOf(header,"extern HRESULT single_threaded_map_create")),
    header.slice(indexOf(header,"#define DEFINE_IINSPECTABLE_OUTER(")).split("\n").slice(0,2).join("\n"),
    mapBody,set.slice(0,indexOf(set,"#define COBJMACROS")),setBody,
  ].join("\n"));
}
