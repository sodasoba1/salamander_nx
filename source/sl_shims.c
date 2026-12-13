/* sl_shims.c -- the libc / zlib imports of libgame.so that the runtime has no
 * shim for (found by tools/gen_imports.py). b_<symbol> is what the import
 * table binds to.
 *
 * Stubs, not implementations: the zlib calls below are not in miniz and the
 * engine is not known to make them; each logs once if it is ever reached.
 * isnan / isnanf are real. MIT.
 */
#include <stddef.h>

#include "util.h"

#define Z_STREAM_ERROR (-2)

static void once(const char *what) {
  static unsigned n;
  if (n++ < 8)
    debugPrintf("[shim] %s called: not implemented\n", what);
}

int b_isnan(double x) { return x != x; }
int b_isnanf(float x) { return x != x; }

int b_deflateParams(void *strm, int level, int strategy) {
  (void)strm, (void)level, (void)strategy;
  once("deflateParams");
  return Z_STREAM_ERROR;
}
int b_inflateCopy(void *dst, void *src) {
  (void)dst, (void)src;
  once("inflateCopy");
  return Z_STREAM_ERROR;
}
int b_inflateSync(void *strm) {
  (void)strm;
  once("inflateSync");
  return Z_STREAM_ERROR;
}
void *b_gzopen(const char *path, const char *mode) {
  (void)path, (void)mode;
  once("gzopen");
  return NULL;
}
int b_gzread(void *file, void *buf, unsigned len) {
  (void)file, (void)buf, (void)len;
  once("gzread");
  return -1;
}
int b_gzclose(void *file) {
  (void)file;
  once("gzclose");
  return Z_STREAM_ERROR;
}

/* getopt and its globals: a command-line parser; the game has no command line. */
char *b_optarg;
int b_optind = 1;
int b_getopt(int argc, char *const argv[], const char *optstring) {
  (void)argc, (void)argv, (void)optstring;
  once("getopt");
  return -1;
}
