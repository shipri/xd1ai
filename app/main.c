/* luamind.exe — a portable chat with the ai from the original .lua files.
   The files 121.lua, buba.lua and viewer.lua are used UNMODIFIED:
   - 121.lua is executed as-is in a real embedded lua 5.4 interpreter;
     its main(input, isTrainOn) is called and its send_text() callback
     captured, exactly the interface the original platform used.
   - buba.lua is loaded by 121.lua itself, through its own io.open call on
     data/icons/JpgConverter/buba.ico (a byte copy is placed there).
   - viewer.lua is executed alongside the others.
   If copies of the .lua files sit next to the exe, those are used instead
   of the embedded originals. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <errno.h>
#endif
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

extern const unsigned char emb_121[];
extern const unsigned int emb_121_len;
extern const unsigned char emb_buba[];
extern const unsigned int emb_buba_len;
extern const unsigned char emb_viewer[];
extern const unsigned int emb_viewer_len;
extern const uint16_t cp1251_uni[128];

#define BRAIN_REL "data/icons/JpgConverter/buba.ico"
#define MAX_SEEDS 8

/* ---------------- console io (utf-8 in/out) ---------------- */
static void out(const char *s) {
#ifdef _WIN32
  HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD mode = 0;
  if (GetConsoleMode(h, &mode)) {
    int wn = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (wn > 0) {
      wchar_t *w = (wchar_t *)malloc((size_t)wn * sizeof(wchar_t));
      if (w) {
        MultiByteToWideChar(CP_UTF8, 0, s, -1, w, wn);
        DWORD wr = 0;
        WriteConsoleW(h, w, (DWORD)(wn - 1), &wr, NULL);
        free(w);
      }
    }
  } else {
    fputs(s, stdout);
  }
#else
  fputs(s, stdout);
#endif
  fflush(stdout);
}

static void strip_eol(char *s) {
  size_t n = strlen(s);
  while (n && (s[n - 1] == '\n' || s[n - 1] == '\r')) s[--n] = 0;
}

static int read_line(char *buf, int cap) {
#ifdef _WIN32
  HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
  DWORD mode = 0;
  if (GetConsoleMode(h, &mode)) {
    static wchar_t wbuf[65536];
    DWORD nread = 0;
    if (!ReadConsoleW(h, wbuf, 65535, &nread, NULL)) return 0;
    if (nread == 0) return 0;
    while (nread && (wbuf[nread - 1] == L'\n' || wbuf[nread - 1] == L'\r')) nread--;
    wbuf[nread] = 0;
    if (!WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, buf, cap, NULL, NULL)) buf[0] = 0;
    return 1;
  }
#endif
  if (!fgets(buf, cap, stdin)) return 0;
  strip_eol(buf);
  return 1;
}

/* ---------------- paths ---------------- */
static char g_workdir[1024];

static void utf16_dir_to_utf8(char *dst, size_t cap, const wchar_t *wsrc) {
#ifdef _WIN32
  WideCharToMultiByte(CP_UTF8, 0, wsrc, -1, dst, (int)cap, NULL, NULL);
#else
  (void)wsrc;
  if (cap) dst[0] = 0;
#endif
}

