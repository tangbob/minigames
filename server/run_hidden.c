// run_hidden.c - Native Windows GUI-subsystem launcher to replace run_hidden.vbs.
// Build: gcc -O2 -s -mwindows -municode -o server/run_hidden.exe server/run_hidden.c
//
// Usage:
//   run_hidden.exe [-nowait] [-cwd <dir>] "<command line>"
//   run_hidden.exe [-nowait] [-cwd <dir>] <program> [args...]
//
// Compiled as a Windows GUI subsystem executable (-mwindows) and launching children
// with CREATE_NO_WINDOW + SW_HIDE, so neither the wrapper nor child console tools
// (powershell/pwsh/python/node/cmd) ever flash a console or Windows Terminal window.

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <wchar.h>
#include <stdlib.h>

static int is_ws(wchar_t c) {
  return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n';
}

static const wchar_t *skip_ws(const wchar_t *p) {
  while (*p && is_ws(*p)) p++;
  return p;
}

static const wchar_t *skip_exe_name(const wchar_t *p) {
  p = skip_ws(p);
  if (*p == L'"') {
    p++;
    while (*p && *p != L'"') p++;
    if (*p == L'"') p++;
  } else {
    while (*p && !is_ws(*p)) p++;
  }
  return p;
}

static int match_flag(const wchar_t *p, const wchar_t *flag, const wchar_t **next_out) {
  size_t len = wcslen(flag);
  if (_wcsnicmp(p, flag, len) != 0) return 0;
  if (p[len] != L'\0' && !is_ws(p[len])) return 0;
  *next_out = p + len;
  return 1;
}

static wchar_t *read_token(const wchar_t *p, const wchar_t **next_out) {
  p = skip_ws(p);
  if (!*p) {
    *next_out = p;
    return NULL;
  }
  const wchar_t *start = p;
  const wchar_t *end = p;
  if (*p == L'"') {
    p++;
    start = p;
    while (*p && *p != L'"') p++;
    end = p;
    if (*p == L'"') p++;
  } else {
    while (*p && !is_ws(*p)) p++;
    end = p;
  }
  size_t len = (size_t)(end - start);
  wchar_t *tok = (wchar_t *)malloc((len + 1) * sizeof(wchar_t));
  if (!tok) return NULL;
  wmemcpy(tok, start, len);
  tok[len] = L'\0';
  *next_out = p;
  return tok;
}

static int is_existing_file(const wchar_t *path) {
  DWORD attr = GetFileAttributesW(path);
  return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static int should_strip_outer_quotes(const wchar_t *s, size_t len) {
  if (len < 2 || s[0] != L'"' || s[len - 1] != L'"') return 0;
  const wchar_t *close = wcschr(s + 1, L'"');
  if (!close) return 0;
  if (close == s + len - 1) {
    // Single quoted string: "python.exe -X utf8 script.py" -> strip outer quotes
    // unless it is itself a standalone existing executable path with no args.
    size_t inner_len = len - 2;
    wchar_t *inner = (wchar_t *)malloc((inner_len + 1) * sizeof(wchar_t));
    if (!inner) return 1;
    wmemcpy(inner, s + 1, inner_len);
    inner[inner_len] = L'\0';
    int standalone = is_existing_file(inner);
    free(inner);
    return !standalone;
  }
  // Multiple quotes inside: distinguish
  //   "C:\Program Files\node.exe" "D:\a b\script.js"   (keep)
  // from
  //   "powershell.exe -File "D:\a.ps1""                 (strip outer)
  size_t first_len = (size_t)(close - (s + 1));
  wchar_t *first = (wchar_t *)malloc((first_len + 1) * sizeof(wchar_t));
  if (!first) return 0;
  wmemcpy(first, s + 1, first_len);
  first[first_len] = L'\0';
  int first_is_file = is_existing_file(first);
  free(first);
  return !first_is_file;
}

static int starts_with_pwsh(const wchar_t *s) {
  if (_wcsnicmp(s, L"pwsh.exe", 8) != 0) return 0;
  return s[8] == L'\0' || is_ws(s[8]);
}

static wchar_t *maybe_expand_pwsh(wchar_t *cmd) {
  if (!starts_with_pwsh(cmd)) return cmd;
  wchar_t local_app[MAX_PATH];
  DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local_app, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return cmd;

  wchar_t alias[MAX_PATH + 64];
  swprintf(alias, MAX_PATH + 64, L"%ls\\Microsoft\\WindowsApps\\pwsh.exe", local_app);
  if (!is_existing_file(alias)) return cmd;

  size_t rest_len = wcslen(cmd + 8);
  size_t alias_len = wcslen(alias);
  size_t total = alias_len + 2 + rest_len + 1;
  wchar_t *out = (wchar_t *)malloc(total * sizeof(wchar_t));
  if (!out) return cmd;
  swprintf(out, total, L"\"%ls\"%ls", alias, cmd + 8);
  free(cmd);
  return out;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR lpCmdLine, int nShowCmd) {
  (void)hInst;
  (void)hPrev;
  (void)lpCmdLine;
  (void)nShowCmd;

  const wchar_t *p = skip_exe_name(GetCommandLineW());
  int nowait = 0;
  wchar_t *cwd = NULL;

  for (;;) {
    p = skip_ws(p);
    const wchar_t *next = NULL;
    if (match_flag(p, L"-nowait", &next) || match_flag(p, L"/nowait", &next)) {
      nowait = 1;
      p = next;
    } else if (match_flag(p, L"-cwd", &next) || match_flag(p, L"/cwd", &next)) {
      free(cwd);
      cwd = read_token(next, &p);
    } else if (match_flag(p, L"--", &next)) {
      p = next;
      break;
    } else {
      break;
    }
  }

  p = skip_ws(p);
  size_t len = wcslen(p);
  while (len > 0 && is_ws(p[len - 1])) len--;
  if (len == 0) {
    free(cwd);
    return 0;
  }

  int stripped = should_strip_outer_quotes(p, len);
  if (stripped) {
    p++;
    len -= 2;
  }

  wchar_t *cmd = (wchar_t *)malloc((len + 1) * sizeof(wchar_t));
  if (!cmd) {
    free(cwd);
    return 127;
  }
  if (stripped) {
    size_t out_i = 0;
    for (size_t i = 0; i < len; i++) {
      if (p[i] == L'\\' && i + 1 < len && p[i + 1] == L'"') {
        cmd[out_i++] = L'"';
        i++;
      } else {
        cmd[out_i++] = p[i];
      }
    }
    cmd[out_i] = L'\0';
  } else {
    wmemcpy(cmd, p, len);
    cmd[len] = L'\0';
  }

  cmd = maybe_expand_pwsh(cmd);

  STARTUPINFOW si;
  PROCESS_INFORMATION pi;
  ZeroMemory(&si, sizeof(si));
  ZeroMemory(&pi, sizeof(pi));
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;

  BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, cwd, &si, &pi);
  free(cmd);
  free(cwd);

  if (!ok) {
    return 127;
  }

  DWORD exit_code = 0;
  if (!nowait) {
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &exit_code);
  }

  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  return (int)exit_code;
}
