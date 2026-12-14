export interface RegisteredSource {
  packageFullName: string;
  publisher: string;
  packageRoot: string;
  priority: number;
  manifestText: string;
  readable: string[];
}
export function stageRegisteredClasses(ownerId: string, executablePath: string, sources: RegisteredSource[], probe?: (path: string) => Promise<boolean>):
  Promise<{ readonly bytes: Uint8Array }>;
