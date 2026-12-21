import type { ShellItem, ShellProblem } from "./workspace";
import { extension } from "./view";

export type Text = (en: string, ko: string) => string;

export function localeText(ko: boolean): Text {
  return (english, korean) => ko ? korean : english;
}

export function problemText(t: Text, reason: ShellProblem) {
  switch (reason) {
    case "outside": return t("This location is outside the available folders.", "이 위치는 허용된 폴더 밖에 있습니다.");
    case "invalid": return t("The file name is not valid.", "파일 이름이 올바르지 않습니다.");
    case "missing": return t("File not found. Check the file name and try again.", "파일을 찾을 수 없습니다. 파일 이름을 확인하고 다시 시도하십시오.");
    case "notFolder": return t("Windows cannot find this folder.", "지정한 폴더를 찾을 수 없습니다.");
    case "exists": return t("An item with this name already exists.", "같은 이름의 항목이 이미 있습니다.");
    case "notEmpty": return t("The folder is not empty.", "폴더가 비어 있지 않습니다.");
    case "chooseFile": return t("Select a file or enter a file name.", "파일을 선택하거나 파일 이름을 입력하십시오.");
    case "chooseFolder": return t("Select a folder.", "폴더를 선택하십시오.");
    case "fileType": return t("Choose a file of the selected type.", "선택한 형식의 파일을 지정하십시오.");
    case "unassociated": return t("No app is associated with this file.", "이 파일을 열 수 있는 앱이 없습니다.");
    case "unavailable": return t("This operation is unavailable.", "이 작업을 사용할 수 없습니다.");
    case "differentFolders": return t("Choose files from one folder.", "한 폴더에 있는 파일을 선택하십시오.");
    case "denied": return t("Access is denied.", "액세스가 거부되었습니다.");
  }
}

export function typeName(t: Text, item: ShellItem) {
  if (item.kind === "directory") return t("File folder", "파일 폴더");
  const ext = extension(item.name);
  switch (ext) {
    case "exe": return t("Application", "응용 프로그램");
    case "dll": return t("Application extension", "응용 프로그램 확장");
    case "txt": return t("Text Document", "텍스트 문서");
    case "lnk": return t("Shortcut", "바로 가기");
    case "zip": return t("Compressed (zipped) Folder", "압축(zip) 폴더");
    case "jpg": case "jpeg": case "png": case "gif": case "bmp": case "webp":
      return ext.toUpperCase() + t(" Image", " 이미지");
    default: return (ext ? ext.toUpperCase() + " " : "") + t("File", "파일");
  }
}

export function formatSize(size: number | undefined, ko: boolean) {
  if (size === undefined) return "";
  if (size < 1024) return size + (ko ? "바이트" : size === 1 ? " byte" : " bytes");
  let n = size / 1024, unit = 0;
  while (n >= 1024 && unit < 5) { n /= 1024; ++unit; }
  return n.toFixed(n >= 100 ? 0 : n >= 10 ? 1 : 2) + (ko ? "" : " ") + ["KB","MB","GB","TB","PB","EB"][unit];
}

const dates = new Map<string, Intl.DateTimeFormat>();
export function formatDate(time: bigint | undefined, ko: boolean) {
  if (!time) return "";
  const date = new Date(Number(time / 10000n - 11644473600000n));
  if (!Number.isFinite(+date)) return "";
  const locale = ko ? "ko-KR" : "en-US";
  let formatter = dates.get(locale);
  if (!formatter) {
    formatter = new Intl.DateTimeFormat(locale, {hour:"numeric", minute:"2-digit", hour12:true});
    dates.set(locale, formatter);
  }
  const year = date.getFullYear(), month = date.getMonth() + 1, day = date.getDate();
  const prefix = ko ? [year,month,day].map(v => String(v).padStart(2,"0")).join("-")
    : [month,day,year].join("/");
  return prefix + " " + formatter.format(date);
}

/** Windows uses a single ampersand to mark an accelerator. */
export function caption(label: string) {
  return label.replace(/&&|&/g, match => match.length === 2 ? "&" : "");
}
