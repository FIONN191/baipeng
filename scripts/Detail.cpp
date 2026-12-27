#include "Engine.h"
#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <numeric>
#include <vector>
using namespace std;
namespace {
using F = vector<float>;
template <typename T> T sq(T a) { return a * a; }
float sat(float f) { return max(0.f, min(1.f, f)); }
float sm(float f) {
  f = sat(f);
  return f * f * (3.f - 2.f * f);
}
float med(F v, float p = .5f) {
  if (v.size() == 0)
    return 0;
  int k = roundf((v.size() - 1) * p);
  nth_element(v.begin(), v.begin() + k, v.end());
  return v[k];
}
struct P {
  float x, y;
  P operator+(P b) const { return {x + b.x, y + b.y}; }
  P operator-(P b) const { return {x - b.x, y - b.y}; }
  P operator*(float s) const { return {x * s, y * s}; }
  float len() { return hypotf(x, y); }
};
struct Box {
  float l, t, r, b;
  P cen() { return {(l + r) * .5f, (t + b) * .5f}; }
  float w() { return r - l; }
  float h() { return b - t; }
};
struct Frame {
  int s;
  Box pt[6];
  P a, b, lips, mid, ex, ey;
  float dist;
  F y, gray;
};
F blur(const F &a, int s, float sigma) {
  int r = ceil(3.f * sigma);
  F weights(2 * r + 1);
  float sw = 0;
  for (int j = -r; j <= r; j++)
    sw += weights[j + r] = expf(-.5f * sq(j / sigma));
  for (float &wt : weights)
    wt /= sw;
  F b(s * s), c(s * s);
  for (int k = -r; k <= r; k++) {
    float val = weights[k + r];
    int k0 = max(-k, 0), k1 = s - max(0, k);
    for (int j = 0; j < s; j++) {
      const float *src = &a[j * s];
      float *dst = &b[j * s];
      for (int i = k0; i < k1; i++)
        dst[i] += val * src[i + k];
      for (int i = 0; i < k0; i++)
        dst[i] += val * src[0];
      for (int i = k1; i < s; i++)
        dst[i] += val * src[s - 1];
    }
  }
  for (int j = 0; j < s; j++) {
    float *dst = &c[j * s];
    for (int k = -r; k <= r; k++) {
      const float *src = &b[clamp(j + k, 0, s - 1) * s];
      float val = weights[k + r];
      for (int i = 0; i < s; i++)
        dst[i] += val * src[i];
    }
  }
  return c;
}
float grad(const F &f, int p, int s) {
  return .5f * sqrtf(sq(f[p + 1] - f[p - 1]) + sq(f[p + s] - f[p - s]));
}
F acutance(const F &y, int s, P center, float w, float h) {
  int r = min(128, min({int(center.x), int(s - center.x), int(center.y),
                        int(s - center.y)}) -
                       2),
      len = 2 * r;
  assert(r > 36);
  F local(len * len);
  for (int j = 0; j < len; j++)
    memcpy(&local[j * len], &y[(int(center.y) + j - r) * s + int(center.x) - r],
           len * 4);
  F fine = blur(local, len, .78f), mid = blur(local, len, 1.55f),
    coarse = blur(local, len, 3.3f), broad = blur(local, len, 5.7f);
  F gf, gm, gc, gb, rat;
  for (int j = 12; j < len - 12; j++)
    for (int i = 12; i < len - 12; i++) {
      int p = j * len + i;
      if (sq((i - r) / w) + sq((j - r) / h) > 1)
        continue;
      float f = grad(fine, p, len), m = grad(mid, p, len),
            c = grad(coarse, p, len), b = grad(broad, p, len);
      gf.push_back(f);
      gm.push_back(m);
      gc.push_back(c);
      gb.push_back(b);
      if (c > 3.5f && m > 5 && f > m)
        rat.push_back(f / max(.5f, c));
    }
  float f = med(gf, .98f), m = med(gm, .98f), c = med(gc, .98f),
        b = med(gb, .98f);
  return {f, m, c, b, f / max(.01f, c), m / max(.01f, b), med(rat, .75f)};
}
F measure(Frame &f, const F &l, int k) {
  Box eye = f.pt[k];
  return acutance(l, f.s, eye.cen(), eye.w() * .82f, eye.w() * .49f);
}

// Reflect the square crop at its border, then filter luminance in the frequency
// domain.
struct Spectrum {
  int s, N, k;
  F a, b, c, d, amp;
  FFTSetup setup;
  Spectrum(const F &y, int w) {
    s = w;
    N = s <= 1024 ? 1024 : 2048;
    k = N == 1024 ? 10 : 11;
    int q = N * N;
    a.resize(q);
    b.resize(q);
    c.resize(q);
    d.resize(q);
    amp.resize(8193);
    for (int j = 0; j < N; j++)
      for (int i = 0; i < N; i++) {
        int x = i, y0 = j;
        if (x >= s)
          x = 2 * s - 1 - x;
        if (y0 >= s)
          y0 = 2 * s - 1 - y0;
        a[j * N + i] = y[y0 * s + x];
      }
    setup = vDSP_create_fftsetup(k, kFFTRadix2);
    DSPSplitComplex z{a.data(), b.data()};
    vDSP_fft2d_zip(setup, &z, 1, 0, k, k, kFFTDirection_Forward);
  }
  ~Spectrum() { vDSP_destroy_fftsetup(setup); }
  template <typename Fn> F apply(Fn response) {
    for (int i = 0; i <= 8192; i++)
      amp[i] = response(float(i * 2 * M_PI / 8192)) / (N * N);
    for (int j = 0; j < N; j++) {
      int Q = sq(min(j, N - j));
      for (int i = 0; i < N; i++) {
        int p = j * N + i, R = Q + sq(min(i, N - i));
        int idx = roundf(sqrtf(R) * (8192 / N));
        float v = amp[idx];
        c[p] = v * a[p];
        d[p] = v * b[p];
      }
    }
    DSPSplitComplex z{c.data(), d.data()};
    vDSP_fft2d_zip(setup, &z, 1, 0, k, k, kFFTDirection_Inverse);
    F out(s * s);
    for (int j = 0; j < s; j++)
      memcpy(&out[s * j], &c[N * j], s * 4);
    return out;
  }
};

// Measure both eyes separately. Suppress skin noise, highlight halos and
// clipping.
struct Restoration {
  Frame &f;
  int s;
  bool heavy;
  F sig, mult, logdata, delta;
  float amt = 1;
  Restoration(Frame &frame) : f(frame), s(f.s), heavy(false) {

    const auto &comp = f.gray;
    for (int e = 0; e < 2; e++) {
      F a = measure(f, f.y, e), b = measure(f, comp, e);
      float score = .6f * a[4] + .4f * a[6],
            sigma = clamp(1.33f * powf(2.13f / max(.1f, score), 1.65f), 1.02f,
                          2.5f);
      float gain = clamp((b[2] / max(.05f, a[2])) * .62f +
                             (b[3] / max(.05f, a[3])) * .38f,
                         .72f, 2.1f);
      sig.push_back(sigma);
      mult.push_back(gain);
      logdata.push_back(b[0]);
      logdata.push_back(sigma);
      logdata.push_back(gain);
    }
    heavy = sig[0] > 2.48f && sig[1] > 2.48f;
  }
  void solve() {
    Spectrum ft(f.y, s);
    F decon[2];
    float av = (sig[0] + sig[1]) * .5f;
    for (int e = 0; e < (heavy ? 1 : 2); e++) {
      float sigma = av * .22f + sig[e] * .78f;
      decon[e] = ft.apply([&](float w) -> float {
        float u = w * w;
        if (heavy) {
          double t = w * 8.;
          float h = (t == 0 ? 1 : 2. * j1(t) / t) * expf(-1.20f * u);
          float reg = .00080f + .013f * u + .081f * u * u;
          float k = h * (1.00080f) / (h * h + reg);
          return .83f * (k - 1.f) * expf(-1.05f * u) +
                 .14f * (expf(-5.f * u) - expf(-56.f * u));
        }
        float z = u * sigma * sigma;
        float H = expf(-.5f * z);
        float reg = .0045f + .012f * u + .0025f * sq(u);
        float inv = 1.0045f * H / (H * H + reg);
        float native =
            1.f + .23f * (1 - expf(-2.1f * u)) + .12f * (1 - expf(-.42f * u));
        float extra = max(0.f, inv - native) * expf(-.116f * u);
        float boost = .22f * (expf(-.27f * u) - expf(-12.5f * u)) +
                      .072f * (expf(-1.12f * u) - expf(-74.f * u));
        return (.80f + sm((sigma - 1.2f) / .9f) * .38f) * extra + boost;
      });
    }
    delta.resize(s * s);
    F low = blur(f.y, s, heavy ? 2.15f : 1.05f), var(s * s);
    for (int j = 1; j < s - 1; j++)
      for (int i = 1; i < s - 1; i++) {
        int p = j * s + i;
        var[p] = sq(grad(low, p, s));
      }
    var = blur(var, s, heavy ? 4.3f : 2.25f);
    float dist = f.dist;
    auto dir = [&](P z, P u) { return z.x * u.x + z.y * u.y; };
    P ex = f.ex, ey = f.ey;
    const float invdist = 1 / dist;
    for (int j = 16; j < s - 16; j++)
      for (int i = 16; i < s - 16; i++) {
        int p = j * s + i;
        P pt{float(i), float(j)};
        P z = pt - f.mid;
        float x = dir(z, ex) * invdist, y = dir(z, ey) * invdist;
        float head =
            sm((1.f - (sq(x / 1.58f) + sq((y - .26f) / 1.84f))) / .50f) *
            sm((min({i, j, s - 1 - i, s - 1 - j}) - 16) / 60.f);
        if (head <= 0 || f.gray[p] > 251)
          continue;
        auto mask = [&](P center, float w, float h, float edge) {
          P d = pt - center;
          float X = dir(d, ex) / w, Y = dir(d, ey) / h;
          return sm((1.f - X * X - Y * Y) / edge);
        };
        float eye = 0, eyebrow = 0;
        for (int e = 0; e < 2; e++) {
          float we = clamp(f.pt[e].w() / dist, .35f, .5f);
          P c = f.pt[e].cen();
          eye = max(eye, mask(c + ex * ((e ? 1 : -1) * .034f * dist) -
                                  ey * (.017f * dist),
                              dist * (we * .86f + .146f),
                              dist * (we * .57f + .119f), .82f));
          eyebrow = max(
              eyebrow, mask(f.pt[e + 4].cen(), dist * .44f, dist * .17f, .90f));
        }
        float lips = mask(f.lips, dist * .59f, dist * .33f, .76f);
        float nose = mask(f.pt[3].cen() + ey * (.13f * dist), dist * .36f,
                          dist * .39f, .94f);
        float hair = sm((167.f - f.gray[p]) / 100.f);
        float detail = max({eye, .49f * lips, .41f * nose, .37f * eyebrow});
        float base = .10f + .15f * hair;
        if (heavy)
          base = .54f + .17f * hair;
        float opacity = (base + (1 - base) * detail) * head;
        float orientation = sm(x + .5f), estnoise = sqrtf(var[p]);
        float k = mult[0] + (mult[1] - mult[0]) * orientation;
        float conf =
            .16f + .84f * sm((estnoise - .37f) / (heavy ? 1.25f : 2.65f));
        float strength = amt * opacity * k * conf;
        if (!heavy) {
          float highlight = sm((low[p] - 139.f) / 65.f);
          float skin = sm((low[p] - 87.f) / 90.f) * sm((6.f - estnoise) / 4.f);
          float bright = sm((logdata[0] * (1 - orientation) +
                             logdata[3] * orientation - 18.f) *
                            .07f);
          strength *= (1.f - .28f * highlight) * (1.f - .25f * skin) *
                      (.96f - .16f * bright);
        }
        float correction =
            heavy ? decon[0][p]
                  : decon[0][p] + (decon[1][p] - decon[0][p]) * orientation;
        float goal = correction * strength;
        if (!heavy && goal > 0)
          goal *= 1.f - .14f * sm((low[p] - 160.f) / 50.f);
        float old = f.gray[p];
        if (fabsf(goal) < .02f)
          continue;
        float limit = (heavy ? 39.f : 26.f) + 8.f * eye;
        goal = limit * tanhf(goal / limit);
        int rad = heavy ? 7 : 3;
        float bot = old, top = old;
        for (int b = -rad; b <= rad; b += heavy ? 2 : 1)
          for (int a = -rad; a <= rad; a += heavy ? 2 : 1) {
            float g = f.gray[p + b * s + a];
            bot = min(bot, g);
            top = max(top, g);
          }
        float extend =
            (top - bot) * (.071f + .135f * eye + .05f * heavy) + .85f;
        float pos = max(0.f, (top - old) + extend * .83f),
              neg = max(0.f, (old - bot) + extend);
        goal = clamp(goal, -neg, pos);
        float floor = old <= 9 ? old : 9.f;
        goal = clamp(goal, floor - old, max(0.f, 249.f - old));
        goal *= sm((252.f - old) * .065f);
        delta[p] = goal;
      }
  }
};

// Optional secondary file only. Align the edited eye crop to this frame and
// transfer bounded high-frequency differences, never the generated portrait.
float get(const F &a, int w, float x, float y) {
  x = clamp(x, 0.f, w - 1.001f);
  y = clamp(y, 0.f, w - 1.001f);
  int X = x, Y = y;
  float u = x - X, v = y - Y;
  int p = Y * w + X;
  return ((1 - u) * a[p] + u * a[p + 1]) * (1 - v) +
         ((1 - u) * a[p + w] + u * a[p + w + 1]) * v;
}
F meanbox(const F &a, int w, int rad) {
  F b(w * w), c(w * w);
  for (int j = 0; j < w; j++) {
    double sum = 0;
    for (int i = 0; i < rad; i++)
      sum += a[j * w + i];
    for (int i = 0; i < w; i++) {
      if (i + rad < w)
        sum += a[j * w + i + rad];
      if (i > rad)
        sum -= a[j * w + i - rad - 1];
      b[j * w + i] = sum / (min(w - 1, i + rad) - max(0, i - rad) + 1);
    }
  }
  for (int i = 0; i < w; i++) {
    double sum = 0;
    for (int j = 0; j < rad; j++)
      sum += b[j * w + i];
    for (int j = 0; j < w; j++) {
      if (j + rad < w)
        sum += b[(j + rad) * w + i];
      if (j > rad)
        sum -= b[(j - rad - 1) * w + i];
      c[j * w + i] = sum / (min(w - 1, j + rad) - max(0, j - rad) + 1);
    }
  }
  return c;
}
F whisk(const F &a, int w, int r) { return meanbox(meanbox(a, w, r), w, r); }
void align(F &tar, F &ref, int w, F &u, F &v) {
  int n = w * w;
  for (float scale : {11.f, 6.f, 3.4f, 1.65f}) {
    int radius = roundf(scale * 1.9f + 8);
    F t = blur(tar, w, scale),
      r = blur(ref, w, sqrtf(scale * scale + sq(4.45f)));
    F tl = whisk(t, w, 35), rl = whisk(r, w, 35);
    for (int k = 0; k < n; k++) {
      t[k] -= tl[k];
      r[k] -= rl[k];
    }
    F a(n), b(n), c(n), d(n), e(n), nu(n), nv(n);
    for (int rep = 0; rep < 5; rep++) {
      for (int j = 1; j < w - 1; j++)
        for (int i = 1; i < w - 1; i++) {
          int p = j * w + i;
          float x = i + u[p], y = j + v[p];
          float dx = .5f * (get(r, w, x + 1, y) - get(r, w, x - 1, y));
          float dy = .5f * (get(r, w, x, y + 1) - get(r, w, x, y - 1));
          float err = t[p] - get(r, w, x, y);
          float wt = 1 / (1 + sq(err / 27.f));
          a[p] = dx * dx * wt;
          b[p] = dx * dy * wt;
          c[p] = dy * dy * wt;
          d[p] = dx * err * wt;
          e[p] = dy * err * wt;
        }
      a = whisk(a, w, radius);
      b = whisk(b, w, radius);
      c = whisk(c, w, radius);
      d = whisk(d, w, radius);
      e = whisk(e, w, radius);
      for (int p = 0; p < n; p++) {
        float reg = .16f;
        a[p] += reg;
        c[p] += reg;
        float det = a[p] * c[p] - b[p] * b[p];
        float lim = scale * .42f + .6f;
        nu[p] = clamp(
            u[p] + clamp((d[p] * c[p] - e[p] * b[p]) / det, -lim, lim) * .60f,
            -18.f, 18.f);
        nv[p] = clamp(
            v[p] + clamp((e[p] * a[p] - d[p] * b[p]) / det, -lim, lim) * .60f,
            -18.f, 18.f);
      }
      u = whisk(nu, w, roundf(3.f + scale * .5f));
      v = whisk(nv, w, roundf(3.f + scale * .5f));
    }
  }
}
bool alt(Restoration &r, const uint8_t *ai) {
  auto &f = r.f;
  int s = f.s;
  int S = 570, x0 = clamp(int(f.mid.x) - 285, 0, s - 570),
      y0 = clamp(int(f.mid.y) - 155, 0, s - 530);
  F a(S * S), b(S * S), u(S * S), v(S * S);
  for (int i = 0; i < S * S; i++) {
    int p = 4 * min(i, 529 * S + i % S);
    a[i] = .299f * ai[p] + .587f * ai[p + 1] + .114f * ai[p + 2];
  }
  for (int j = 0; j < S; j++)
    for (int i = 0; i < S; i++)
      b[j * S + i] = f.gray[(y0 + min(j, 529)) * s + x0 + i];
  align(b, a, S, u, v);
  F aligned(S * S);
  for (int j = 0; j < S; j++)
    for (int i = 0; i < S; i++) {
      int p = j * S + i;
      aligned[p] = get(a, S, i + u[p], j + v[p]);
    }
  F coarse = blur(aligned, S, 4.9f), middle = blur(aligned, S, 1.85f),
    fine = blur(aligned, S, .57f);

  int n = 0;
  F allshift;
  auto proj = [&](P pt, P c, float rx, float ry) {
    P d = pt - c;
    float x = (d.x * f.ex.x + d.y * f.ex.y) / rx,
          y = (d.x * f.ey.x + d.y * f.ey.y) / ry;
    return sm((1 - x * x - y * y) / .77f);
  };
  for (int j = 0; j < 530; j++)
    for (int i = 0; i < S; i++) {
      int p = j * S + i, q = (j + y0) * s + i + x0;
      float fade = sm((min({i, j, S - i, 530 - j}) - 3) / 56.f);
      if (fade <= 0)
        continue;
      P pos{float(i + x0), float(j + y0)};
      float eyes = max(proj(pos, f.a, 114, 80), proj(pos, f.b, 114, 80));
      float lip = proj(pos, f.lips, 125, 66);
      float nose = proj(pos, f.pt[3].cen() + f.ey * 42, 85, 80);

      float weight = max({eyes * .94f, lip * .40f, nose * .24f});
      if (i > 100 && i < 470 && j > 60 && j < 390)
        allshift.push_back(hypotf(u[p], v[p]));
      float add = (aligned[p] - fine[p]) * .34f +
                  (fine[p] - middle[p]) * (.86f + .2f * eyes) +
                  (middle[p] - coarse[p]) * .82f;
      float strength =
          .8f * fade * weight * sm((17.f - hypotf(u[p], v[p])) / 8.f);
      float base = r.delta[q], newv = base * (1.f - .83f * strength) +
                                      clamp(add, -26.f, 26.f) * strength;
      newv = clamp(newv, min(0.f, 9.f - b[p]), max(0.f, 249.f - b[p]));
      r.delta[q] = newv;
      n += fabsf(newv - base) > .5f;
    }
  return n > 120 && med(allshift) < 10 && med(allshift, .95f) < 17;
}
} // namespace

