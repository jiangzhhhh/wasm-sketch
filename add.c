#include <emscripten/emscripten.h>

typedef struct {
  float x;
  float y;
} v2;

__attribute__((noinline)) v2 v2_make(float x, float y) {
  v2 v;
  v.x = x;
  v.y = y;
  return v;
}

EMSCRIPTEN_KEEPALIVE v2 v2_add(float x1, float y1, float x2, float y2) {
  v2 a = v2_make(x1, y1);
  v2 b = v2_make(x2, y2);
  return v2_make(a.x + b.x, a.y + b.y);
}