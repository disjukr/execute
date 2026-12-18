import type { ExecuteRegistry, RegistryKey } from "./registry";

export const locales = {
  ko_KR: [949, "euc-kr", 0x0412],
  ja_JP: [932, "shift_jis", 0x0411],
  zh_CN: [936, "gbk", 0x0804],
  zh_TW: [950, "big5", 0x0404],
} as const;
export type ExecuteLocale = keyof typeof locales;

const nls = "SYSTEM\\CurrentControlSet\\Control\\Nls\\";
const systemKey = (subkey: string): RegistryKey => ({
  hive: "HKEY_LOCAL_MACHINE", path: nls + subkey, view: 64,
});

async function readString(
  registry: ExecuteRegistry | undefined,
  key: RegistryKey, name: string, signal: AbortSignal,
) {
  if (!registry) return;
  try {
    if (!registry.readValueChecksKey && !await registry.hasKey(key, signal)) return;
    const value = await registry.readValue(key, name, signal);
    if (value?.type === 1 && value.bytes.length <= 32 && !(value.bytes.length & 1)) {
      return new TextDecoder("utf-16le").decode(value.bytes).replace(/\0+$/, "");
    }
  } catch {
    // An unavailable setting should not prevent an offline launch.
    signal.throwIfAborted();
  }
}

function language(value: string | undefined): number | undefined {
  if (!value || !/^(?:0000)?[\da-f]{4}$/i.test(value)) return;
  const id = parseInt(value, 16);
  // Ignore neutral, custom-default and pseudo-LCID selectors.
  return id >= 0x400 && (id & 0x3ff) !== 0 ? id : undefined;
}

export async function launchLocale(
  requested: ExecuteLocale | undefined,
  registry: ExecuteRegistry | undefined,
  signal: AbortSignal,
) {
  signal.throwIfAborted();
  if (requested) {
    const id = locales[requested][2];
    return {locale: requested, user: id, system: id, ui: id};
  }

  // The ANSI code page, non-Unicode system locale, user's regional format
  // and installed UI language can all differ on one Windows installation.
  const [page, system, user, ui] = await Promise.all([
    readString(registry, systemKey("CodePage"), "ACP", signal),
    readString(registry, systemKey("Language"), "Default", signal),
    readString(registry, {hive: "HKEY_CURRENT_USER", path: "Control Panel\\International", view: 64}, "Locale", signal),
    readString(registry, systemKey("Language"), "InstallLanguage", signal),
  ]);
  signal.throwIfAborted();
  const match = (Object.keys(locales) as ExecuteLocale[]).find(key => String(locales[key][0]) === page);
  // Preserve the original CP932 and en-US defaults for unconfigured launches.
  const systemId = language(system) ?? (match ? locales[match][2] : 0x0409);
  return {
    locale: match ?? "ja_JP",
    system: systemId,
    user: language(user) ?? systemId,
    ui: language(ui) ?? systemId,
  };
}
