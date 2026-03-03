#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <wchar.h>
#include <wctype.h>
#include <errno.h>
#include <windows.h>

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

/* High-level write mode selected by [write].mode. */
typedef enum {
  MODE_APPEND = 0,
  MODE_OVERWRITE = 1
} WriteMode;

/* How existing content and clipboard content are joined in append mode. */
typedef enum {
  JOIN_SINGLE_NEWLINE = 0,
  JOIN_DOUBLE_NEWLINE = 1,
  JOIN_NONE = 2
} JoinWith;

typedef struct {
  WriteMode mode;
  int trim_existing;
  int trim_incoming;
  JoinWith join_with;
  int trim_content;
} AppConfig;

static int is_horizontal_space_byte(unsigned char ch) {
  return ch == ' ' || ch == '\t' || ch == '\v' || ch == '\f';
}

static int line_has_content_bytes(const char *start, const char *end) {
  const unsigned char *p = (const unsigned char *)start;
  const unsigned char *limit = (const unsigned char *)end;
  while (p < limit) {
    if (!is_horizontal_space_byte(*p)) {
      return 1;
    }
    p++;
  }
  return 0;
}

/*
 * Trim leading/trailing blank lines while keeping internal blank lines.
 * A "blank line" here means only horizontal spaces before line break.
 */
static void trim_surrounding_blank_lines_bytes(const char *text, size_t n,
                                                const char **out_start,
                                                size_t *out_len) {
  size_t first_content_start = (size_t)-1;
  size_t last_content_end = 0;
  size_t pos = 0;

  while (pos < n) {
    size_t line_start = pos;
    size_t line_end = pos;

    while (line_end < n && text[line_end] != '\r' && text[line_end] != '\n') {
      line_end++;
    }

    if (line_has_content_bytes(text + line_start, text + line_end)) {
      if (first_content_start == (size_t)-1) {
        first_content_start = line_start;
      }
      last_content_end = line_end;
    }

    pos = line_end;
    while (pos < n && (text[pos] == '\r' || text[pos] == '\n')) {
      pos++;
    }
  }

  if (first_content_start == (size_t)-1) {
    *out_start = text;
    *out_len = 0;
    return;
  }

  *out_start = text + first_content_start;
  *out_len = last_content_end - first_content_start;
}

/* Copy full input or trimmed slice into a fresh NUL-terminated buffer. */
static int copy_with_optional_trim(const char *input, size_t input_len,
                                   int should_trim, char **out_text,
                                   size_t *out_len) {
  const char *slice_start = input;
  size_t slice_len = input_len;
  char *buffer = NULL;

  *out_text = NULL;
  *out_len = 0;

  if (should_trim) {
    trim_surrounding_blank_lines_bytes(input, input_len, &slice_start, &slice_len);
  }

  buffer = (char *)malloc(slice_len + 1);
  if (buffer == NULL) {
    return 40;
  }

  if (slice_len > 0) {
    memcpy(buffer, slice_start, slice_len);
  }
  buffer[slice_len] = '\0';

  *out_text = buffer;
  *out_len = slice_len;
  return 0;
}

