#ifndef HELIX_MEMORY_H
#define HELIX_MEMORY_H
#include <stdlib.h>
#define helix_malloc(sz) malloc(sz)
#define helix_calloc(n, sz) calloc((n), (sz))
#define helix_free(ptr) free(ptr)
#endif
