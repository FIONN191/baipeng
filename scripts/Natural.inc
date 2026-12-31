// The developed RAW supplies the entire scene. Use the unique per-shot plate
// for broad light and locally repairing equipment. No contour from a generated
// subject is copied.
static F lowfreq(F a, int W, int H, int r) {
  F b(W * H);
  for (int pass = 0; pass < 3; pass++) {
    for (int y = 0; y < H; y++) {
      int o = y * W;
      double s = 0;
      for (int i = 0; i < min(r, W); i++)
        s += a[o + i];
      for (int x = 0; x < W; x++) {
        if (x + r < W)
          s += a[o + x + r];
        if (x > r)
          s -= a[o + x - r - 1];
        b[o + x] = s / (min(x + r, W - 1) - max(0, x - r) + 1);
      }
    }
    for (int x = 0; x < W; x++) {
      double s = 0;
      for (int i = 0; i < min(r, H); i++)
        s += b[i * W + x];
      for (int y = 0; y < H; y++) {
        if (y + r < H)
          s += b[(y + r) * W + x];
        if (y > r)
          s -= b[(y - r - 1) * W + x];
        a[y * W + x] = s / (min(y + r, H - 1) - max(0, y - r) + 1);
      }
    }
  }
  return a;
}
inline float rise(float a, float b, float v) { return sm((v - a) / (b - a)); }
inline float mixf(float a, float b, float amt) { return a + (b - a) * amt; }

// Only these user/agent-marked areas may be replaced. The rest is graded
// continuously, including spaces between hair, glass, and narrow chair legs.
static float repairAmount(float u, float v, const float *regions, int count) {
  float k = 0.f;
  for (int i = 0; i < count; i++) {
    const float *r = regions + i * 6;
    float feather = r[4];
    float dx = max({0.f, r[0] - u, u - r[2]}),
          dy = max({0.f, r[1] - v, v - r[3]});
    if (r[5] > 0) {
      float a = (r[2] - r[0]) * .5f, b = (r[3] - r[1]) * .5f;
      float x = (u - r[0] - a) / a, y = (v - r[1] - b) / b;
      k = max(k, rise(1.f + feather / min(a, b), 1.f, hypotf(x, y)));
    } else {
      k = max(k, rise(feather, 0, dx) * rise(feather, 0, dy));
    }
  }
  return k;
}
struct Field {
  float g, r, b, dest, fix, mask, dust, fine, allow;
};
static Field lerpF(Field a, Field b, float u) {
  return {mixf(a.g, b.g, u),        mixf(a.r, b.r, u),
          mixf(a.b, b.b, u),        mixf(a.dest, b.dest, u),
          mixf(a.fix, b.fix, u),    mixf(a.mask, b.mask, u),
          mixf(a.dust, b.dust, u),  mixf(a.fine, b.fine, u),
          mixf(a.allow, b.allow, u)};
}

// Correct a narrow cyan fringe only where a near-neutral bright sweep meets
// dark strands. Keep luminance, spatial detail and saturated accessories.
static void defringe(uint8_t *rgb, int w, int h, float cx, float cy,
                     float invSpacing) {
  if (invSpacing <= 0)
    return;
  const int d = clamp(int(roundf(max(w, h) / 900.f)), 2, 10);
  const int extent = int(4.f / invSpacing);
  for (int y = max(d, int(cy) - extent); y < min(h - d, int(cy) + extent); ++y)
    for (int x = max(d, int(cx) - extent); x < min(w - d, int(cx) + extent);
         ++x) {
      auto *p = rgb + (y * w + x) * 4;
      if (p[1] <= p[0] + 1)
        continue;
      float dist = (sq(x - cx) + sq(y - cy)) * sq(invSpacing);
      float weight = rise(.65f, 1.35f, dist) * rise(16, 8, dist);
      float r = p[0], g = p[1], b = p[2];
      weight *= rise(1, 12, g - r) * rise(60, 29, fabs(b - g)) *
                rise(94, 46, max(g, b) - r);
      if (weight <= 0)
        continue;
      int light = 0, dark = 255;
      for (int yy : {-d, 0, d})
        for (int xx : {-d, 0, d}) {
          const auto *q = p + 4 * (yy * w + xx);
          int lo = min({q[0], q[1], q[2]}), hi = max({q[0], q[1], q[2]});
          if (hi - lo < 23)
            light = max(light, lo);
          dark = min(dark, hi);
        }
      weight *= .92f * rise(202, 226, light) * rise(184, 132, dark);
      const float luma = .213f * r + .715f * g + .072f * b;
      for (int i = 0; i < 3; i++)
        p[i] = uint8_t(mixf(p[i], luma, weight) + .5f);
    }
}

