import { windowsPath } from "./windows-path.ts";

// The NT loader prepends \??\ to drive paths. MaximumLength in a
// UNICODE_STRING includes the terminator and fits in a USHORT of bytes.
const maxStringUnits=0xffff>>>1;
const imageCapacity=maxStringUnits-4;

type ResourceProperties = readonly ({ readonly kind: number; readonly bytes: string } | null)[];

export interface ExecuteWindowsPackageData {
  /** Registered resource properties in native property ID order, starting at one. */
  readonly packageResources?: ResourceProperties;
  readonly applicationResources?: ResourceProperties;
  /** Concrete registered package identities, supplied by the workspace. */
  readonly packageFullName: string;
  readonly packageFamilyName: string;
  /** Publisher distinguished name from the package registration, if available. */
  readonly packagePublisher?: string;
  /** Globalization properties reported for the registered startup package. */
  readonly globalizationFlags?: number;
  /** Verified registered application identity, if unique for the executable. */
  readonly applicationUserModelId?: string;
  /** Exactly the absolute executable path the workspace verified for this package. */
  readonly executablePath: string;
  /** Registered installation directories in this application's package graph. */
  readonly packageDirectories?: readonly {
    readonly fullName: string;
    readonly path: string;
    readonly publisher?: string;
    /** PACKAGE_INFO properties and the package's position in the static graph. */
    readonly flags?: number;
    /** PackageOrigin reported by the registration provider. */
    readonly origin?: number;
    /** Package name aliases installed in the process graph at launch. */
    readonly nameAliases?: readonly string[];
    /** Packed 64-bit target OS version as sixteen hex digits, lossless across JSON. */
    readonly maxVersionTested?: string;
    /** Registered package status flags for the launch account. */
    readonly registrationStatus?: number;
    /** CheckIsMSIXPackage result from the launch registration provider. */
    readonly isMsix?: boolean;
  }[];
  /** WinRT in-process registrations verified for this executable and package graph. */
  readonly winrtCatalog?: Uint8Array;
  /** Package-private paths resolved by the target Windows account. */
  readonly localFolder?: string;
  readonly roamingFolder?: string;
  readonly temporaryFolder?: string;
}

export interface LaunchSpec {
  /** AMD64 launches automatically select the bundled Direct3D subset when WebGPU is available.
   * Set true to require WebGPU and report setup failures, or false to disable it for this launch. */
  d3d11Preview?: boolean;
  /** Absolute guest Windows path to the executable. */
  path: string;
  /** Arguments after argv[0]. */
  args?: readonly string[];
  /** Absolute guest Windows working directory, defaulting to the EXE directory. */
  cwd?: string;
  /** Optional trusted package metadata for this executable, not inherited by children. */
  packageData?: ExecuteWindowsPackageData;
}