/* Read CF_UNICODETEXT from clipboard and return UTF-8 bytes. */
static int get_clipboard_utf8(char **out_text, size_t *out_len) {
  HANDLE handle = NULL;
  const wchar_t *wide_text = NULL;
  size_t wide_len = 0;
  int utf8_bytes = 0;
  char *utf8_text = NULL;

  *out_text = NULL;
  *out_len = 0;

  if (!OpenClipboard(NULL)) {
    return 1;
  }

  handle = GetClipboardData(CF_UNICODETEXT);
  if (handle == NULL) {
    CloseClipboard();
    return 2;
  }

  wide_text = (const wchar_t *)GlobalLock(handle);
  if (wide_text == NULL) {
    CloseClipboard();
    return 3;
  }

  wide_len = wcslen(wide_text);
  if (wide_len == 0) {
    utf8_text = (char *)malloc(1);
    if (utf8_text == NULL) {
      GlobalUnlock(handle);
      CloseClipboard();
      return 4;
    }
    utf8_text[0] = '\0';
    GlobalUnlock(handle);
    CloseClipboard();
    *out_text = utf8_text;
    *out_len = 0;
    return 0;
  }

  if (wide_len > (size_t)INT_MAX) {
    GlobalUnlock(handle);
    CloseClipboard();
    return 5;
  }

  utf8_bytes = WideCharToMultiByte(CP_UTF8, 0, wide_text, (int)wide_len,
                                   NULL, 0, NULL, NULL);
  if (utf8_bytes <= 0) {
    GlobalUnlock(handle);
    CloseClipboard();
    return 6;
  }

  utf8_text = (char *)malloc((size_t)utf8_bytes + 1);
  if (utf8_text == NULL) {
    GlobalUnlock(handle);
    CloseClipboard();
    return 7;
  }

  if (WideCharToMultiByte(CP_UTF8, 0, wide_text, (int)wide_len,
                          utf8_text, utf8_bytes, NULL, NULL) <= 0) {
    free(utf8_text);
    GlobalUnlock(handle);
    CloseClipboard();
    return 8;
  }
  utf8_text[utf8_bytes] = '\0';

  GlobalUnlock(handle);
  CloseClipboard();

  *out_len = (size_t)utf8_bytes;
  *out_text = utf8_text;
  return 0;
}

/* Read full file as bytes. Missing target file is treated as empty content. */
static int read_file_bytes(const wchar_t *path, char **out_text, size_t *out_len) {
  FILE *fp = NULL;
  DWORD attrs = 0;
  char *buffer = NULL;
  long file_size = 0;
  size_t read_count = 0;

  *out_text = NULL;
  *out_len = 0;

  attrs = GetFileAttributesW(path);
  if (attrs == INVALID_FILE_ATTRIBUTES) {
    DWORD last_error = GetLastError();
    if (last_error == ERROR_FILE_NOT_FOUND || last_error == ERROR_PATH_NOT_FOUND) {
      buffer = (char *)malloc(1);
      if (buffer == NULL) {
        return 20;
      }
      buffer[0] = '\0';
      *out_text = buffer;
      *out_len = 0;
      return 0;
    }
  }

  errno = 0;
  fp = _wfopen(path, L"rb");
  if (fp == NULL) {
    return 21;
  }

  if (fseek(fp, 0, SEEK_END) != 0) {
    fclose(fp);
    return 22;
  }

  file_size = ftell(fp);
  if (file_size < 0) {
    fclose(fp);
    return 23;
  }

  if (fseek(fp, 0, SEEK_SET) != 0) {
    fclose(fp);
    return 24;
  }

  buffer = (char *)malloc((size_t)file_size + 1);
  if (buffer == NULL) {
    fclose(fp);
    return 25;
  }

  if (file_size > 0) {
    read_count = fread(buffer, 1, (size_t)file_size, fp);
    if (read_count != (size_t)file_size) {
      free(buffer);
      fclose(fp);
      return 26;
    }
  }
  buffer[(size_t)file_size] = '\0';

  if (fclose(fp) != 0) {
    free(buffer);
    return 27;
  }

  *out_text = buffer;
  *out_len = (size_t)file_size;
  return 0;
}

/* Write raw bytes either by append ("ab") or overwrite ("wb"). */
static int write_bytes_to_file(const wchar_t *path, const char *data,
                               size_t len, int append_mode) {
  FILE *fp = _wfopen(path, append_mode ? L"ab" : L"wb");
  size_t written = 0;

  if (fp == NULL) {
    return 10;
  }

  if (len > 0) {
    written = fwrite(data, 1, len, fp);
    if (written != len) {
      fclose(fp);
      return 11;
    }
  }

  if (fclose(fp) != 0) {
    return 12;
  }

  return 0;
}

