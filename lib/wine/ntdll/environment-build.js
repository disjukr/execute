import {indexOf} from "../../build-tools.js";

// The native counted API takes SIZE_T character counts, which can exceed
// UNICODE_STRING.Length. Use the same Wine insertion, PEB lock, allocation and
// deletion paths with wider lengths. Keep the UNICODE_STRING ABI unchanged.
export function countedEnvironment(source) {
  const start=indexOf(source,"NTSTATUS WINAPI RtlSetEnvironmentVariable(");
  const body=indexOf(source,"    /* variable names can't contain",start);
  const end=indexOf(source,"\n}",body)+2;
  const set=source.slice(body,end)
    .replaceAll("name->Buffer","name")
    .replaceAll("name->Length","(name_len * sizeof(WCHAR))")
    .replaceAll("value->Buffer","value")
    .replaceAll("value->Length / sizeof(WCHAR)","value_len")
    .replaceAll("value->Length","(value_len * sizeof(WCHAR))");
  if (/name->|value->/.test(set)) throw Error("Unexpected Wine environment setter");
  const wideSet=`
NTSTATUS WINAPI RtlSetEnvironmentVar(WCHAR **penv, const WCHAR *name, SIZE_T name_len,
                                     const WCHAR *value, SIZE_T value_len)
{
    SSIZE_T varlen, len, old_size;
    LPWSTR p, env;
    NTSTATUS nts = STATUS_SUCCESS;
    if (!name || !name_len || (penv && !*penv)) return STATUS_INVALID_PARAMETER;
    if (name_len > MAXLONG || (value && value_len > MAXLONG)) return STATUS_NAME_TOO_LONG;
    len = name_len;
${set.replace("for (p = name + 1;", "for (p = (WCHAR *)name + 1;")}
`;
  // Unlike RtlQueryEnvironmentVariable_U, success always includes room
  // for the terminator and only the short-buffer count includes that NUL.
  const first=indexOf(source,"NTSTATUS WINAPI RtlQueryEnvironmentVariable(");
  const last=indexOf(source,"\n}",first)+2;
  const query=source.slice(first,last)
    .replace("if (!namelen) return nts;", "if (!namelen || namelen > MAXLONG) { if (return_length) *return_length = 0; return nts; }")
    .replace("if (len <= value_length)", "if (value && len < value_length)")
    .replace("            len++;", "            if (value && value_length) value[0] = 0;\n            len++;")
    .replace("    *return_length = len;", "    if (return_length) *return_length = len;");
  if (!query.includes("value[0] = 0;") || !query.includes("len < value_length"))
    throw Error("Unexpected Wine counted environment query");
  return source.slice(0,first)+query+source.slice(last)+"\n"+wideSet;
}