int bp_detail(uint8_t *rgba, const uint16_t *raw, int s, const float *boxes,
              float amount, const uint8_t *ai, float *metrics) {
  if (s < 570 || s > 2048 || amount <= 0 || amount > 1.3f)
    return -1;
  Frame f{};
  f.s = s;
  for (int k = 0; k < 6; k++) {
    const float *b = boxes + 4 * k;
    f.pt[k] = {b[0], b[1], b[2], b[3]};
    if (!(f.pt[k].w() > 0 && f.pt[k].h() > 0))
      return -2;
  }
  f.a = f.pt[0].cen();
  f.b = f.pt[1].cen();
  f.lips = f.pt[2].cen();
  for (P p : {f.a, f.b})
    if (min({p.x, p.y, s - p.x, s - p.y}) < 42)
      return -3;
  f.dist = (f.b - f.a).len();
  if (f.dist < 32 || f.dist > s * .62f || f.b.x <= f.a.x)
    return -4;
  f.mid = (f.a + f.b) * .5f;
  f.ex = (f.b - f.a) * (1.f / f.dist);
  f.ey = {-f.ex.y, f.ex.x};
  if ((f.lips - f.mid).len() > f.dist * 2 ||
      (f.lips - f.mid).len() < .37 * f.dist)
    return -5;
  f.gray.resize(s * s);
  f.y.resize(s * s);
  for (int i = 0; i < s * s; i++) {
    f.y[i] =
        (.299f * raw[4 * i] + .587f * raw[4 * i + 1] + .114f * raw[4 * i + 2]) /
        257.f;
    f.gray[i] =
        .299f * rgba[4 * i] + .587f * rgba[4 * i + 1] + .114f * rgba[4 * i + 2];
  }
  // Refuse an unrelated, shifted or cropped portrait even at identical
  // dimensions.
  for (int e = 0; e < 2; e++) {
    P center = e ? f.b : f.a;
    int r = min(80, int(f.dist * .28f));
    double xx = 0, xy = 0, yy = 0;
    for (int j = max(2, int(center.y) - r); j < min(s - 2, int(center.y) + r);
         j++) {
      for (int i = max(2, int(center.x) - r); i < min(s - 2, int(center.x) + r);
           i++) {
        int p = j * s + i;
        for (int step : {2, 2 * s}) {
          float x = f.y[p + step] - f.y[p - step],
                y = f.gray[p + step] - f.gray[p - step];
          xx += x * x;
          xy += x * y;
          yy += y * y;
        }
      }
    }
    if (xy / sqrt(max(1., xx * yy)) < .63)
      return -6;
  }
  Restoration r(f);
  r.amt = amount;
  r.solve();
  if (ai && !alt(r, ai))
    return -7;
  int changed = 0;
  for (int i = 0; i < s * s; i++) {
    int d = lroundf(r.delta[i]);
    if (!d)
      continue;
    changed++;
    for (int k = 0; k < 3; k++)
      rgba[4 * i + k] = clamp(int(rgba[4 * i + k]) + d, 0, 255);
  }
  metrics[0] = r.sig[0];
  metrics[1] = r.sig[1];
  metrics[2] = r.heavy;
  return changed;
}