static int naturalLight(uint8_t *rgb, uint8_t *mask,
                        const vector<uint8_t> &alpha, const uint8_t *plate,
                        int w, int h, bool automatic, int gradeSubject,
                        const float *boxes, const float *regions, int count,
                        float *stats) {
  // Measure the lighting on a coarse grid, then upsample only the correction.
  // Scale the smoothing radius with the camera's display-oriented dimensions.
  int D = clamp(int(roundf(max(w, h) / 420.f)), 2, 64);
  int W = (w + D - 1) / D, H = (h + D - 1) / D, N = W * H;
  F R(N), G(N), B(N), M(N), P(N), K(N), good(N), pool, roff, boff;

  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      int j = y * W + x, sz = 0;
      for (int yy = y * D; yy < min(h, y * D + D); yy += 2)
        for (int xx = x * D; xx < min(w, x * D + D); xx += 2) {
          int i = (yy * w + xx) * 4;
          R[j] += rgb[i];
          G[j] += rgb[i + 1];
          B[j] += rgb[i + 2];
          M[j] += alpha[i / 4];
          K[j] += mask[i + 1];
          P[j] += plate[i + 1];
          sz++;
        }
      R[j] /= sz;
      G[j] /= sz;
      B[j] /= sz;
      M[j] /= sz * 255.f;
      P[j] /= sz;
      float u = (x + .5f) / W, v = (y + .5f) / H;
      const bool painted = K[j] > 0;
      K[j] = repairAmount(u, v, regions, count);
      if (!painted && M[j] < .075 && K[j] < .05 && G[j] > 130 &&
          fabs(G[j] - R[j]) < 30 && fabs(B[j] - G[j]) < 39 &&
          R[j] < G[j] + 12) {
        pool.push_back(G[j]);
        roff.push_back(G[j] - R[j]);
        boff.push_back(B[j] - G[j]);
        good[j] = 1;
      }
    }
  if (pool.size() < size_t(max(12, N / 500)))
    return -4;
  float av = med(pool, .56), dr = med(roff), db = med(boff);
  // Avoid applying a cool, underlit studio's skin correction to an already
  // neutral or bright shoot. The grade is driven by this frame's sweep.
  float lift = rise(245, 220, av);
  float warmth = rise(1, 16, dr + db);
  // Measure the sweep once per frame. Do not derive local exposure from
  // distance to the matte, even at translucent edges.
  const float blend = gradeSubject == 1 ? rise(207, 216, av) : float(gradeSubject == 3);
  const float adjust = blend * rise(199, 231, av);
  const bool protect = blend > 0.f;
  auto shoulder = [](float t) {
    return t < 220.f ? t : 220.f + 35.f * (1.f - expf(-(t - 220.f) / 35.f));
  };
  size_t cleaned = 0, protectedSamples = 0, clipped = 0, edgeDark = 0;
  auto softM = lowfreq(M, W, H, 5), broad = lowfreq(M, W, H, 16),
       pl = lowfreq(P, W, H, 15);
  F wr(N), wg(N), wb(N);
  for (int j = 0; j < N; j++) {
    good[j] *= rise(.12, 0, softM[j]) * rise(av - 66, av - 29, G[j]);
    wr[j] = good[j] * (G[j] - R[j]);
    wg[j] = good[j] * G[j];
    wb[j] = good[j] * (B[j] - G[j]);
  }
  auto smooth = [&](const F &a) { return lowfreq(a, W, H, 23); };
  auto wt = smooth(good), rg = smooth(wr), gg = smooth(wg), bg = smooth(wb);
  auto wt2 = lowfreq(good, W, H, 54), gg2 = lowfreq(wg, W, H, 54);
  F structure(N);
  for (int j = 0; j < N; j++) {
    structure[j] = max(M[j], max(rise(av - 19, av - 48, G[j]),
                                 rise(28, 45, fabs(B[j] - G[j]))));
  }
  auto safety = lowfreq(structure, W, H, 3);
  auto tiny = lowfreq(G, W, H, 2);
  vector<Field> lf(N);
  for (int j = 0; j < N; j++) {
    float x = (j % W + .5f) / W, y = (j / W + .5f) / H;
    float e = wt[j], prior = (gg2[j] + .04f * av) / (wt2[j] + .04f);
    float g = (gg[j] + .055f * prior) / (e + .055f);
    float a = (rg[j] + .068f * dr) / (e + .068f),
          b = (bg[j] + .068f * db) / (e + .068f);
    float floor = rise(.57f, .97f, y), edge = sq(2 * x - 1);
    float goal = 241.9f + .53f * (g - av) + .24f * (pl[j] - 246.f) -
                 3.2f * edge - 2.4f * floor;
    if (gradeSubject) {
      float sweep = g + 20.f - 11.f * adjust +
          (19.f - 10.f * adjust + 7.f * rise(.53f, .96f, x)) *
          rise(-3, 12, a) * rise(1, 12, b) * rise(67, 38, a + b) * rise(52, 178, g);
      goal = clamp(.90f * shoulder(sweep) + .10f * goal, 170.f, 251.f);
    } else {
      goal = clamp(goal, 221.f, 251.f);
    }
    float cleanup = rise(.56, .16, broad[j]) * rise(.20f, .01f, softM[j]);
    lf[j] = {g,       a,       b,
             goal,    K[j],    softM[j],
             cleanup, tiny[j], rise(.025f, .0008f, safety[j])};
  }
  vector<Field> row(W);
  // Use eye spacing only to choose a broad working area. A pixel's own
  // brightness, not the matte, determines the light passing between strands.
  float cx = 0, cy = 0, radius = 0;
  if (boxes && gradeSubject) {
    cx = (boxes[0] + boxes[2] + boxes[4] + boxes[6]) * .25f;
    cy = (boxes[1] + boxes[3] + boxes[5] + boxes[7]) * .25f;
    float spacing = .5f * hypotf(boxes[4] + boxes[6] - boxes[0] - boxes[2],
                                 boxes[5] + boxes[7] - boxes[1] - boxes[3]);
    if (spacing > 3.f)
      radius = 1.f / spacing;
  }
  for (int y = 0; y < h; y++) {
    float v = max(0.f, (y + .5f) / D - .5f);
    int ty = int(v);
    for (int x = 0; x < W; x++)
      row[x] = lerpF(lf[ty * W + x], lf[min(ty + 1, H - 1) * W + x], v - ty);
    float fy = (y + .5f) / h, floor = rise(.55, .8, fy);

    for (int x = 0; x < w; x++) {
      int i = (y * w + x) * 4;
      float u = max(0.f, (x + .5f) / D - .5f);
      int tx = int(u);
      Field z = lerpF(row[tx], row[min(tx + 1, W - 1)], u - tx);
      float r = rgb[i], g = rgb[i + 1], b = rgb[i + 2], base = z.g,
            delta = g - base;
      float m = alpha[i / 4] / 255.f;
      float r1, g1, b1;
      if (gradeSubject) {
        // v04: one response for skin, hair, fabric, sweep and cast shadows.
        float l = r * .23f + g * .67f + b * .1f;
        float neutral = rise(-3, 12, g - r) * rise(1, 12, b - g) * rise(67, 38, b - r);
        float cool = rise(52, 178, l) * neutral;
        float red = r + (g - r) * .96f * cool;
        float blue = b - (b - g) * .85f * cool;
        float d = rise(13, 152, l);
        float boost = (6.f + 12.f * d) * rise(0, 61, l) +
                      (19.f + 7.f * rise(.53f, .96f, float(x) / w)) * cool;
        float level = g + boost + 2.f * d - adjust * (11.f * d + 10.f * cool);
        float tone = shoulder(level);
        float weight = rise(0, 135, l);
        float chroma = 1.f - .30f * rise(217, 259, level);
        r1 = tone + (red - g) * chroma + (5.5f - 4.8f * cool) * weight;
        g1 = tone;
        b1 = tone + (blue - g) * chroma - (6.3f - 5.3f * cool) * weight;
        if (protect) {
          float soft = blend * rise(212, 250, l) *
                       rise(49, 24, max({r, g, b}) - min({r, g, b}));
          r1 = mixf(r1, tone - .45f, soft);
          b1 = mixf(b1, tone + 1.f, soft);
        }
      } else {
        float near = rise(base - 95.f, base - 7.f, g) * rise(30, -2, r - g) *
                     rise(69, 28, b - g) * rise(50, 22, g - r);
        float light = rise(9, 135, g) * (1.f - .70f * rise(176, 252, g));
        float skin = rise(-7, 18, r - g) * rise(50, 136, g);
        float adj = lift * light * (13.5f + 1.8f * skin);
        float rf = r + adj + warmth * light * (4.9f + skin * 1.5f), gf = g + adj,
              bf = b + adj - warmth * light * (6.f - 1.1f * skin);
        float hold = rise(.29f, .88f, z.mask);
        float gain = z.dest - base;
        float adjG = g + gain;
        if (delta > 0)
          adjG = z.dest + (255.f - z.dest) * delta / max(10.f, 255.f - base);
        // Keep the real direction and penumbra of every cast shadow.
        float dwall = z.dust * (1.f - .91f * floor) * rise(-38, -11, delta) *
                      rise(24, 7, delta);
        adjG = mixf(adjG, z.dest, dwall * .84f);
        float wb = .94f - .26f * hold;
        float rc = r - g + z.r * wb, bc = b - g - z.b * wb;
        float neutral = rise(.5f, 0.f, hold) * rise(27, 8, fabs(rc) + fabs(bc));
        rc = mixf(rc, -.55f, neutral * .80f);
        bc = mixf(bc, 1.4f, neutral * .78f);
        float amt = near * (1 - .61f * hold);
        // Upper shoulder of the tone curve keeps fabric highlights off the clip.
        r1 = mixf(rf, adjG + rc, amt);
        g1 = mixf(gf, adjG, amt);
        b1 = mixf(bf, adjG + bc, amt);
        if (z.allow > .001f && floor > .001f) {
          float local = z.fine - base;
          float tone = local < 0 ? z.dest + local
                                 : z.dest + (255.f - z.dest) * local /
                                                max(10.f, 255.f - base);
          float heal = z.allow * floor * .89f * rise(-85, -42, delta);
          r1 = mixf(r1, tone - .65f, heal);
          g1 = mixf(g1, tone, heal);
          b1 = mixf(b1, tone + 1.45f, heal);
        }
        // In background-only mode retain the original subject, including
        // colored subjects missed by the matte. No face or skin grading.
        float wgt = (1.f - m) * near;
        r1 = mixf(r, r1, wgt);
        g1 = mixf(g, g1, wgt);
        b1 = mixf(b, b1, wgt);
      }
      // Preserve real shadows unless explicitly marked. Native brush strokes
      // can refine an overlap more precisely than the coarse lighting grid.
      float erase = mask[i + 1] / 255.f;
      float k = max(erase, z.fix * (automatic ? rise(.40f, .01f, m) : 1.f - m));
      if (z.fix > .1f && m > .08f)
        protectedSamples++;
      if (k > .0001f) {
        r1 = mixf(r1, z.dest - .55f, k);
        g1 = mixf(g1, z.dest, k);
        b1 = mixf(b1, z.dest + 1.4f, k);
        if (k > .5f)
          cleaned++;
      }
      if (m > .70f && g < 216 && min({r1, g1, b1}) > 253.5f)
        clipped++;
      if ((x < w / 128 || x >= w - w / 128 || y < h / 50) && m < .25f &&
          min({r1, g1, b1}) < 170)
        edgeDark++;
      mask[i] = mask[i + 2] = alpha[i / 4];
      mask[i + 1] = lroundf(255.f * k);
      mask[i + 3] = 255;
      rgb[i] = clamp(int(r1 + .5f), 0, 255);
      rgb[i + 1] = clamp(int(g1 + .5f), 0, 255);
      rgb[i + 2] = clamp(int(b1 + .5f), 0, 255);
    }
  }
  defringe(rgb, w, h, cx, cy, radius);
  stats[0] = float(cleaned);
  stats[1] = float(protectedSamples);
  stats[2] = float(clipped);
  stats[3] = float(edgeDark);
  return 0;
}
