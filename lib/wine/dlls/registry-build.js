export function guestDeleteTree(source) {
  return source
    // The broker does not let a descendant acquire more rights than its parent handle.
    .replace("RegOpenKeyExW( hkey, subkey, 0, KEY_READ, &hkey )",
      "RegOpenKeyExW( hkey, subkey, 0, DELETE | KEY_READ, &hkey )")
    .replace("    max_name = max( max_subkey, max_name ) + 1;",
      "    max_name = max( max_subkey, max_name );\n" +
      "    if (max_name >= 16384) { ret = ERROR_INVALID_DATA; goto cleanup; }\n    ++max_name;");
}