// Win32 supplies one command-line string. Quote each argument using the CRT
// rules: escape a quote and double the preceding backslashes, and double
// trailing backslashes before the closing quote.
function quoteArgument(arg: string) {
  if (arg && !/[ \t"]/.test(arg)) return arg;
  return '"' + arg.replace(/(\\*)("|$)/g, (_, slashes, quote) =>
    slashes + slashes + (quote ? '\\"' : "")
  ) + '"';
}

export function packageDrivePath(input: string, limit = 260) {
  const path = windowsPath(input);
  if (path.toLowerCase() !== input.toLowerCase() || path.length >= limit ||
      path.slice(3).split("\\").some(part =>
        /[:*?"<>|\x00-\x1f]|[. ]$|^(?:con|prn|aux|nul|com[1-9¹²³]|lpt[1-9¹²³]|conin\$|conout\$)(?:[ .]|$)/i.test(part)))
    throw new Error("Invalid drive path in Windows package data.");
  return path;
}

const packageFullNamePattern = /^([A-Z0-9][A-Z0-9.-]{2,49})_\d+\.\d+\.\d+\.\d+_[A-Z0-9]+_[A-Z0-9.~-]*_([A-Z0-9]{13})$/i;

function packagePublisherName(name?: string) {
  if (name !== undefined && (typeof name !== "string" || name.length > 8192 || name.includes("\0")))
    throw new Error("Invalid Windows package publisher.");
  return name;
}

function resourceProperties(values?: ResourceProperties) {
  if (values === undefined) return undefined;
  if (!Array.isArray(values) || values.length !== 6) throw new Error("Invalid package resource table.");
  return Object.freeze(values.map(value => {
    if (value === null) return null;
    if (value.kind !== (value.kind >>> 0) || typeof value.bytes !== "string" ||
        value.bytes.length > 87380 || atob(value.bytes).length > 65535)
      throw new Error("Invalid package resource property.");
    return Object.freeze({kind:value.kind,bytes:value.bytes});
  }));
}

function preparePackageData(input: ExecuteWindowsPackageData, executablePath: string): ExecuteWindowsPackageData {
  const packageFullName = input.packageFullName;
  const packageFamilyName = input.packageFamilyName;
  const applicationUserModelId = input.applicationUserModelId;
  const match = packageFullNamePattern.exec(packageFullName);
  if (!match || (match[1] + "_" + match[2]).toLowerCase() !== packageFamilyName.toLowerCase())
    throw new Error("Mismatched registered Windows package identities.");
  if (packageDrivePath(input.executablePath, imageCapacity).toLowerCase() !== executablePath.toLowerCase())
    throw new Error("Windows package data belongs to a different executable.");
  if (applicationUserModelId !== undefined) {
    const [family, relative, extra] = applicationUserModelId.split("!");
    if (family.toLowerCase() !== packageFamilyName.toLowerCase() || extra !== undefined ||
        !relative || !/^[a-z0-9.]{1,64}$/i.test(relative))
      throw new Error("Invalid registered Windows application identity.");
  }
  const catalog = input.winrtCatalog;
  if (input.globalizationFlags !== undefined && input.globalizationFlags !== (input.globalizationFlags >>> 0))
    throw new Error("Invalid Windows package globalization flags.");
  if (catalog !== undefined && (!(catalog instanceof Uint8Array) ||
      catalog.length < 20 || catalog.length > 2 * 1024 * 1024 || catalog.length % 2))
    throw new Error("Invalid Windows package class catalog.");
  const seen = new Set<string>();
  const packageDirectories = input.packageDirectories?.map(entry => {
    const fullName = entry.fullName.toLowerCase();
    if (!packageFullNamePattern.test(entry.fullName) || seen.has(fullName))
      throw new Error("Invalid package graph identity.");
    seen.add(fullName);
    const path = packageDrivePath(entry.path);
    if (path.length === 3 ||
        (fullName === packageFullName.toLowerCase() &&
          !executablePath.toLowerCase().startsWith(path.toLowerCase() + "\\")))
      throw new Error("Invalid package installation directory.");
    if (entry.flags !== undefined && entry.flags !== (entry.flags >>> 0))
      throw new Error("Invalid package graph flags.");
    if (entry.origin !== undefined && (!Number.isInteger(entry.origin) || entry.origin < 0 || entry.origin > 6))
      throw new Error("Invalid package origin.");
    const aliases=entry.nameAliases;
    if (aliases !== undefined && (!Array.isArray(aliases) ||
      aliases.some(alias=>typeof alias!=="string" || !alias.length || alias.includes("\0"))))
      throw new Error("Invalid package name aliases.");
    if (entry.maxVersionTested !== undefined && !/^[0-9a-f]{16}$/i.test(entry.maxVersionTested))
      throw new Error("Invalid package target OS version.");
    if (entry.registrationStatus !== undefined && entry.registrationStatus !== (entry.registrationStatus >>> 0))
      throw new Error("Invalid registered package status.");
    if (entry.isMsix !== undefined && typeof entry.isMsix !== "boolean")
      throw new Error("Invalid registered package format.");
    return Object.freeze({ fullName: entry.fullName, path, publisher: packagePublisherName(entry.publisher),
      nameAliases: aliases && Object.freeze([...aliases]),
      flags: entry.flags, origin: entry.origin, maxVersionTested: entry.maxVersionTested,
      registrationStatus: entry.registrationStatus, isMsix: entry.isMsix });
  });
  return Object.freeze({
    packageFullName, packageFamilyName, applicationUserModelId, executablePath,
    packagePublisher: packagePublisherName(input.packagePublisher),
    globalizationFlags: input.globalizationFlags,
    packageDirectories: packageDirectories && Object.freeze(packageDirectories),
    winrtCatalog: catalog && new Uint8Array(catalog),
    packageResources: resourceProperties(input.packageResources),
    applicationResources: resourceProperties(input.applicationResources),
    localFolder: input.localFolder === undefined ? undefined : packageDrivePath(input.localFolder),
    temporaryFolder: input.temporaryFolder === undefined ? undefined : packageDrivePath(input.temporaryFolder),
    roamingFolder: input.roamingFolder === undefined ? undefined : packageDrivePath(input.roamingFolder),
  });
}

export function prepareLaunch({ path, args = [], cwd, packageData }: LaunchSpec) {
  path = windowsPath(path);
  if (path.length >= imageCapacity || path.includes('"') || path.length === 3)
    throw new Error("Invalid guest executable path.");
  if (cwd !== undefined) {
    cwd = windowsPath(cwd);
    if (!cwd.endsWith("\\")) cwd += "\\";
  }
  const directory = cwd ?? path.slice(0, path.lastIndexOf("\\") + 1);
  // Wine gives the current directory a fixed MAX_PATH buffer.
  if (directory.length >= 260)
    throw new Error("The guest working directory exceeds the Wine MAX_PATH limit.");
  if (args.some((arg) => arg.includes("\0")))
    throw new Error("Launch arguments cannot contain NUL.");
  const commandLine = [path, ...args].map(quoteArgument).join(" ");
  if (commandLine.length >= maxStringUnits)
    throw new Error("The Windows command line exceeds 32,766 UTF-16 code units before the terminator.");
  return {
    path, cwd, commandLine,
    packageData: packageData ? preparePackageData(packageData, path) : undefined,
  };
}