static int ensure_dir(const char *path) {
#ifdef _WIN32
  return CreateDirectoryA(path, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
#else
  return mkdir(path, 0755) == 0 || errno == EEXIST;
#endif
}

static void ensure_dirs_to(const char *file) {
  char tmp[1024];
  snprintf(tmp, sizeof tmp, "%s", file);
  for (char *p = tmp + 1; *p; p++) {
    if (*p == '/' || *p == '\\') {
      char c = *p; *p = 0;
      ensure_dir(tmp);
      *p = c;
    }
  }
}

static int file_exists(const char *path) {
  FILE *f = fopen(path, "rb");
  if (f) { fclose(f); return 1; }
  return 0;
}

static void find_workdir(void) {
#ifdef _WIN32
  wchar_t w[MAX_PATH];
  GetModuleFileNameW(NULL, w, MAX_PATH);
  wchar_t *slash = wcsrchr(w, L'\\');
  if (slash) *slash = 0;
  utf16_dir_to_utf8(g_workdir, sizeof g_workdir, w);
#else
  ssize_t n = readlink("/proc/self/exe", g_workdir, sizeof g_workdir - 1);
  if (n > 0) {
    g_workdir[n] = 0;
    char *slash = strrchr(g_workdir, '/');
    if (slash) *slash = 0;
  } else {
    snprintf(g_workdir, sizeof g_workdir, ".");
  }
#endif
  /* work dir must be writable; fall back to the temp dir */
  {
    char probe[1200];
    snprintf(probe, sizeof probe, "%s/.luamind-probe", g_workdir);
    FILE *f = fopen(probe, "wb");
    if (f) {
      fclose(f);
      remove(probe);
    } else {
#ifdef _WIN32
      wchar_t wt[MAX_PATH];
      GetTempPathW(MAX_PATH, wt);
      char t[512];
      utf16_dir_to_utf8(t, sizeof t, wt);
      size_t n2 = strlen(t);
      while (n2 && (t[n2 - 1] == '\\' || t[n2 - 1] == '/')) t[--n2] = 0;
      snprintf(g_workdir, sizeof g_workdir, "%s\\lua-mind", t);
#else
      snprintf(g_workdir, sizeof g_workdir, "/tmp/luamind");
#endif
      ensure_dir(g_workdir);
    }
  }
#ifdef _WIN32
  SetCurrentDirectoryA(g_workdir);
#else
  chdir(g_workdir);
#endif
}

/* ---------------- brain file (what 121.lua's io.open reads) ---------------- */
static const unsigned char *buba_source(size_t *len) {
  FILE *f = fopen("buba.lua", "rb");
  if (f) {
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *data = (unsigned char *)malloc((size_t)n);
    if (data && fread(data, 1, (size_t)n, f) == (size_t)n) {
      fclose(f);
      *len = (size_t)n;
      return data;
    }
    fclose(f);
    free(data);
  }
  *len = emb_buba_len;
  return emb_buba;
}

static void ensure_brain_file(void) {
  if (file_exists(BRAIN_REL)) return;
  size_t n;
  const unsigned char *src = buba_source(&n);
  ensure_dirs_to(BRAIN_REL);
  FILE *f = fopen(BRAIN_REL, "wb");
  if (f) {
    fwrite(src, 1, n, f);
    fclose(f);
  }
  if (src != emb_buba) free((void *)src);
}

static void reset_brain_file(void) {
  remove(BRAIN_REL);
  ensure_brain_file();
}

/* ---------------- sources (disk copies win over embedded originals) ---------------- */
static const unsigned char *get_source(const char *name, const unsigned char *emb,
                                      unsigned int emb_len, size_t *len) {
  FILE *f = fopen(name, "rb");
  if (f) {
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *data = (unsigned char *)malloc((size_t)n);
    if (data && fread(data, 1, (size_t)n, f) == (size_t)n) {
      fclose(f);
      *len = (size_t)n;
      return data;
    }
    fclose(f);
    free(data);
  }
  *len = emb_len;
  return emb;
}

/* ---------------- brain byte bridges (the memory stores russian as cp1251) ---------------- */
static int uni_to_cp1251(unsigned int cp) {
  for (int i = 0; i < 128; i++)
    if (cp1251_uni[i] == cp) return 128 + i;
  return -1;
}

static unsigned char *encode_brain(const char *utf8, size_t *out_len) {
  size_t n = strlen(utf8), cap = n * 4 + 4;
  unsigned char *outb = (unsigned char *)malloc(cap);
  size_t o = 0;
  for (size_t i = 0; i < n;) {
    unsigned char c = (unsigned char)utf8[i];
    unsigned int cp = c;
    int len = 1;
    if (c >= 0xc2 && c <= 0xdf && i + 1 < n) { cp = ((c & 0x1f) << 6) | (utf8[i + 1] & 0x3f); len = 2; }
    else if (c >= 0xe0 && c <= 0xef && i + 2 < n) {
      cp = ((c & 0x0f) << 12) | ((utf8[i + 1] & 0x3f) << 6) | (utf8[i + 2] & 0x3f); len = 3;
    } else if (c >= 0xf0 && c <= 0xf4 && i + 3 < n) {
      cp = ((c & 0x07) << 18) | ((utf8[i + 1] & 0x3f) << 12) | ((utf8[i + 2] & 0x3f) << 6) | (utf8[i + 3] & 0x3f);
      len = 4;
    }
    if (len == 1) {
      outb[o++] = c;
    } else {
      int b = uni_to_cp1251(cp);
      if (b >= 0) {
        outb[o++] = (unsigned char)b;
      } else {
        for (int j = 0; j < len; j++) outb[o++] = (unsigned char)utf8[i + j];
      }
    }
    i += (size_t)len;
  }
  *out_len = o;
  return outb;
}

static void utf8_push_cp(char *dst, size_t *o, unsigned int cp) {
  if (cp < 0x80) dst[(*o)++] = (char)cp;
  else if (cp < 0x800) {
    dst[(*o)++] = (char)(0xc0 | (cp >> 6));
    dst[(*o)++] = (char)(0x80 | (cp & 0x3f));
  } else {
    dst[(*o)++] = (char)(0xe0 | (cp >> 12));
    dst[(*o)++] = (char)(0x80 | ((cp >> 6) & 0x3f));
    dst[(*o)++] = (char)(0x80 | (cp & 0x3f));
  }
}

/* brain bytes -> readable utf-8: valid utf-8 passes through, the rest is cp1251 */
static char *decode_brain(const unsigned char *b, size_t n) {
  char *dst = (char *)malloc(n * 3 + 4);
  size_t o = 0, i = 0;
  while (i < n) {
    unsigned char c = b[i];
    if (c < 0x80) { dst[o++] = (char)c; i++; continue; }
    int len = 0;
    if (c >= 0xc2 && c <= 0xdf) len = 2;
    else if (c >= 0xe0 && c <= 0xef) len = 3;
    else if (c >= 0xf0 && c <= 0xf4) len = 4;
    int ok = 0;
    if (len && i + (size_t)len <= n) {
      ok = 1;
      for (int j = 1; j < len; j++)
        if ((b[i + j] & 0xc0) != 0x80) { ok = 0; break; }
    }
    if (ok) {
      for (int j = 0; j < len; j++) dst[o++] = (char)b[i + j];
      i += (size_t)len;
    } else {
      utf8_push_cp(dst, &o, cp1251_uni[c - 0x80]);
      i++;
    }
  }
  dst[o] = 0;
  return dst;
}

/* ---------------- lua host ---------------- */
static lua_State *L = NULL;
static char *g_reply = NULL;
static size_t g_reply_len = 0;

static int l_send_text(lua_State *LL) {
  size_t n = 0;
  const char *s = luaL_checklstring(LL, 1, &n);
  free(g_reply);
  g_reply = (char *)malloc(n + 1);
  if (g_reply) {
    memcpy(g_reply, s, n);
    g_reply[n] = 0;
    g_reply_len = n;
  } else {
    g_reply_len = 0;
  }
  return 0;
}

static int boot_lua(void) {
  if (L) { lua_close(L); L = NULL; }
  L = luaL_newstate();
  if (!L) return 0;
  luaL_openlibs(L);
  lua_register(L, "send_text", l_send_text);

  lua_getglobal(L, "math");
  lua_getfield(L, -1, "randomseed");
  lua_pushinteger(L, (lua_Integer)time(NULL) ^ (lua_Integer)clock());
  lua_call(L, 1, 0);
  lua_pop(L, 1);

  size_t l1 = 0, l2 = 0;
  const unsigned char *s1 = get_source("121.lua", emb_121, emb_121_len, &l1);
  const unsigned char *s2 = get_source("viewer.lua", emb_viewer, emb_viewer_len, &l2);

  if (luaL_loadbuffer(L, (const char *)s1, l1, "121.lua") || lua_pcall(L, 0, 0, 0)) {
    out("error loading 121.lua: ");
    out(lua_tostring(L, -1));
    out("\n");
    return 0;
  }
  if (luaL_loadbuffer(L, (const char *)s2, l2, "viewer.lua") == LUA_OK) lua_pcall(L, 0, 0, 0);
  if (s1 != emb_121) free((void *)s1);
  if (s2 != emb_viewer) free((void *)s2);
  return 1;
}

static void log_line(const char *who, const char *text) {
  FILE *f = fopen("chat-log.txt", "a");
  if (!f) return;
  fprintf(f, "%s: %s\n", who, text);
  fclose(f);
}

static void ask(const char *text, int learn) {
  size_t blen = 0;
  unsigned char *brain = encode_brain(text, &blen);
  if (!brain || blen == 0) {
    free(brain);
    return;
  }

  /* the same seed search the website uses: whole message first, then
     progressively trimmed tails; longest continuation wins */
  size_t seed_len = blen;
  unsigned char *best = NULL;
  size_t best_len = 0;
  int first = 1;

  for (int cut = 0; cut < MAX_SEEDS; cut++) {
    size_t cand_len = seed_len - (size_t)cut;
    if (cand_len < 3) break;
    free(g_reply);
    g_reply = NULL;
    g_reply_len = 0;

    lua_getglobal(L, "main");
    lua_pushlstring(L, (const char *)brain, cand_len);
    lua_pushboolean(L, learn && first);
    first = 0;
    if (lua_pcall(L, 2, 0, 0) != LUA_OK) {
      out("error: ");
      out(lua_tostring(L, -1));
      out("\n");
      lua_pop(L, 1);
      break;
    }
    if (!g_reply) continue;

    const unsigned char *cont = (const unsigned char *)g_reply;
    size_t cont_len = g_reply_len;
    if (cont_len >= cand_len && memcmp(cont, brain, cand_len) == 0) {
      cont += cand_len;
      cont_len -= cand_len;
    }
    if (cont_len > best_len) {
      free(best);
      best = (unsigned char *)malloc(cont_len + 1);
      if (best) {
        memcpy(best, cont, cont_len);
        best[cont_len] = 0;
        best_len = cont_len;
      }
    }
    if (best_len >= 24) break;
    if (seed_len - (size_t)cut <= 3) break;
  }

  if (best && best_len >= 640) {
    best_len = 640;
    while (best_len && best[best_len - 1] != ' ' && best[best_len - 1] != '\n' &&
           best[best_len - 1] != '.' && best[best_len - 1] != ',' && best[best_len - 1] != '!')
      best_len--;
    best[best_len] = 0;
  }

  /* trim blank edges */
  size_t st = 0;
  while (best && st < best_len && (best[st] == '\n' || best[st] == '\r' || best[st] == ' ')) st++;
  size_t en = best_len;
  while (en > st && (best[en - 1] == '\n' || best[en - 1] == '\r')) en--;

  if (best && en > st) {
    unsigned char *slice = (unsigned char *)malloc(en - st + 1);
    memcpy(slice, best + st, en - st);
    slice[en - st] = 0;
    char *disp = decode_brain(slice, en - st);
    out("mind: ");
    out(disp);
    out("\n");
    log_line("mind", disp);
    free(disp);
    free(slice);
  } else {
    out("mind: ");
    out(text);
    out("\n");
    log_line("mind", text);
  }
  free(best);
  free(brain);
}

/* ---------------- repl ---------------- */
static void banner(void) {
  out("lua mind - the ai from 121.lua + buba.lua + viewer.lua, unmodified, running in real lua\n");
  out("type a message. commands: /help /learn /reset /exit\n\n");
}

int main(void) {
#ifdef _WIN32
  SetConsoleTitleW(L"lua mind");
#endif
  find_workdir();
  ensure_brain_file();
  if (!boot_lua()) {
    out("could not load the lua files.\n");
    return 1;
  }
  banner();

  int learn = 1;
  char buf[65536];
  for (;;) {
    out("you: ");
    if (!read_line(buf, sizeof buf)) break;
    if (!buf[0]) continue;

    if (buf[0] == '/') {
      if (!strcmp(buf, "/exit") || !strcmp(buf, "/quit")) break;
      if (!strcmp(buf, "/help")) {
        out("/learn - teach it from your messages (on/off)\n");
        out("/reset - bring back the original buba.lua brain\n");
        out("/exit  - leave\n");
        out("temperature is 1.5, set inside 121.lua. the conversation is saved to chat-log.txt\n");
      } else if (!strcmp(buf, "/learn")) {
        learn = !learn;
        out(learn ? "learning: on\n" : "learning: off\n");
      } else if (!strcmp(buf, "/reset")) {
        reset_brain_file();
        boot_lua();
        out("memory reset. the original buba.lua brain is back.\n");
      } else {
        out("unknown command. /help\n");
      }
      continue;
    }

    log_line("you", buf);
    ask(buf, learn);
  }
  out("\n");
  return 0;
}