// Sample only neutral studio light. Discard generated faces, clothing and
// silhouettes, propagate nearest valid background underneath the original
// subject, then soften in CI.
float bp_plate(uint8_t *rgba, int w, int h) {
  int n = w * h;
  vector<int> queue;
  queue.reserve(n);
  vector<uint8_t> known(n);
  for (int p = 0; p < n; p++) {
    auto c = rgba + 4 * p;
    int lo = min({c[0], c[1], c[2]}), hi = max({c[0], c[1], c[2]});
    float floor = sm((float(p / w) / h - .63f) / .27f);
    if (c[3] < 250 || lo < 224 - 32 * floor || hi - lo > 16)
      continue;
    float v = .30f * c[0] + .59f * c[1] + .11f * c[2];
    float target =
        clamp(253.5f - (255.f - v) * (.135f + .30f * floor) - 1.75f * floor,
              224.f, 254.f);
    for (int i = 0; i < 3; i++)
      c[i] = clamp(int(lroundf(target + (c[i] - v) * .17f)), 0, 255);
    c[3] = 255;
    known[p] = 1;
    queue.push_back(p);
  }
  float fraction = float(queue.size()) / n;
  if (fraction < .08f)
    return fraction;
  for (size_t i = 0; i < queue.size(); i++) {
    int p = queue[i];
    for (int q : {p - w, p + w, p % w ? p - 1 : -1, (p + 1) % w ? p + 1 : -1}) {
      if (q < 0 || q >= n || known[q])
        continue;
      memcpy(rgba + 4 * q, rgba + 4 * p, 4);
      known[q] = 1;
      queue.push_back(q);
    }
  }
  return fraction;
}

