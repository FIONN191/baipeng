#include "../scripts/Engine.h"
#include <cassert>
#include <cmath>
#include <vector>
using Buffer = std::vector<uint8_t>;
constexpr int W = 641, H = 961;
static int at(int x, int y) { return 4 * (y * W + x); }
static void put(Buffer &a, int x, int y, int r, int g, int b) {
  int p = at(x, y);
  a[p] = r;
  a[p + 1] = g;
  a[p + 2] = b;
}

int main() {
  Buffer raw(4 * W * H, 255), matte(raw), guide(raw), plate(raw);
  float boxes[] = {274, 322, 286, 338, 354, 322, 366, 338, 300, 372, 340, 388};
  float regions[] = {0,    0,    .12f, .15f, .015f, 0,
                     .29f, .38f, .5f,  .55f, .01f,  1};
  float metrics[4] = {};
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      const bool subject = x >= 212 && x < 420 && y > 200 && y < 785;
      int g = (y >= 785 && y < 830 && x >= 250 && x < 460) ? 158 : 200;
      put(raw, x, y, g - 9, g, g + 12);
      put(matte, x, y, 0, 0, 0);
      put(guide, x, y, 246, 246, 246);
      if (subject) {
        put(raw, x, y, 38, 36, 37);
        put(guide, x, y, 27, 32, 43);
        put(matte, x, y, 255, 255, 255);
      }
      if (y < 92 && x < 48)
        put(raw, x, y, 38, 38, 38);
      if (x == 462 && y > 220 && y < 380)
        put(raw, x, y, 138, 154, 162);
      if (y == 199 && x >= 220 && x <= 360)
        put(raw, x, y, 84, 105, 117);
    }
  plate = guide;
  assert(bp_plate(plate.data(), W, H) > .5);
  auto render = [&](Buffer &image, Buffer &mask, int grade,
                    const uint8_t *from, int zones, const float *fix = nullptr,
                    int strokes = 0) {
    return bp_blend(image.data(), mask.data(), plate.data(), from, W, H, W, H,
                    0, grade, boxes, fix, strokes, regions, zones, metrics);
  };
  Buffer image = raw, mask = matte;
  assert(render(image, mask, true, guide.data(), 2) > 0);
  assert(metrics[0] > 0 && metrics[1] > 0 && metrics[2] == 0);
  assert(mask[at(12, 12) + 1] == 255 && image[at(12, 12)] > 215);
  assert(mask[at(245, 425) + 1] == 0 && image[at(245, 425)] < 75);
  assert(mask[at(310, 805) + 1] == 0 &&
         image[at(310, 805) + 1] + 23 < image[at(310, 865) + 1]);
  assert(image[at(461, 270) + 1] - image[at(462, 270) + 1] > 32);
  assert(std::abs(image[at(300, 199)] - image[at(300, 199) + 1]) < 6);
  assert(std::abs(image[at(451, 300)] - image[at(451, 300) + 2]) < 7);
  // The same thin strand must survive on either side of a protection boundary.
  Buffer mask2 = matte, other = raw;
  put(mask2, 462, 270, 255, 255, 255);
  assert(render(other, mask2, true, guide.data(), 0) > 0);
  assert(std::abs(image[at(462, 270) + 1] - other[at(462, 270) + 1]) <= 2);
  assert(mask2[at(12, 12) + 1] == 0 && other[at(12, 12)] < 90);
  mask2 = matte;
  other = raw;
  // A broad change in protection should not create a light ring. Compare
  // identical scene pixels on both sides, including a fine strand.
  Buffer expanded = matte, baseline = raw, shifted = raw;
  for (int y = 211; y < 449; ++y)
    for (int x = 420; x < 500; ++x)
      put(expanded, x, y, 255, 255, 255);
  Buffer original = matte;
  assert(render(baseline, original, 1, guide.data(), 0) > 0);
  assert(render(shifted, expanded, 1, guide.data(), 0) > 0);
  assert(baseline == shifted);

  // Auto selects the protected response on a bright sweep. Keep the
  // highlight gradient and avoid a clipped white plateau.
  Buffer bright = raw;
  for (int y = 0; y < H; ++y)
    for (int x = 470; x < W; ++x)
      put(bright, x, y, 225, 230, 236);
  for (int y = 0; y < H; ++y)
    for (int x = 0; x < 200; ++x)
      put(bright, x, y, 225, 230, 236);
  put(bright, 500, 500, 235, 240, 246);
  Buffer standard = bright, protectedShot = bright;
  for (int mode : {1, 2, 3}) {
    Buffer map = matte;
    Buffer &shot = mode == 1 ? bright : mode == 2 ? standard : protectedShot;
    assert(render(shot, map, mode, guide.data(), 0) > 0);
  }
  assert(bright == protectedShot);
  int test = at(501, 500) + 1;
  assert(bright[test] < standard[test]);
  assert(bright[test] < bright[test - 4] && bright[test - 4] < 255);

  float brushes[] = {.06f, .07f, .06f, .07f, .03f, 0,
                     .06f, .07f, .06f, .07f, .01f, 1};
  assert(render(other, mask2, false, guide.data(), 0, brushes, 2) > 0);
  assert(mask2[at(39, 67) + 1] == 0 && mask2[at(27, 67) + 1] == 255);
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++)
      if (matte[at(x, y)] == 255)
        for (int c = 0; c < 3; c++)
          assert(other[at(x, y) + c] == raw[at(x, y) + c]);
  Buffer empty(4 * W * H, 255);
  assert(render(other, mask2, true, empty.data(), 0) == -3);
  mask2 = matte;
  put(mask2, 280, 330, 0, 0, 0);
  assert(render(other, mask2, true, guide.data(), 0) == -2);
}