/* Defaults used when config file does not exist or fields are missing. */
static void set_default_config(AppConfig *config) {
  config->mode = MODE_APPEND;
  config->trim_existing = 0;
  config->trim_incoming = 0;
  config->join_with = JOIN_NONE;
  config->trim_content = 0;
}

static void trim_wide_in_place(wchar_t *text) {
  size_t len = wcslen(text);
  size_t start = 0;
  size_t end = len;

  while (start < len && iswspace(text[start])) {
    start++;
  }
  while (end > start && iswspace(text[end - 1])) {
    end--;
  }

  if (start > 0 && end > start) {
    memmove(text, text + start, (end - start) * sizeof(wchar_t));
  } else if (start > 0 && end == start) {
    text[0] = L'\0';
    return;
  }

  text[end - start] = L'\0';
}

static void strip_inline_ini_comment_in_place(wchar_t *text) {
  size_t i = 0;

  while (text[i] != L'\0') {
    if (text[i] == L';' || text[i] == L'#') {
      if (i == 0 || iswspace(text[i - 1])) {
        text[i] = L'\0';
        break;
      }
    }
    i++;
  }

  trim_wide_in_place(text);
}

static int parse_bool_value(const wchar_t *value, int *out_bool) {
  if (_wcsicmp(value, L"true") == 0 || _wcsicmp(value, L"1") == 0 ||
      _wcsicmp(value, L"yes") == 0 || _wcsicmp(value, L"on") == 0) {
    *out_bool = 1;
    return 0;
  }
  if (_wcsicmp(value, L"false") == 0 || _wcsicmp(value, L"0") == 0 ||
      _wcsicmp(value, L"no") == 0 || _wcsicmp(value, L"off") == 0) {
    *out_bool = 0;
    return 0;
  }
  return 1;
}

static int parse_join_with_value(const wchar_t *value, JoinWith *out_join_with) {
  if (_wcsicmp(value, L"none") == 0) {
    *out_join_with = JOIN_NONE;
    return 0;
  }
  if (_wcsicmp(value, L"single_newline") == 0) {
    *out_join_with = JOIN_SINGLE_NEWLINE;
    return 0;
  }
  if (_wcsicmp(value, L"double_newline") == 0) {
    *out_join_with = JOIN_DOUBLE_NEWLINE;
    return 0;
  }
  return 1;
}

static int read_ini_value(const wchar_t *path, const wchar_t *section,
                          const wchar_t *key, wchar_t *out_value,
                          size_t out_count, int *found) {
  static const wchar_t kMissingSentinel[] = L"__MISSING__";
  DWORD chars = 0;

  if (out_count == 0) {
    return 1;
  }

  chars = GetPrivateProfileStringW(section, key, kMissingSentinel, out_value,
                                   (DWORD)out_count, path);
  (void)chars;
  trim_wide_in_place(out_value);
  strip_inline_ini_comment_in_place(out_value);

  if (wcscmp(out_value, kMissingSentinel) == 0) {
    *found = 0;
    out_value[0] = L'\0';
    return 0;
  }

  *found = 1;
  return 0;
}