// Recover thin chair legs, chains and flyaways omitted by the instance matte.
// Grow only through contrast connected to the subject, with a component size
// limit to avoid attaching large curtains and dark edges of the room.
static void extendProps(vector<uint8_t> &alpha, const uint8_t *rgb,
                        const uint8_t *guide, int gw, int gh, int w, int h) {
  const int d = max(1, max(w, h) / 1800), W = (w + d - 1) / d,
            H = (h + d - 1) / d;
  vector<uint8_t> low(W * H, 255), seed(W * H), flag(W * H);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      int p = y * w + x, k = y / d * W + x / d;
      int l = (rgb[4 * p] + rgb[4 * p + 1] * 2 + rgb[4 * p + 2]) / 4;
      low[k] = min(int(low[k]), l);
      if (alpha[p] > 145)
        seed[k] = 1;
    }

  // The generated frame is a guide, never a source of subject pixels. Only
  // restore a missing prop where the same frame also shows local structure.
  vector<int> sum((gw + 1) * (gh + 1));
  for (int y = 0; y < gh; y++) {
    int row = 0;
    for (int x = 0; x < gw; x++) {
      int k = (y * gw + x) * 4;
      row += min({guide[k], guide[k + 1], guide[k + 2]}) < 211;
      sum[(y + 1) * (gw + 1) + x + 1] = sum[y * (gw + 1) + x + 1] + row;
    }
  }
  auto supported = [&](int x, int y) {
    int u = x * gw / W, v = y * gh / H, r = max(5, max(gw, gh) / 110);
    int x0 = max(0, u - r), x1 = min(gw, u + r + 1), y0 = max(0, v - r),
        y1 = min(gh, v + r + 1);
    return sum[y1 * (gw + 1) + x1] - sum[y1 * (gw + 1) + x0] -
               sum[y0 * (gw + 1) + x1] + sum[y0 * (gw + 1) + x0] >=
           2;
  };
  int r = clamp(W / 75, 10, 28);
  for (int y = 1; y < H - 1; y++)
    for (int x = 1; x < W - 1; x++) {
      int k = y * W + x;
      if (low[k] > 239 || seed[k] || !supported(x, y))
        continue;
      int mx = low[k];
      for (int b = -r; b <= r; b += r)
        for (int a = -r; a <= r; a += r)
          mx = max(
              mx,
              int(low[clamp(y + b, 0, H - 1) * W + clamp(x + a, 0, W - 1)]));
      if (low[k] < 167 || (mx > 204 && mx - low[k] > 15))
        flag[k] = 1;
    }
  vector<int> q;
  for (int k = 0; k < W * H; k++)
    if (flag[k] == 1) {
      q.clear();
      q.push_back(k);
      flag[k] = 2;
      bool near = false, border = false;
      for (size_t i = 0; i < q.size(); i++) {
        int p = q[i], x = p % W, y = p / W;
        if (x < 3 || y < 3 || x >= W - 3 || y >= H - 3)
          border = true;
        for (int b = -2; b <= 2; b++)
          for (int a = -2; a <= 2; a++) {
            if (x + a < 0 || x + a >= W || y + b < 0 || y + b >= H)
              continue;
            int t = p + b * W + a;
            near |= seed[t] > 0;
            if (flag[t] == 1) {
              q.push_back(t);
              flag[t] = 2;
            }
          }
      }
      if (!near || border || q.size() > size_t(W * H * .065))
        continue;
      for (int p : q)
        flag[p] = 3;
    }
  for (int y = d; y < h - d; y++)
    for (int x = d; x < w - d; x++) {
      int p = y * w + x, k = y / d * W + x / d;
      if (alpha[p] >= 250)
        continue;
      bool connected = flag[k] == 3;
      if (!connected && !seed[k]) {
        for (int i : {k - 1, k + 1, k - W, k + W})
          connected |= flag[i] == 3;
      }
      if (!connected)
        continue;
      int l = (rgb[4 * p] + rgb[4 * p + 1] * 2 + rgb[4 * p + 2]) / 4;
      int mx = 0;
      for (int a : {-r, r})
        for (int b : {-r, 0, r})
          mx = max(mx, int(low[clamp(y / d + b, 0, H - 1) * W +
                               clamp(x / d + a, 0, W - 1)]));
      float m = sm((max(188, mx) - l - 4.f) / 18.f);
      if (y > h * .70)
        m *= sm((198.f - l) / 42.f);
      alpha[p] = max(int(alpha[p]), int(roundf(m * 255)));
    }
}

// Blend in display space. An opaque painted foreground must preserve every
// sample. Auto mattes benefit from the native RAW edge if the preview blurred a
// boundary.
float bp_blend(uint8_t *rgba, uint8_t *mask, const uint8_t *plate,
               const uint8_t *guide, int gw, int gh, int w, int h,
               int automatic, const float *boxes, const float *fixes,
               int count) {
  int n = w * h;
  vector<uint8_t> alpha(n);
  for (int p = 0; p < n; p++)
    alpha[p] = mask[4 * p];
  // Reject empty backdrops and grossly mismatched subjects, using only the
  // low-resolution positions of dark foreground samples from the generated
  // frame.
  int samples = 0, matched = 0, totalDark = 0;
  double nGrid = 0, sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;
  for (int y = 0; y < h; y += 12)
    for (int x = 0; x < w; x += 12) {
      int p = y * w + x;
      int u = int((x + .5) * gw / w), v = int((y + .5) * gh / h);
      const uint8_t *g = guide + 4 * (v * gw + u);
      bool ink = min({g[0], g[1], g[2]}) < 201;
      totalDark += ink;
      double a = alpha[p] / 255. * max(0, 218 - int(rgba[4 * p + 1]));
      double b = max(0, 218 - int(g[1]));
      sx += a;
      sy += b;
      sxx += a * a;
      syy += b * b;
      sxy += a * b;
      nGrid++;
      if (alpha[p] < 224 ||
          max({rgba[4 * p], rgba[4 * p + 1], rgba[4 * p + 2]}) > 156)
        continue;
      samples++;
      matched += ink;
    }
  const double corr =
      (sxy - sx * sy / nGrid) /
      sqrt(max(1., (sxx - sx * sx / nGrid) * (syy - sy * sy / nGrid)));
  if (totalDark < 12 ||
      (samples > 60 && (matched < .65f * samples || corr < .72)))
    return -3;
  if (automatic)
    extendProps(alpha, rgba, guide, gw, gh, w, h);

  // Optional normalized brush segments, applied after the automatic matte.
  for (int k = 0; k < count; k++) {
    const float *v = fixes + k * 6;
    float x0 = v[0] * w, y0 = v[1] * h, x1 = v[2] * w, y1 = v[3] * h,
          r = v[4] * min(w, h);
    float dx = x1 - x0, dy = y1 - y0;
    float denom = max(.001f, dx * dx + dy * dy);
    for (int y = max(0, int(min(y0, y1) - r));
         y < min(h, int(max(y0, y1) + r + 1)); y++)
      for (int x = max(0, int(min(x0, x1) - r));
           x < min(w, int(max(x0, x1) + r + 1)); x++) {
        float t = sat(((x - x0) * dx + (y - y0) * dy) / denom);
        float amount = sm((r - hypotf(x - x0 - t * dx, y - y0 - t * dy)) /
                          max(1.f, min(r * .15f, 4.f)));
        auto &a = alpha[y * w + x];
        a = lroundf(a * (1 - amount) + 255.f * v[5] * amount);
      }
  }
  int kept = 0;
  int bottom = 0;
  for (int p = 0; p < n; p++) {
    if (alpha[p] > 175) {
      kept++;
      bottom = p / w;
    }
  }
  float fraction = kept / float(n);
  if (fraction < .008f || fraction > .992f)
    return -1;
  if (boxes) {
    for (int b = 0; b < 3; b++) {
      int x = int((boxes[4 * b] + boxes[4 * b + 2]) * .5f),
          y = int((boxes[4 * b + 1] + boxes[4 * b + 3]) * .5f);
      if (x < 0 || x >= w || y < 0 || y >= h || alpha[y * w + x] < 240)
        return -2;
    }
  }
  vector<uint8_t> src;
  if (automatic) {
    src.resize(n);
    for (int p = 0; p < n; p++)
      src[p] = (rgba[4 * p] + 2 * rgba[4 * p + 1] + rgba[4 * p + 2]) / 4;
  }
  int r = clamp(max(w, h) / 750, 3, 14);
  // Map likely foreground contact points for a small, soft floor-shadow band.
  vector<int> feet(w, -1);
  if (automatic && bottom > .58f * h && bottom < h - 2 * r) {
    for (int j = max(0, bottom - h / 7); j <= bottom; j++)
      for (int x = 0; x < w; x++)
        if (alpha[j * w + x] > 192)
          feet[x] = j;
  }
  vector<float> falloff(w);
  for (int x = 0; x < w; x++)
    if (feet[x] >= 0)
      for (int i = max(0, x - 12 * r); i <= min(w - 1, x + 12 * r); i++)
        falloff[i] =
            max(falloff[i], sm(1.f - fabsf(float(i - x)) / (12 * r)) *
                                sm(1.f - float(bottom - feet[x]) / (13 * r)));
  for (int p = 0; p < n; p++) {
    int x = p % w, y = p / w;
    float a = alpha[p] / 255.f;
    if (automatic) {
      if (a > .974f)
        a = 1;
      else if (a < .015f)
        a = 0;
      else if (x >= r && x < w - r && y >= r && y < h - r) {
        float z = 0, t = 0, zz = 0, zt = 0, k = 0;
        int step = max(1, r / 3);
        for (int dy = -r; dy <= r; dy += step)
          for (int dx = -r; dx <= r; dx += step) {
            int q = p + dy * w + dx;
            float l = src[q], m = alpha[q] / 255.f;
            z += l;
            t += m;
            zz += l * l;
            zt += l * m;
            k++;
          }
        z /= k;
        t /= k;
        float slope = (zt / k - z * t) / (max(0.f, zz / k - z * z) + 48.f);
        float local = t + slope * (src[p] - z);
        a = sm((.26f * a + .74f * local - .065f) / .83f);
      }
    }
    mask[p * 4] = mask[p * 4 + 1] = mask[p * 4 + 2] = lroundf(255 * a);
    mask[p * 4 + 3] = 255;
    if (a >= 1)
      continue;
    float shadow = 0;
    if (automatic && falloff[x] && abs(y - bottom) < 10 * r) {
      int lo = min({rgba[4 * p], rgba[4 * p + 1], rgba[4 * p + 2]});
      if (lo > 145)
        shadow = falloff[x] * sm(1.f - fabsf(float(y - bottom)) / (10 * r)) *
                 clamp((233.f - src[p]) * .32f, 0.f, 19.f);
    }
    for (int c = 0; c < 3; c++) {
      int i = 4 * p + c;
      rgba[i] = clamp(
          int(lroundf(a * rgba[i] + (1.f - a) * (plate[i] - shadow))), 0, 255);
    }
  }
  return fraction;
}