/* Parse cxpaste.ini and apply overrides on top of defaults. */
static int load_config(const wchar_t *path, AppConfig *config) {
  wchar_t value[128];
  int found = 0;
  int parsed_bool = 0;
  DWORD attrs = 0;
  DWORD last_error = 0;

  set_default_config(config);

  attrs = GetFileAttributesW(path);
  if (attrs == INVALID_FILE_ATTRIBUTES) {
    last_error = GetLastError();
    if (last_error == ERROR_FILE_NOT_FOUND || last_error == ERROR_PATH_NOT_FOUND) {
      return 0;
    }
    return 30;
  }

  if (read_ini_value(path, L"write", L"mode", value, ARRAY_SIZE(value), &found) !=
      0) {
    return 31;
  }
  if (found) {
    if (_wcsicmp(value, L"append") == 0) {
      config->mode = MODE_APPEND;
    } else if (_wcsicmp(value, L"overwrite") == 0) {
      config->mode = MODE_OVERWRITE;
    } else {
      return 32;
    }
  }

  if (read_ini_value(path, L"append", L"trim_existing", value, ARRAY_SIZE(value),
                     &found) != 0) {
    return 33;
  }
  if (found) {
    if (parse_bool_value(value, &parsed_bool) != 0) {
      return 34;
    }
    config->trim_existing = parsed_bool;
  }

  if (read_ini_value(path, L"append", L"trim_incoming", value, ARRAY_SIZE(value),
                     &found) != 0) {
    return 35;
  }
  if (found) {
    if (parse_bool_value(value, &parsed_bool) != 0) {
      return 36;
    }
    config->trim_incoming = parsed_bool;
  }

  if (read_ini_value(path, L"append", L"join_with", value, ARRAY_SIZE(value),
                     &found) != 0) {
    return 37;
  }
  if (found && parse_join_with_value(value, &config->join_with) != 0) {
    return 38;
  }

  if (read_ini_value(path, L"overwrite", L"trim_content", value,
                     ARRAY_SIZE(value), &found) != 0) {
    return 39;
  }
  if (found) {
    if (parse_bool_value(value, &parsed_bool) != 0) {
      return 41;
    }
    config->trim_content = parsed_bool;
  }

  return 0;
}

/* Build final append payload: existing + separator + incoming. */
static int build_append_content(const char *existing_text, size_t existing_len,
                                const char *incoming_text, size_t incoming_len,
                                JoinWith join_with, char **out_text,
                                size_t *out_len) {
  const char *separator = "";
  size_t separator_len = 0;
  size_t total_len = 0;
  char *buffer = NULL;
  size_t offset = 0;

  *out_text = NULL;
  *out_len = 0;

  if (existing_len > 0 && incoming_len > 0) {
    if (join_with == JOIN_SINGLE_NEWLINE) {
      separator = "\n";
      separator_len = 1;
    } else if (join_with == JOIN_DOUBLE_NEWLINE) {
      separator = "\n\n";
      separator_len = 2;
    }
  }

  total_len = existing_len + separator_len + incoming_len;
  buffer = (char *)malloc(total_len + 1);
  if (buffer == NULL) {
    return 42;
  }

  if (existing_len > 0) {
    memcpy(buffer + offset, existing_text, existing_len);
    offset += existing_len;
  }
  if (separator_len > 0) {
    memcpy(buffer + offset, separator, separator_len);
    offset += separator_len;
  }
  if (incoming_len > 0) {
    memcpy(buffer + offset, incoming_text, incoming_len);
    offset += incoming_len;
  }
  buffer[offset] = '\0';

  *out_text = buffer;
  *out_len = total_len;
  return 0;
}

static void print_usage(const wchar_t *program_name) {
  fwprintf(stderr, L"Usage: %ls <file_path>\n", program_name);
  fwprintf(stderr, L"       %ls -h | --help\n", program_name);
}

static void print_help(const wchar_t *program_name) {
  wprintf(L"Usage: %ls <file_path>\n", program_name);
  wprintf(L"       %ls -h | --help\n\n", program_name);
  wprintf(L"Config file: cxpaste.ini (optional, in current directory)\n");
  wprintf(L"Defaults when config is missing:\n");
  wprintf(L"  write.mode=append\n");
  wprintf(L"  append.join_with=none\n");
  wprintf(L"  append.trim_existing=false\n");
  wprintf(L"  append.trim_incoming=false\n");
  wprintf(L"  overwrite.trim_content=false\n");
}

int wmain(int argc, wchar_t *argv[]) {
  wchar_t config_path[MAX_PATH];
  DWORD full_path_len = 0;
  AppConfig config;
  char *clipboard_text = NULL;
  char *existing_text = NULL;
  char *trimmed_existing = NULL;
  char *trimmed_incoming = NULL;
  char *output_text = NULL;
  size_t clipboard_len = 0;
  size_t existing_len = 0;
  size_t trimmed_existing_len = 0;
  size_t trimmed_incoming_len = 0;
  size_t output_len = 0;
  int rc = 0;

  if (argc == 2 &&
      (wcscmp(argv[1], L"-h") == 0 || wcscmp(argv[1], L"--help") == 0)) {
    print_help(argv[0]);
    return 0;
  }

  if (argc != 2) {
    print_usage(argv[0]);
    return 64;
  }

  full_path_len = GetFullPathNameW(L"cxpaste.ini", ARRAY_SIZE(config_path),
                                   config_path, NULL);
  if (full_path_len == 0 || full_path_len >= ARRAY_SIZE(config_path)) {
    wcscpy(config_path, L"cxpaste.ini");
  }

  rc = load_config(config_path, &config);
  if (rc != 0) {
    fwprintf(stderr, L"Failed to parse config: %ls (error %d)\n", config_path,
             rc);
    return rc;
  }

  rc = get_clipboard_utf8(&clipboard_text, &clipboard_len);
  if (rc != 0) {
    fwprintf(stderr, L"Failed to read clipboard (error %d)\n", rc);
    return rc;
  }

  if (config.mode == MODE_OVERWRITE) {
    /* Overwrite mode: only process incoming clipboard text. */
    rc = copy_with_optional_trim(clipboard_text, clipboard_len, config.trim_content,
                                 &output_text, &output_len);
    if (rc != 0) {
      fwprintf(stderr, L"Failed to process clipboard content (error %d)\n", rc);
      free(clipboard_text);
      return rc;
    }

    rc = write_bytes_to_file(argv[1], output_text, output_len, 0);
  } else if (!config.trim_existing && config.join_with == JOIN_NONE) {
    /* Fast path append: no need to read existing file content. */
    rc = copy_with_optional_trim(clipboard_text, clipboard_len, config.trim_incoming,
                                 &output_text, &output_len);
    if (rc != 0) {
      fwprintf(stderr, L"Failed to process clipboard content (error %d)\n", rc);
      free(clipboard_text);
      return rc;
    }

    rc = write_bytes_to_file(argv[1], output_text, output_len, 1);
  } else {
    /* Full append path: read existing content, normalize both sides, then join. */
    rc = read_file_bytes(argv[1], &existing_text, &existing_len);
    if (rc != 0) {
      fwprintf(stderr, L"Failed to read file: %ls (error %d)\n", argv[1], rc);
      free(clipboard_text);
      return rc;
    }

    rc = copy_with_optional_trim(existing_text, existing_len, config.trim_existing,
                                 &trimmed_existing, &trimmed_existing_len);
    if (rc != 0) {
      fwprintf(stderr, L"Failed to process existing content (error %d)\n", rc);
      free(existing_text);
      free(clipboard_text);
      return rc;
    }

    rc = copy_with_optional_trim(clipboard_text, clipboard_len, config.trim_incoming,
                                 &trimmed_incoming, &trimmed_incoming_len);
    if (rc != 0) {
      fwprintf(stderr, L"Failed to process clipboard content (error %d)\n", rc);
      free(trimmed_existing);
      free(existing_text);
      free(clipboard_text);
      return rc;
    }

    rc = build_append_content(trimmed_existing, trimmed_existing_len,
                              trimmed_incoming, trimmed_incoming_len,
                              config.join_with, &output_text, &output_len);
    if (rc != 0) {
      fwprintf(stderr, L"Failed to build append content (error %d)\n", rc);
      free(trimmed_incoming);
      free(trimmed_existing);
      free(existing_text);
      free(clipboard_text);
      return rc;
    }

    rc = write_bytes_to_file(argv[1], output_text, output_len, 0);
  }

  free(output_text);
  free(trimmed_incoming);
  free(trimmed_existing);
  free(existing_text);
  free(clipboard_text);
  if (rc != 0) {
    fwprintf(stderr, L"Failed to write file: %ls (error %d)\n", argv[1], rc);
    return rc;
  }

  return 0;
}
